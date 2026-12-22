import * as vscode from "vscode";
import { freemem, totalmem } from "node:os";
import { isAbsolute, join } from "node:path";
import { randomUUID } from "node:crypto";
import {
  BackendProcess, Installation, installBackend, loadInstallation,
  ensurePortFree, platformAsset, publishedReleases, recoverOrphanInstallation, SMOKE_MODEL
} from "./backendSetup";
import { DevDbClient } from "./devdbClient";
import { DEVDB_MCP_CONTRACT_VERSION } from "./mcpCompatibility";
import {
  bootstrapDevDb, validateGitHubToken, validateRepository
} from "./devdbBootstrap";
import {
  beginSetupReview, evidenceFromCompatibility, persistSetupState, readSetupState,
  setupEvidence, transitionSetupState, type SetupEvidence,
  type SetupInstallationEvidence, type SetupState
} from "./setupState";
import {
  deterministicPort, PORT_RANGE, RepositoryRegistry,
  resolveSingleWorkspaceRepository, type RepositoryRegistration
} from "./repositoryRegistry";

class SetupCancelled extends Error {}

export function registerSetup(
  context: vscode.ExtensionContext,
  output: vscode.OutputChannel
): () => Promise<void> {
  const backend = new BackendProcess();
  const registry = new RepositoryRegistry(context.globalStorageUri.fsPath);
  const windowOwnerId = `window:${randomUUID()}`;
  let busy = false;
  let runtimeCleanup = Promise.resolve();
  context.subscriptions.push(backend);
  backend.onExit?.((event) => {
    runtimeCleanup = runtimeCleanup.then(async () => {
      try {
        await registry.clearLifecycleOwnerIfOwned(
          event.repositoryId,
          { ownerId: windowOwnerId, pid: event.pid },
          event.expected ? "stopped" : "failed"
        );
      } catch (error) {
        output.appendLine(`Backend exit reconciliation: ${String(error)}`);
      }
    });
  });
  const cleanup = async () => {
    const repositoryId = backend.ownedRepositoryId;
    const pid = backend.pid;
    try {
      if (backend.running) await backend.stop();
      await runtimeCleanup;
      if (repositoryId && pid !== undefined) {
        await registry.clearLifecycleOwnerIfOwned(
          repositoryId,
          { ownerId: windowOwnerId, pid },
          "stopped"
        );
      }
    } catch (error) {
      output.appendLine(`Backend deactivation cleanup: ${String(error)}`);
    }
  };
  context.subscriptions.push(vscode.commands.registerCommand("themisdbDevdb.stopBackend", async () => {
    let workspaceId: string | undefined;
    try { workspaceId = resolveSingleWorkspaceRepository(vscode.workspace.workspaceFolders).id; } catch { /* explicit no-op */ }
    if (!backend.running || !workspaceId || backend.ownedRepositoryId !== workspaceId) {
      void vscode.window.showInformationMessage("This window does not own a backend process for the current repository. No process was stopped.");
      return;
    }
    if (await vscode.window.showWarningMessage(
      "Stop the backend started by this window?", { modal: true, detail: "Installed files and database contents are kept. Other windows or clients using this instance will lose their connection." }, "Stop backend"
    ) !== "Stop backend") return;
    try {
      const stoppedPid = backend.pid;
      if (stoppedPid === undefined) {
        throw new Error("Backend process identity is unavailable; ownership will not be cleared.");
      }
      await backend.stop();
      await registry.clearLifecycleOwnerIfOwned(
        workspaceId,
        { ownerId: windowOwnerId, pid: stoppedPid },
        "stopped"
      );
      void vscode.window.showInformationMessage("Setup-owned backend stopped. Data and installation are retained.");
    } catch (error) {
      output.appendLine(String(error));
      void vscode.window.showErrorMessage("Backend stop failed; inspect the setup output and the owned process.");
    }
  }));
  context.subscriptions.push(vscode.commands.registerCommand("themisdbDevdb.setup", async () => {
    if (busy) {
      void vscode.window.showInformationMessage("Setup is already running in this window.");
      return;
    }
    busy = true;
    try {
      const workspace = resolveSingleWorkspaceRepository(vscode.workspace.workspaceFolders);
      await registry.initialize();
      let registration = await registry.find(workspace.id);
      if (registration && registration.path_identity.root !== workspace.root) {
        throw new Error("The configured repository path identity does not match this workspace; no fallback is allowed.");
      }
      if (registration) {
        registration = await reconcileRuntimeState(registry, registration);
      }
      const repositoryInput = registration?.origin_identity.github_repository ?? await vscode.window.showInputBox({
        title: "ThemisDB setup (1/6): current workspace repository",
        prompt: "Identify the GitHub OWNER/REPO to be isolated in this workspace's DevDB.",
        validateInput(value) {
          try { validateRepository(value); return undefined; }
          catch { return "Enter a GitHub repository as OWNER/REPO."; }
        }
      });
      if (repositoryInput === undefined) return;
      const repository = validateRepository(repositoryInput);
      const last = registration?.install_runtime_identity.installation_directory;
      const choices = [
        ...(last ? [{ label: "Start the last setup installation", description: "Recheck installed files; keep existing data", action: "resume" }] : []),
        { label: "Install/reuse a local backend runtime", description: `${process.platform}/${process.arch}; isolated repository data, shared verified runtime`, action: "install" }
      ];
      const choice = await vscode.window.showQuickPick(choices, {
        title: "ThemisDB setup (2/6): choose backend",
        placeHolder: "Nothing is downloaded, started or enabled until you approve it",
        ignoreFocusOut: true
      });
      if (!choice) return;
      if (!vscode.workspace.isTrusted) throw new Error("Backend installation/start requires a trusted local window.");
      if (vscode.env.remoteName || context.globalStorageUri.scheme !== "file" ||
          !isAbsolute(context.globalStorageUri.fsPath) || context.globalStorageUri.fsPath.startsWith("\\\\") ||
          context.globalStorageUri.fsPath.startsWith("//")) {
        throw new Error("Managed backend setup is local-desktop only. Open a local VS Code window; remote/WSL/container sessions are not provisioned.");
      }
      if (backend.running) throw new Error("Stop this window's running backend before another setup/start.");
      const root = join(context.globalStorageUri.fsPath, "backends");
      if (!registration) {
        const port = await availablePortForRepository(
          workspace.id,
          (await registry.list()).map(value => value.port)
        );
        registration = await registry.create({
          workspace,
          originUrl: `https://github.com/${repository}.git`,
          githubRepository: repository,
          port,
          globalBackendsPath: root
        });
      } else if (registration.origin_identity.github_repository !== repository) {
        throw new Error("This workspace is already registered for another GitHub repository. No data or endpoint fallback is allowed.");
      }
      const stateStorage = registry.setupStorage(workspace.id);
      let installation: Installation | undefined;
      if (choice.action === "resume" && last) {
        installation = await progressTask("Verifying last backend installation", (signal) => loadInstallation(root, last, signal));
      } else {
        if (await vscode.window.showInformationMessage(
          "Look up official ThemisDB releases on GitHub?", { modal: true, detail: `Installation host: ${process.platform}/${process.arch} (local desktop).\nRequests go only to api.github.com, without credentials. The latest release may be alpha; preview releases require your selection. Existing containers, services and data are never modified.` }, "Check releases"
        ) !== "Check releases") return;
        const releases = await progressTask("Checking official GitHub releases", publishedReleases);
        const selected = await vscode.window.showQuickPick(releases.map((release, index) => ({
          label: `${release.tag}${release.preview ? " (preview / alpha)" : ""}`,
          description: index === 0 ? "GitHub latest release; not necessarily GA" : "Recent published release",
          release
        })), { title: "ThemisDB setup (3/6): select release", ignoreFocusOut: true });
        if (!selected) return;
        const asset = platformAsset(selected.release, process.platform, process.arch);
        const repositoryPort = registration.port;
        const recovered = await progressTask("Verifying completed installation recovery", signal =>
          recoverOrphanInstallation(root, workspace.id, {
            release: selected.release.tag,
            packageName: asset.name,
            packageSource: asset.source,
            packageSha256: asset.sha256,
            port: repositoryPort
          }, signal));
        if (recovered) {
          installation = recovered;
          registration = await registry.adoptInstallationIfUnregistered(workspace.id, recovered);
          await reviewState(
            stateStorage,
            `http://127.0.0.1:${recovered.port}`,
            installationEvidence(recovered)
          );
          output.appendLine(`Recovered completed installation ${recovered.tag}: ${recovered.directory}`);
        } else {
          const modelChoices = [
            { label: "Backend only", description: "No GGUF download; inference disabled", enabled: false },
            { label: "TinyLlama smoke-test model (CPU)", description: "At most 700 MiB download; needs >=4 GiB RAM and >=2 GiB currently free", enabled: true }
          ];
          const model = await vscode.window.showQuickPick(modelChoices, {
            title: "ThemisDB setup (4/6): optional model", placeHolder: "TinyLlama is for basic inference checks, not a coding or embedding-quality recommendation", ignoreFocusOut: true
          });
          if (!model) return;
          if (model.enabled && (totalmem() < 4 * 1024 ** 3 || freemem() < 2 * 1024 ** 3)) {
            throw new Error("Not enough available RAM for the conservative CPU model preset. Choose Backend only or free memory; GPU acceleration is not assumed.");
          }
          const portText = String(registration.port);
          const detail = [
            `Host: ${process.platform}/${process.arch} (local desktop)`,
            `Release: ${selected.release.tag}${selected.release.preview ? " - NOT GA" : ""}`,
            `Package: ${asset.source}`, `Size: ${(asset.size / 1048576).toFixed(0)} MiB`,
            `SHA-256 (GitHub asset digest): ${asset.sha256}`,
            `Destination: a new instance directory inside ${root}`,
            `HTTP: http://127.0.0.1:${portText}; unauthenticated, accessible to other local processes/users.`,
            "No system service, administrator elevation, startup task, data import or MCP enablement.",
            model.enabled ? `Model: ${SMOKE_MODEL.source}\nSHA-256: ${SMOKE_MODEL.sha256}\nLicense: ${SMOKE_MODEL.license}\nModel card: ${SMOKE_MODEL.licenseUrl}\nCPU only; compatibility remains unverified until a real test inference succeeds.` : "Model: none",
            "Review backend/model licenses and trust the publishers. Checksums are integrity checks, not a code sandbox.",
            "Reserve package size + 6 GiB extraction space + optional 700 MiB model. Cancel/failure before installation completes removes this attempt; existing installations/data are never deleted.",
            "Installation does not start executable code. A separate approval is required to start."
          ].join("\n\n");
          if (await vscode.window.showWarningMessage(
            "ThemisDB setup (5/6): download and install?", { modal: true, detail }, "Install separate backend"
          ) !== "Install separate backend") return;
          await reviewState(
            stateStorage,
            `http://127.0.0.1:${portText}`,
            installationEvidenceFromSelection(selected.release.tag, asset)
          );
          installation = await progressTask("Installing isolated ThemisDB backend", (signal, report) =>
            installBackend(root, selected.release, asset, Number(portText), model.enabled, workspace.id, signal, report));
          output.appendLine(`Installed ${installation.tag}: ${installation.directory}`);
          registration = await registry.adoptInstallationIfUnregistered(workspace.id, installation);
        }
      }
      const origin = `http://127.0.0.1:${installation.port}`;
      let state = readSetupState(stateStorage);
      if (choice.action === "resume") {
        state = await reviewState(stateStorage, origin, installationEvidence(installation));
      }
      if (state.phase === "REVIEWED") {
        state = await nextState(stateStorage, state, "INSTALLED", {
          ...state.evidence,
          installation: installationEvidence(installation)
        });
      } else {
        throw new Error("Managed backend installation did not complete the reviewed setup phase.");
      }
      if (await vscode.window.showWarningMessage(
        `Start ${installation.tag} on ${origin}?`,
        { modal: true, detail: `Runs downloaded native code as your user, NOT sandboxed.\nInstallation/data: ${installation.directory}\nNo credentials are forwarded. HTTP is loopback-only and unauthenticated; gRPC insecure mode is not enabled. The backend may still perform its own external I/O.\n\nThis window owns the process and stops it on normal deactivation; crashes can leave it behind. Stop Backend stops only this window's process. No automatic startup on VS Code launch.\n\n${installation.model ? "A fixed, non-sensitive 8-token test prompt will be sent to the local inference endpoint. Failure stops this process; files/data are retained." : "Checks GET /health and /version only; no model readiness is claimed."}` },
        "Start and verify"
      ) !== "Start and verify") return;
      const verified = await progressTask("Verifying backend files before start", signal => loadInstallation(root, installation.directory, signal));
      output.show(true);
      await progressTask("Starting and checking local ThemisDB", signal =>
        backend.start(verified, workspace.id, signal, message => output.appendLine(message)));
      if (!backend.running || backend.pid === undefined) {
        throw new Error("Backend exited before its child identity could be recorded.");
      }
      await registry.update(workspace.id, current => ({
        ...current,
        state: "running",
        lifecycle_owner: {
          kind: "vsix-window",
          owner_id: windowOwnerId,
          pid: backend.pid!,
          window_pid: process.pid
        },
        last_used_at: new Date().toISOString()
      }));
      if (!backend.running) {
        await registry.update(workspace.id, current => ({
          ...current,
          state: "failed",
          lifecycle_owner: {
            kind: "vsix-window", owner_id: null, pid: null, window_pid: null
          }
        }));
        throw new Error("Backend exited during setup ownership reconciliation.");
      }
      try {
        if (!await offerConnection(stateStorage, origin, installation.model, state, repository)) {
          void vscode.window.showInformationMessage(`Backend is running at ${origin}; DevDB settings are unchanged. Use Stop Backend Started by This Window when finished.`);
        }
      } catch (error) {
        const failedPid = backend.pid;
        await backend.stop();
        if (failedPid !== undefined) {
          await registry.clearLifecycleOwnerIfOwned(
            workspace.id,
            { ownerId: windowOwnerId, pid: failedPid },
            "failed"
          );
        }
        throw error;
      }
    } catch (error) {
      const message = error instanceof Error ? error.message : "ThemisDB setup failed.";
      output.appendLine(`Setup: ${message}`);
      output.show(true);
      if (error instanceof SetupCancelled) void vscode.window.showInformationMessage(message);
      else void vscode.window.showErrorMessage(`ThemisDB setup: ${message}`);
    } finally { busy = false; }
  }));
  return cleanup;
}

async function offerConnection(
  stateStorage: {
    get<T>(key: string): T | undefined;
    update(key: string, value: unknown): Thenable<void>;
  },
  origin: string,
  _inference: boolean,
  state: SetupState,
  repository: string
): Promise<boolean> {
  const compatibility = await new DevDbClient(origin, undefined, 15_000)
    .checkMcpCompatibility(DEVDB_MCP_CONTRACT_VERSION);
  const healthy = transitionSetupState(
    state,
    "HEALTHY",
    setupEvidence(state, evidenceFromCompatibility(compatibility))
  );
  await persistSetupState(stateStorage, healthy);
  const githubToken = await vscode.window.showInputBox({
    title: "GitHub API token (optional, not stored)",
    password: true,
    prompt: "Metadata-only read token. Recommended for full histories; unauthenticated GitHub access is limited. The token stays in extension memory for this import only.",
    validateInput(value) {
      try { validateGitHubToken(value); return undefined; }
      catch { return "Token may contain only letters, numbers, dot, underscore and hyphen."; }
    }
  });
  if (githubToken === undefined) return false;
  const token = validateGitHubToken(githubToken);
  const confirmation = await vscode.window.showWarningMessage(
    `Initialize ${origin} from ${repository}?`,
    {
      modal: true,
      detail: [
        "The extension contacts api.github.com only.",
        "Stored: issue/PR number, title, state, labels, URLs, timestamps, PR base/merge metadata and same-repository parsed closing references.",
        "Not stored: issue/PR bodies, comments, authors, files, commits, patches, chats or embeddings.",
        "The GitHub token is not persisted, logged, forwarded to ThemisDB or inherited by the backend/MCP process.",
        "The import is page-checkpointed and idempotent. A different repository requires a separate DevDB instance.",
        `${token ? "Authenticated" : "Unauthenticated"} full-history import; GitHub rate limits can stop incomplete work, which may be resumed safely.`,
        "MCP remains disabled until a separate explicit approval."
      ].join("\n\n")
    },
    "Initialize and import full history"
  );
  if (confirmation !== "Initialize and import full history") return false;

  const client = new DevDbClient(origin, undefined, 30_000);
  const bootstrap = await vscode.window.withProgress({
    location: vscode.ProgressLocation.Notification,
    title: "Initializing ThemisDB and importing GitHub history",
    cancellable: true
  }, async (progress, cancellation) => {
    const controller = new AbortController();
    const listener = cancellation.onCancellationRequested(() => controller.abort());
    if (cancellation.isCancellationRequested) controller.abort();
    try {
      try {
        return await bootstrapDevDb({
          target: client,
          repository,
          githubToken: token,
          signal: controller.signal,
          onProgress: message => progress.report({ message })
        });
      } catch (error) {
        if (controller.signal.aborted) {
          throw new SetupCancelled(
            "ThemisDB bootstrap cancelled. Confirmed pages and the checkpoint were retained; rerun setup to resume."
          );
        }
        throw error;
      }
    } finally {
      listener.dispose();
    }
  });
  const ready = transitionSetupState(
    healthy,
    "READY",
    { ...healthy.evidence, bootstrap }
  );
  await persistSetupState(stateStorage, ready);
  void vscode.window.showInformationMessage(
    `${repository} initialized: ${bootstrap.issue_count} issues and ${bootstrap.pr_count} pull requests. ` +
    "DevDB is ready; MCP remains disabled until explicitly enabled."
  );
  return true;
}

async function reconcileRuntimeState(
  registry: RepositoryRegistry,
  registration: RepositoryRegistration
): Promise<RepositoryRegistration> {
  if (registration.state !== "running") return registration;
  const childPid = registration.lifecycle_owner.pid;
  if (childPid !== null && processAlive(childPid)) {
    throw new Error(
      `Repository endpoint ${registration.base_url} is occupied by an owned or potentially unrelated process. ` +
      "The extension will not reclaim it by PID or port."
    );
  }
  try {
    await ensurePortFree(registration.port);
  } catch {
    throw new Error(
      `Repository endpoint ${registration.base_url} is occupied. ` +
      "Orphan ownership cannot be proven safely, so this extension will not reclaim it."
    );
  }
  return registry.update(registration.repository_id, current => ({
    ...current,
    state: "stopped",
    lifecycle_owner: { kind: "vsix-window", owner_id: null, pid: null, window_pid: null }
  }));
}

function processAlive(pid: number): boolean {
  try {
    process.kill(pid, 0);
    return true;
  } catch {
    return false;
  }
}

async function reviewState(
  storage: {
    get<T>(key: string): T | undefined;
    update(key: string, value: unknown): Thenable<void>;
  },
  origin: string,
  installation: SetupInstallationEvidence | null
): Promise<SetupState> {
  const state = beginSetupReview(
    readSetupState(storage),
    { origin, installation }
  );
  await persistSetupState(storage, state);
  return state;
}

async function nextState(
  storage: {
    get<T>(key: string): T | undefined;
    update(key: string, value: unknown): Thenable<void>;
  },
  state: SetupState,
  phase: "INSTALLED",
  evidence: SetupEvidence = state.evidence
): Promise<SetupState> {
  const next = transitionSetupState(state, phase, evidence);
  await persistSetupState(storage, next);
  return next;
}

function installationEvidence(installation: Installation): SetupInstallationEvidence {
  return {
    package: installation.packageName,
    release: installation.tag,
    source: installation.packageSource,
    sha256: installation.packageSha256,
    executable_sha256: installation.executableSha256,
    config_sha256: installation.configSha256
  };
}

function installationEvidenceFromSelection(
  release: string,
  asset: { name: string; source: string; sha256: string }
): SetupInstallationEvidence {
  return {
    package: asset.name,
    release,
    source: asset.source,
    sha256: asset.sha256,
    executable_sha256: null,
    config_sha256: null
  };
}

async function availablePortForRepository(
  repositoryId: string,
  usedPorts: readonly number[]
): Promise<number> {
  const first = deterministicPort(repositoryId);
  const count = PORT_RANGE.last - PORT_RANGE.first + 1;
  for (let offset = 0; offset < count; offset++) {
    const port = PORT_RANGE.first + (first - PORT_RANGE.first + offset) % count;
    if (usedPorts.includes(port)) continue;
    try {
      await ensurePortFree(port);
      return port;
    } catch {
      // An unrelated listener or unavailable address is skipped and never owned or terminated.
    }
  }
  throw new Error("No deterministic numeric-loopback port is available for this repository.");
}

async function progressTask<T>(
  title: string, run: (signal: AbortSignal, report: (message: string) => void) => Promise<T>
): Promise<T> {
  return vscode.window.withProgress({
    location: vscode.ProgressLocation.Notification, title, cancellable: true
  }, async (progress, token) => {
    const controller = new AbortController();
    const listener = token.onCancellationRequested(() => controller.abort());
    if (token.isCancellationRequested) controller.abort();
    try { return await run(controller.signal, message => progress.report({ message })); }
    catch (error) {
      if (controller.signal.aborted && error instanceof Error &&
          (error.name === "AbortError" || /^(Download|Extraction) cancelled\.$/.test(error.message))) {
        throw new SetupCancelled("ThemisDB setup cancelled. Completed installations and data are retained; unfinished installation attempts were removed.");
      }
      throw error;
    }
    finally { listener.dispose(); }
  });
}
