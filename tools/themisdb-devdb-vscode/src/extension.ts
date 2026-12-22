import * as vscode from "vscode";
import {
  DevDbClient,
  DevDbError,
  validateBearerToken
} from "./devdbClient";
import { LEGACY_SECRET_KEY, profileId, secretKey } from "./security";
import { isAbsolute, join } from "node:path";
import { promises as fs } from "node:fs";
import { mcpOrigin } from "./mcpSecurity";
import {
  DEVDB_MCP_ADAPTER_VERSION,
  DEVDB_MCP_CONTRACT_VERSION
} from "./mcpCompatibility";
import { openSecurityDashboard } from "./securityDashboard";
import { downloadModel, MAX_MODEL_BYTES, resolveDirectory, validateFilename, validateSource } from "./modelDownload";
import { pullOllamaModel, validateOllamaModel, validateOllamaPort } from "./ollamaPull";
import { registerSetup } from "./setupWizard";
import {
  RepositoryRegistry, resolveSingleWorkspaceRepository,
  type RepositoryRegistration
} from "./repositoryRegistry";
import { syncDevDb, type SyncTarget } from "./devdbSync";
import { syncRepositorySnapshot, type RepositorySyncTarget } from "./devdbRepositorySync";
import {
  importReviewedChat, inspectChatExport, loadReviewedChat, splitReviewedRefs,
  validateReviewedChat, type ChatIngestTarget
} from "./devdbChatIngest";
import {
  evidenceFromCompatibility, invalidateSetupState, persistSetupState,
  readSetupState, sanitizeSetupState, setupBootstrapEvidenceMatches, setupHealthyEvidenceMatches,
  transitionSetupState, withdrawMcpState
} from "./setupState";

const OUTPUT_CHANNEL_NAME = "ThemisDB DevDB";
const MCP_WITHDRAWAL_NOTICE = "This does not guarantee process termination or revoke access or credentials. Check and stop any running or forwarded servers in the host's MCP controls.";
const CODEQL_BOOTSTRAP =
  "import sys; sys.path.insert(0,sys.argv[1]); from codeql_sarif_mcp import main; raise SystemExit(main(sys.argv[2:]))";
let deactivateSetup: () => Promise<void> = async () => undefined;

export function activate(context: vscode.ExtensionContext): void {
  const output = vscode.window.createOutputChannel(OUTPUT_CHANNEL_NAME);
  const repositoryRegistry = new RepositoryRegistry(context.globalStorageUri.fsPath);
  context.subscriptions.push(output);
  deactivateSetup = registerSetup(context, output);
  void diagnoseLegacyGlobalEndpoint(context);
  context.subscriptions.push(vscode.commands.registerCommand(
    "themisdbDevdb.syncGithub",
    async () => {
      try {
        const registration = await currentRepository(context, repositoryRegistry);
        const origin = mcpOrigin(registration.base_url);
        const stateStorage = repositoryRegistry.setupStorage(registration.repository_id);
        const state = readSetupState(stateStorage);
        if ((state.phase !== "READY" && state.phase !== "MCP_ENABLED") ||
            state.evidence.origin !== origin ||
            state.evidence.bootstrap === null) {
          throw new DevDbError(
            "GitHub sync requires completed DevDB setup and matching READY evidence."
          );
        }
        const githubToken = await vscode.window.showInputBox({
          title: "GitHub incremental sync token (not stored)",
          password: true,
          prompt: "Optional metadata-read token for the current DevDB repository. The token remains in memory only for this sync."
        });
        if (githubToken === undefined) return;
        const repository = state.evidence.bootstrap.repository;
        const choice = await vscode.window.showWarningMessage(
          `Sync ${repository} into ${origin}?`,
          {
            modal: true,
            detail: "Fetches GitHub issue and PR metadata sorted by most recently updated, writes only records newer than the durable sync watermark, and advances the checkpoint after every confirmed page. Bodies, comments, authors, files, commits, chats and embeddings are not imported. The token is not persisted or sent to ThemisDB. Existing data is retained."
          },
          "Sync GitHub metadata"
        );
        if (choice !== "Sync GitHub metadata") return;
        const client = new DevDbClient(origin, undefined, 30_000);
        const result = await vscode.window.withProgress({
          location: vscode.ProgressLocation.Notification,
          title: `Syncing ${repository}`,
          cancellable: true
        }, async (progress, cancellation) => {
          const controller = new AbortController();
          const listener = cancellation.onCancellationRequested(() => controller.abort());
          if (cancellation.isCancellationRequested) controller.abort();
          try {
            return await syncDevDb({
              target: client as SyncTarget,
              repository,
              githubToken,
              signal: controller.signal,
              onProgress: message => progress.report({ message })
            });
          } finally {
            listener.dispose();
          }
        });
        void vscode.window.showInformationMessage(
          `GitHub sync complete: ${result.issues_updated} issues and ` +
          `${result.prs_updated} PRs updated; ${result.pr_snapshots_updated} PR ` +
          `file/commit snapshot pairs refreshed through ${result.synced_through}.`
        );
      } catch (error) {
        output.appendLine(`GitHub sync: ${errorMessage(error)}`);
        output.show(true);
        void vscode.window.showErrorMessage(
          `ThemisDB GitHub sync failed: ${errorMessage(error)}`
        );
      }
    }
  ));
  context.subscriptions.push(vscode.commands.registerCommand(
    "themisdbDevdb.syncRepository",
    async () => {
      try {
        if (!vscode.workspace.isTrusted) {
          throw new DevDbError("Repository ingestion requires a trusted VS Code window.");
        }
        const registration = await currentRepository(context, repositoryRegistry);
        const origin = mcpOrigin(registration.base_url);
        const stateStorage = repositoryRegistry.setupStorage(registration.repository_id);
        const state = readSetupState(stateStorage);
        if ((state.phase !== "READY" && state.phase !== "MCP_ENABLED") ||
            state.evidence.origin !== origin) {
          throw new DevDbError(
            "Repository sync requires completed DevDB setup for the configured origin."
          );
        }
        const selected = await vscode.window.showOpenDialog({
          title: "Select repository root to snapshot into local DevDB",
          canSelectFiles: false,
          canSelectFolders: true,
          canSelectMany: false
        });
        if (!selected?.length || selected[0].scheme !== "file") return;
        const root = await resolveDirectory(localSelectedPath(selected[0]));
        const selectedIdentity = process.platform === "win32"
          ? (await fs.realpath(root)).toLowerCase()
          : await fs.realpath(root);
        const registeredIdentity = process.platform === "win32"
          ? (await fs.realpath(registration.path_identity.root)).toLowerCase()
          : await fs.realpath(registration.path_identity.root);
        if (selectedIdentity !== registeredIdentity) {
          throw new DevDbError(
            "Repository snapshot requires the root registered for this workspace. No other repository will be scanned."
          );
        }
        const confirmation = await vscode.window.showWarningMessage(
          `Snapshot trusted text files from ${root}?`,
          {
            modal: true,
            detail: "Scans regular UTF-8 text files only; skips symlinks, dependencies/build/cache directories, credential-like filenames and known private-key/token patterns. Per-file, file-count and total-byte limits apply. Content is written to this loopback DevDB as repo_files snapshots. The read-only MCP permits only exact-path hash-verified reads, never listing or arbitrary queries. Large content may be represented by metadata only. Deleted files become tombstones. No file leaves the host."
          },
          "Snapshot repository"
        );
        if (confirmation !== "Snapshot repository") return;
        const client = new DevDbClient(origin, undefined, 30_000);
        const result = await vscode.window.withProgress({
          location: vscode.ProgressLocation.Notification,
          title: "Snapshotting repository into DevDB",
          cancellable: true
        }, async (progress, cancellation) => {
          const controller = new AbortController();
          const listener = cancellation.onCancellationRequested(() => controller.abort());
          if (cancellation.isCancellationRequested) controller.abort();
          try {
            return await syncRepositorySnapshot({
              target: client as RepositorySyncTarget,
              root,
              signal: controller.signal,
              onProgress: message => progress.report({ message })
            });
          } finally {
            listener.dispose();
          }
        });
        void vscode.window.showInformationMessage(
          `Repository snapshot complete: ${result.files_added} added, ` +
          `${result.files_updated} updated, ${result.files_deleted} deleted, ` +
          `${result.files_skipped} skipped.`
        );
      } catch (error) {
        output.appendLine(`Repository sync: ${errorMessage(error)}`);
        output.show(true);
        void vscode.window.showErrorMessage(
          `ThemisDB repository sync failed: ${errorMessage(error)}`
        );
      }
    }
  ));
  context.subscriptions.push(vscode.commands.registerCommand(
    "themisdbDevdb.importReviewedChat",
    async () => {
      try {
        const registration = await currentRepository(context, repositoryRegistry);
        const origin = mcpOrigin(registration.base_url);
        const state = readSetupState(
          repositoryRegistry.setupStorage(registration.repository_id)
        );
        if ((state.phase !== "READY" && state.phase !== "MCP_ENABLED") ||
            state.evidence.origin !== origin ||
            state.evidence.bootstrap === null) {
          throw new DevDbError(
            "Reviewed chat import requires completed DevDB setup for the configured origin."
          );
        }
        const source = await vscode.window.showQuickPick([
          {
            label: "Prepare a VS Code chat export",
            detail: "Inspect metadata locally, then review and enter a redacted summary."
          },
          {
            label: "Import a cloud-chat reviewed summary JSON",
            detail: "Use a separately prepared, already-redacted file; no cloud service is contacted."
          }
        ], {
          title: "Reviewed chat source",
          placeHolder: "No automatic local or cloud chat discovery is performed."
        });
        if (source === undefined) return;
        const cloudReviewed = source.label.startsWith("Import a cloud-chat");
        const selected = await vscode.window.showOpenDialog({
          title: cloudReviewed
            ? "Select one reviewed cloud-chat summary JSON"
            : "Select one VS Code chat export to inspect",
          canSelectFiles: true,
          canSelectFolders: false,
          canSelectMany: false,
          filters: {
            [cloudReviewed ? "Reviewed summary JSON" : "VS Code chat export"]: ["json"]
          }
        });
        if (!selected?.length || selected[0].scheme !== "file") return;
        const repository = state.evidence.bootstrap.repository;
        if (cloudReviewed) {
          const reviewed = await loadReviewedChat(localSelectedPath(selected[0]));
          const confirmation = await vscode.window.showWarningMessage(
            `Import reviewed cloud-chat summary ${reviewed.reviewed_id}?`,
            {
              modal: true,
              detail: "Attest that this externally prepared file contains only a reviewed, redacted summary, timestamp and explicit references. The extension did not contact a cloud provider and will not store raw transcript content."
            },
            "I reviewed and attest"
          );
          if (confirmation !== "I reviewed and attest") return;
          const client = new DevDbClient(origin, undefined, 30_000);
          const id = await importReviewedChat(client as ChatIngestTarget, reviewed);
          void vscode.window.showInformationMessage(
            `Reviewed cloud-chat summary imported as ${id}; no transcript was stored.`
          );
          return;
        }
        const inspection = await inspectChatExport(localSelectedPath(selected[0]), repository);
        const reviewedId = await vscode.window.showInputBox({
          title: "Reviewed chat ID",
          prompt: "Stable, non-sensitive identifier. Reusing it replaces the prior reviewed summary.",
          validateInput(value) {
            try {
              validateReviewedChat({
                reviewed_id: value,
                summary: "validation placeholder",
                created_at: "2026-01-01T00:00:00Z",
                refs: []
              });
              return undefined;
            } catch { return "Use 1-128 letters, digits, dot, underscore or hyphen."; }
          }
        });
        if (reviewedId === undefined) return;
        const summary = await vscode.window.showInputBox({
          title: "Reviewed and redacted chat summary",
          prompt: "Maximum 8192 UTF-8 bytes. Do not paste a transcript, secrets, credentials or personal data.",
          validateInput(value) {
            try {
              validateReviewedChat({
                reviewed_id: reviewedId,
                summary: value,
                created_at: "2026-01-01T00:00:00Z",
                refs: []
              });
              return undefined;
            } catch { return "Enter a non-empty redacted summary within 8192 UTF-8 bytes."; }
          }
        });
        if (summary === undefined) return;
        const createdAt = await vscode.window.showInputBox({
          title: "Reviewed chat timestamp",
          value: new Date().toISOString(),
          prompt: "ISO-8601 timestamp with timezone for the summarized session.",
          validateInput(value) {
            try {
              validateReviewedChat({
                reviewed_id: reviewedId, summary, created_at: value, refs: []
              });
              return undefined;
            } catch { return "Enter an ISO-8601 timestamp with timezone."; }
          }
        });
        if (createdAt === undefined) return;
        const refsText = await vscode.window.showInputBox({
          title: "Explicit chat references",
          value: inspection.suggested_refs.join(", "),
          prompt: `${inspection.request_count} requests inspected; explicit same-repository URL suggestions only. Confirm comma-separated issue:, pr:, commit: or file: refs.${inspection.suggestions_truncated ? " Suggestions truncated at 32." : ""}`,
          validateInput(value) {
            try {
              validateReviewedChat({
                reviewed_id: reviewedId,
                summary,
                created_at: createdAt,
                refs: splitReviewedRefs(value)
              });
              return undefined;
            } catch { return "Use at most 32 unique valid issue:, pr:, commit: or file: references."; }
          }
        });
        if (refsText === undefined) return;
        const reviewed = validateReviewedChat({
          reviewed_id: reviewedId,
          summary,
          created_at: createdAt,
          refs: splitReviewedRefs(refsText)
        });
        const confirmation = await vscode.window.showWarningMessage(
          `Import reviewed chat summary ${reviewed.reviewed_id}?`,
          {
            modal: true,
            detail: "Attest that the summary is redacted, contains no raw transcript, secrets or personal data, and that every supplied reference was reviewed. Only the summary, timestamp and references are sent to the configured loopback DevDB."
          },
          "I reviewed and attest"
        );
        if (confirmation !== "I reviewed and attest") return;
        const client = new DevDbClient(origin, undefined, 30_000);
        const id = await importReviewedChat(client as ChatIngestTarget, reviewed);
        void vscode.window.showInformationMessage(
          `Reviewed chat summary imported as ${id}; no transcript was stored.`
        );
      } catch (error) {
        output.appendLine(`Reviewed chat import: ${errorMessage(error)}`);
        output.show(true);
        void vscode.window.showErrorMessage(
          `ThemisDB reviewed chat import failed: ${errorMessage(error)}`
        );
      }
    }
  ));
  context.subscriptions.push(vscode.commands.registerCommand(
    "themisdbDevdb.openSecurityDashboard", () => openSecurityDashboard()
  ));
  context.subscriptions.push(vscode.commands.registerCommand(
    "themisdbDevdb.showSetupState", async () => {
      output.show(true);
      output.appendLine("=== DevDB setup state manifest (sanitized) ===");
      try {
        const registration = await currentRepository(context, repositoryRegistry);
        output.appendLine(JSON.stringify({
          repository_id: registration.repository_id,
          origin: registration.origin_identity,
          path: registration.path_identity,
          data_directory: registration.data_directory,
          base_url: registration.base_url,
          port: registration.port,
          runtime: registration.install_runtime_identity,
          lifecycle: registration.lifecycle_owner,
          setup: sanitizeSetupState(readSetupState(
            repositoryRegistry.setupStorage(registration.repository_id)
          ))
        }, null, 2));
      } catch (error) {
        output.appendLine(JSON.stringify({
          status: "not-configured",
          reason: errorMessage(error)
        }, null, 2));
      }
    }
  ));
  context.subscriptions.push(vscode.commands.registerCommand("themisdbDevdb.pullOllamaModel", async () => {
    try {
      const model = await vscode.window.showInputBox({
        title: "Ollama model", prompt: "Lowercase name or namespace/name, optionally followed by :tag.",
        validateInput: (value) => { try { validateOllamaModel(value); return undefined; } catch { return "Invalid Ollama model name."; } }
      });
      if (model === undefined) return;
      validateOllamaModel(model);
      const port = await vscode.window.showInputBox({
        title: "Local Ollama port", value: "11434", prompt: "Only HTTP on 127.0.0.1 is supported.",
        validateInput: (value) => { try { validateOllamaPort(value); return undefined; } catch { return "Enter a port from 1 to 65535."; } }
      });
      if (port === undefined) return;
      validateOllamaPort(port);
      const confirmation = await vscode.window.showWarningMessage(
        "Pull this model into the local Ollama store?",
        { modal: true, detail: `Source: registry configured by the Ollama service; model ${model}\nEndpoint: http://127.0.0.1:${port}/api/pull\nDestination: the existing store managed by that Ollama service (path unknown to this extension).\n\nOnly trust the service listening at this endpoint. It may contact external registries, download arbitrarily large data, and modify existing models or tags. This extension cannot enforce a size limit or independently verify SHA-256. Cancellation may not stop server-side work. No GGUF export or ThemisDB integration is performed. Review model license and safety.` },
        "Pull model"
      );
      if (confirmation !== "Pull model") return;
      await vscode.window.withProgress({
        location: vscode.ProgressLocation.Notification, title: "Ollama model pull", cancellable: true
      }, async (progress, token) => {
        const controller = new AbortController();
        const subscription = token.onCancellationRequested(() => controller.abort());
        if (token.isCancellationRequested) controller.abort();
        try {
          await pullOllamaModel({ model, port, signal: controller.signal, onProgress: (message) => progress.report({ message }) });
          void vscode.window.showInformationMessage(`Ollama reported pull success for ${model} in its store. SHA-256 was not independently verified; no GGUF export or ThemisDB load was performed.`);
        } finally {
          subscription.dispose();
        }
      });
    } catch (error) {
      void vscode.window.showErrorMessage(`${error instanceof Error ? error.message : "Ollama pull failed."} The Ollama store may have changed; check the service.`);
    }
  }));
  context.subscriptions.push(vscode.commands.registerCommand("themisdbDevdb.downloadModel", async () => {
    try {
      const source = await vscode.window.showInputBox({
        title: "Public Hugging Face GGUF resolve URL",
        prompt: "No credentials or query parameters. Only public files are supported.",
        validateInput: (value) => { try { validateSource(value); return undefined; } catch { return "Enter a public HTTPS huggingface.co resolve URL ending in .gguf, without a query or credentials."; } }
      });
      if (source === undefined) return;
      validateSource(source);
      const selected = await vscode.window.showOpenDialog({
        title: "Select a local destination directory", canSelectMany: false,
        canSelectFiles: false, canSelectFolders: true
      });
      if (!selected?.length) return;
      const directory = await resolveDirectory(localSelectedPath(selected[0]));
      const filename = await vscode.window.showInputBox({
        title: "Destination filename", prompt: "A new simple .gguf filename; existing files are never overwritten.",
        validateInput: (value) => { try { validateFilename(value); return undefined; } catch { return "Enter a portable filename ending in .gguf."; } }
      });
      if (filename === undefined) return;
      validateFilename(filename);
      const sha256 = await vscode.window.showInputBox({
        title: "Trusted SHA-256", prompt: "Enter the 64-digit SHA-256 from an independently trusted source.",
        validateInput: (value) => /^[0-9a-f]{64}$/i.test(value) ? undefined : "Enter exactly 64 hexadecimal digits."
      });
      if (sha256 === undefined) return;
      if (!/^[0-9a-f]{64}$/i.test(sha256)) throw new Error("A trusted SHA-256 digest is required.");
      const size = await vscode.window.showInputBox({
        title: "Maximum download size in MiB", value: "1024",
        prompt: "The download is stopped above this limit (maximum 32768 MiB).",
        validateInput: (value) => /^\d+$/.test(value) && Number(value) >= 1 && Number(value) <= MAX_MODEL_BYTES / 1048576 ? undefined : "Enter a whole number from 1 to 32768."
      });
      if (size === undefined) return;
      if (!/^\d+$/.test(size) || Number(size) < 1 || Number(size) > MAX_MODEL_BYTES / 1048576) throw new Error("Invalid size limit.");
      const confirmation = await vscode.window.showWarningMessage(
        "Download this model file from Hugging Face?",
        { modal: true, detail: `Source: ${source}\nDestination: ${join(directory, filename)}\nMaximum: ${size} MiB\nExpected SHA-256: ${sha256}\n\nNetwork traffic and disk space are used. You are responsible for the model's license, safety and digest. The file is not installed into or loaded by ThemisDB, and compatibility is not verified.` },
        "Download"
      );
      if (confirmation !== "Download") return;
      await vscode.window.withProgress({
        location: vscode.ProgressLocation.Notification, title: "Downloading model", cancellable: true
      }, async (progress, token) => {
        const controller = new AbortController();
        const subscription = token.onCancellationRequested(() => controller.abort());
        if (token.isCancellationRequested) controller.abort();
        try {
          const target = await downloadModel({
            source, directory, filename, sha256, maxBytes: Number(size) * 1048576,
            signal: controller.signal,
            onProgress: (bytes) => progress.report({ message: `${(bytes / 1048576).toFixed(1)} MiB received` })
          });
          void vscode.window.showInformationMessage(`SHA-256 and GGUF magic verified file saved: ${target}. Full format and ThemisDB compatibility are not verified; it was not loaded.`);
        } finally {
          subscription.dispose();
        }
      });
    } catch (error) {
      void vscode.window.showErrorMessage(error instanceof Error ? error.message : "Model download failed.");
    }
  }));

  let pluginGeneration = 0;
  let pluginEnabled = false;
  let pluginContextUpdates = Promise.resolve();
  const syncPluginContext = () => {
    pluginContextUpdates = pluginContextUpdates.then(async () => {
      await vscode.commands.executeCommand("setContext", "themisdbDevdb.agentPluginEnabled", pluginEnabled);
    });
    return pluginContextUpdates;
  };
  const disableAgentPlugin = async () => {
    pluginGeneration++;
    pluginEnabled = false;
    await syncPluginContext();
  };
  void disableAgentPlugin();
  context.subscriptions.push(vscode.commands.registerCommand("themisdbDevdb.disableAgentPlugin", async () => {
    await disableAgentPlugin();
    vscode.window.showInformationMessage(
      "ThemisDB agent plugin withdrawn. Start a new Copilot session to stop previously loaded hooks."
    );
  }));
  context.subscriptions.push(vscode.commands.registerCommand("themisdbDevdb.enableAgentPlugin", async () => {
    const requestGeneration = ++pluginGeneration;
    pluginEnabled = false;
    await syncPluginContext();
    if (requestGeneration !== pluginGeneration) return;
    const choice = await vscode.window.showWarningMessage(
      "Make the ThemisDB agent plugin available in this window?",
      {
        modal: true,
        detail: "VS Code may enable the plugin in Copilot immediately after this confirmation. Its hook can run for tool calls and denies specific ThemisDB MCP mutations; it does not guard shell, HTTP, other clients, or unrecognized tool names. Review the plugin before continuing."
      },
      "Make plugin available"
    );
    if (choice !== "Make plugin available" || requestGeneration !== pluginGeneration) return;
    pluginEnabled = true;
    await syncPluginContext();
    if (requestGeneration !== pluginGeneration) return;
    vscode.window.showInformationMessage(
      "ThemisDB agent plugin is available and may be enabled in Copilot. Check its status and start a new session."
    );
  }));

  const changed = new vscode.EventEmitter<void>();
  let mcpDefinition: vscode.McpStdioServerDefinition | undefined;
  let mcpRepositoryId: string | undefined;
  let mcpWorkspaceIdentity: string | undefined;
  let mcpOriginUrl: string | undefined;
  let generation = 0;
  const disableMcp = async () => {
    generation++;
    mcpDefinition = undefined;
    const publishedRepositoryId = mcpRepositoryId;
    mcpRepositoryId = undefined;
    mcpWorkspaceIdentity = undefined;
    mcpOriginUrl = undefined;
    const contextUpdate = vscode.commands.executeCommand(
      "setContext",
      "themisdbDevdb.mcpEnabled",
      false
    );
    changed.fire();
    let storage: ReturnType<RepositoryRegistry["setupStorage"]> | undefined;
    let registration: RepositoryRegistration | undefined;
    try {
      registration = publishedRepositoryId
        ? await repositoryRegistry.find(publishedRepositoryId)
        : undefined;
      if (registration) storage = repositoryRegistry.setupStorage(registration.repository_id);
    } catch {
      // The definition is withdrawn even if persisted state cannot be reconciled.
    }
    const state = storage ? readSetupState(storage) : undefined;
    let next = state;
    try {
      if (state && registration) {
        const origin = mcpOrigin(registration.base_url);
        if (state.evidence.origin !== null && state.evidence.origin !== origin) {
          next = invalidateSetupState(state);
        } else if (state.phase === "MCP_ENABLED") {
          next = withdrawMcpState(state);
        }
      }
    } catch {
      if (state && state.phase !== "NOT_INSTALLED") {
        next = invalidateSetupState(state);
      }
    }
    if (state && storage && next && next !== state) {
      await persistSetupState(storage, next);
    }
    await contextUpdate;
  };
  void vscode.commands.executeCommand("setContext", "themisdbDevdb.mcpEnabled", false);
  context.subscriptions.push(changed, vscode.lm.registerMcpServerDefinitionProvider("themisdbDevdbReadOnly", {
    onDidChangeMcpServerDefinitions: changed.event,
    provideMcpServerDefinitions: () => {
      if (!mcpDefinition) return [];
      const registration = mcpRepositoryId
        ? repositoryRegistry.findSync(mcpRepositoryId)
        : undefined;
      if (workspaceIdentityToken() !== mcpWorkspaceIdentity ||
          !registration || registration.base_url !== mcpOriginUrl ||
          registration.path_identity.root !== resolveCurrentWorkspaceRoot()) {
        void disableMcp();
        return [];
      }
      return [mcpDefinition];
    }
  }));
  context.subscriptions.push(vscode.workspace.onDidChangeConfiguration((event) => {
    if (event.affectsConfiguration("themisdbDevdb.requestTimeoutMs")) {
      void disableMcp();
    }
  }));
  context.subscriptions.push(vscode.workspace.onDidChangeWorkspaceFolders?.(() => {
    void disableMcp();
  }) ?? { dispose() {} });
  context.subscriptions.push(vscode.commands.registerCommand("themisdbDevdb.disableMcp", async () => {
    await disableMcp();
    vscode.window.showInformationMessage(`DevDB MCP definition withdrawn. ${MCP_WITHDRAWAL_NOTICE}`);
  }));
  context.subscriptions.push(vscode.commands.registerCommand("themisdbDevdb.enableMcp", async () => {
    const disabling = disableMcp();
    const requestGeneration = generation;
    await disabling;
    if (generation !== requestGeneration) return;
    try {
      const registration = await currentRepository(context, repositoryRegistry);
      const storage = repositoryRegistry.setupStorage(registration.repository_id);
      const origin = mcpOrigin(registration.base_url);
      const timeoutSetting = vscode.workspace.getConfiguration("themisdbDevdb").inspect<number>("requestTimeoutMs");
      const timeout = timeoutSetting?.globalValue ?? timeoutSetting?.defaultValue ?? 15_000;
      const setupState = readSetupState(storage);
      if ((setupState.phase !== "READY" && setupState.phase !== "MCP_ENABLED") ||
          setupState.evidence.origin !== origin) {
        if (setupState.evidence.origin !== null && setupState.evidence.origin !== origin) {
          await persistSetupState(storage, invalidateSetupState(setupState));
        }
        throw new DevDbError(
          "DevDB MCP requires a healthy setup with completed bootstrap evidence for the exact configured origin. " +
          "Run ThemisDB setup and initialize a GitHub repository first."
        );
      }
      // Validate before publishing a definition; no stored credentials are loaded.
      new DevDbClient(origin, undefined, timeout);
      const choice = await vscode.window.showWarningMessage(
        `Enable unauthenticated read-only MCP for ${origin}?`,
        { modal: true, detail: "Copilot may read health and stored PR/issue data. A fixed read-only POST can scan all PRs on each page. No bearer token is used. Only trust the service currently listening at this origin." },
        "Enable MCP"
      );
      const stillSelected = async () => {
        const latest = await currentRepository(context, repositoryRegistry);
        return latest.repository_id === registration.repository_id &&
          latest.base_url === origin;
      };
      if (choice !== "Enable MCP" || generation !== requestGeneration || !await stillSelected()) {
        return;
      }
      const client = new DevDbClient(origin, undefined, timeout);
      const [compatibility, bootstrapManifest] = await Promise.all([
        client.checkMcpCompatibility(DEVDB_MCP_CONTRACT_VERSION),
        client.readBootstrapManifest(),
        client.verifyDevdbTraceabilityIndexes()
      ]);
      if (generation !== requestGeneration || !await stillSelected()) {
        await disableMcp();
        return;
      }
      const currentState = readSetupState(storage);
      if (!setupHealthyEvidenceMatches(currentState, origin, compatibility)) {
        await persistSetupState(storage, invalidateSetupState(currentState));
        throw new DevDbError("The live DevDB compatibility manifest no longer matches the healthy setup.");
      }
      const [issueCount, prCount] = await Promise.all([
        client.countBootstrapEntities("issues"),
        client.countBootstrapEntities("prs")
      ]);
      if (!setupBootstrapEvidenceMatches(currentState, bootstrapManifest, issueCount, prCount)) {
        await persistSetupState(storage, invalidateSetupState(currentState));
        throw new DevDbError(
          "The live DevDB bootstrap manifest or stored counts no longer match the completed setup."
        );
      }
      mcpDefinition = new vscode.McpStdioServerDefinition(
        "ThemisDB DevDB Read Only", process.execPath,
        [join(context.extensionPath, "dist", "mcpServer.js"), origin, String(timeout),
          String(DEVDB_MCP_CONTRACT_VERSION), DEVDB_MCP_ADAPTER_VERSION],
        { ELECTRON_RUN_AS_NODE: "1", NODE_OPTIONS: "", NODE_PATH: "", NODE_USE_ENV_PROXY: "",
          THEMIS_DEVDB_BEARER_TOKEN: "", HTTP_PROXY: "", HTTPS_PROXY: "",
          http_proxy: "", https_proxy: "", ALL_PROXY: "", all_proxy: "" },
        DEVDB_MCP_ADAPTER_VERSION
      );
      mcpRepositoryId = registration.repository_id;
      mcpWorkspaceIdentity = workspaceIdentityToken();
      mcpOriginUrl = registration.base_url;
      changed.fire();
      await Promise.resolve();
      await vscode.commands.executeCommand("setContext", "themisdbDevdb.mcpEnabled", true);
      if (generation !== requestGeneration) {
        await disableMcp();
        return;
      }
      await persistSetupState(
        storage,
        transitionSetupState(
          readSetupState(storage),
          "MCP_ENABLED",
          {
            ...readSetupState(storage).evidence,
            compatibility: evidenceFromCompatibility(compatibility)
          }
        )
      );
      vscode.window.showInformationMessage(
        `Read-only MCP enabled (contract v${compatibility.contract_version}); ` +
        "select it in the Copilot session's MCP tools."
      );
    } catch (error) {
      await disableMcp();
      vscode.window.showErrorMessage(errorMessage(error));
    }
  }));

  const codeqlChanged = new vscode.EventEmitter<void>();
  let codeqlDefinition: vscode.McpStdioServerDefinition | undefined;
  let codeqlGeneration = 0;
  const disableCodeqlMcp = async () => {
    codeqlGeneration++;
    codeqlDefinition = undefined;
    await vscode.commands.executeCommand("setContext", "themisdbDevdb.codeqlMcpEnabled", false);
    codeqlChanged.fire();
  };
  void vscode.commands.executeCommand("setContext", "themisdbDevdb.codeqlMcpEnabled", false);
  context.subscriptions.push(codeqlChanged, vscode.lm.registerMcpServerDefinitionProvider("themisdbDevdbCodeql", {
    onDidChangeMcpServerDefinitions: codeqlChanged.event,
    provideMcpServerDefinitions: () => codeqlDefinition ? [codeqlDefinition] : []
  }));
  context.subscriptions.push(vscode.commands.registerCommand("themisdbDevdb.disableCodeqlMcp", async () => {
    await disableCodeqlMcp();
    vscode.window.showInformationMessage(`CodeQL snapshot MCP definition withdrawn. ${MCP_WITHDRAWAL_NOTICE}`);
  }));
  context.subscriptions.push(vscode.commands.registerCommand("themisdbDevdb.enableCodeqlMcp", async () => {
    const disabling = disableCodeqlMcp();
    const requestGeneration = codeqlGeneration;
    await disabling;
    if (codeqlGeneration !== requestGeneration) return;
    try {
      const selected = await vscode.window.showOpenDialog({
        title: "Select one local CodeQL SARIF snapshot",
        canSelectMany: false, canSelectFiles: true, canSelectFolders: false,
        filters: { "SARIF": ["sarif", "json"] }
      });
      if (!selected?.length || codeqlGeneration !== requestGeneration) return;
      const input = localSelectedPath(selected[0]);
      const interpreter = await vscode.window.showOpenDialog({
        title: "Select a trusted Python 3.10+ executable",
        canSelectMany: false, canSelectFiles: true, canSelectFolders: false,
        ...(process.platform === "win32" ? { filters: { "Executable": ["exe"] } } : {})
      });
      if (!interpreter?.length || codeqlGeneration !== requestGeneration) return;
      const python = localSelectedPath(interpreter[0]);
      const choice = await vscode.window.showWarningMessage(
        "Enable read-only MCP for the selected CodeQL snapshot?",
        { modal: true, detail: `Python: ${python}\nSARIF: ${input}\nOnly trust the selected executable and file. Findings and paths may be sent to the selected Copilot model. The server does not read or write DevDB.` },
        "Enable CodeQL MCP"
      );
      if (choice !== "Enable CodeQL MCP" || codeqlGeneration !== requestGeneration) return;
      codeqlDefinition = new vscode.McpStdioServerDefinition(
        "ThemisDB CodeQL Snapshot Read Only", python,
        ["-I", "-B", "-c", CODEQL_BOOTSTRAP, join(context.extensionPath, "dist", "codeql"), "--input", input],
        { THEMIS_DEVDB_BEARER_TOKEN: "", HTTP_PROXY: "", HTTPS_PROXY: "",
          http_proxy: "", https_proxy: "", ALL_PROXY: "", all_proxy: "" },
        "0.1.2"
      );
      codeqlChanged.fire();
      await Promise.resolve();
      await vscode.commands.executeCommand("setContext", "themisdbDevdb.codeqlMcpEnabled", true);
      if (codeqlGeneration !== requestGeneration) {
        await disableCodeqlMcp();
        return;
      }
      vscode.window.showInformationMessage("CodeQL snapshot MCP enabled; select it in the Copilot session's MCP tools.");
    } catch (error) {
      await disableCodeqlMcp();
      vscode.window.showErrorMessage(errorMessage(error));
    }
  }));

  context.subscriptions.push(
    vscode.commands.registerCommand("themisdbDevdb.checkHealth", async () => {
      output.show(true);
      output.appendLine("=== Local DevDB health check ===");
      try {
        const client = await createClient(context);
        if (!client) {
          output.appendLine("Health check cancelled; no request sent.");
          return;
        }
        const result = await client.checkHealth();
        output.appendLine(JSON.stringify(result, null, 2));
        output.appendLine("Reachability is not a production-readiness or data-completeness assessment.");
        if (result.status !== "reachable") {
          vscode.window.showWarningMessage(`DevDB health check: ${result.status}. See the output channel.`);
        } else {
          vscode.window.showInformationMessage("DevDB endpoints are reachable. See the output channel.");
        }
      } catch (error) {
        reportError(output, error);
      }
    })
  );

  context.subscriptions.push(
    vscode.commands.registerCommand("themisdbDevdb.tracePullRequest", async () => {
      const number = await promptInteger("Pull request number", "42", 1);
      if (number === undefined) {
        return;
      }
      const offset = await promptInteger("Snapshot offset", "0", 0);
      if (offset === undefined) {
        return;
      }
      const limit = await promptInteger("Items per snapshot page (1–100)", "20", 1, 100);
      if (limit === undefined) {
        return;
      }

      output.show(true);
      output.appendLine(`=== Read-only PR trace #${number} ===`);
      try {
        const client = await createClient(context);
        if (!client) {
          output.appendLine("PR trace cancelled; no request sent.");
          return;
        }
        const result = await client.tracePullRequest(number, offset, limit);
        output.appendLine(JSON.stringify(result, null, 2));
        if (result.status === "not_imported") {
          vscode.window.showWarningMessage("PR metadata is not imported; this is not evidence that the PR is missing.");
        } else if (result.files.status === "not_imported" || result.commits.status === "not_imported") {
          vscode.window.showWarningMessage("PR trace is incomplete: one or more snapshots are not imported.");
        } else {
          vscode.window.showInformationMessage("Stored PR snapshots loaded. Freshness against GitHub is not checked.");
        }
      } catch (error) {
        reportError(output, error);
      }
    })
  );

  context.subscriptions.push(
    vscode.commands.registerCommand("themisdbDevdb.scanIssuePullRequests", async () => {
      const number = await promptInteger("Issue number", "7", 1);
      if (number === undefined) {
        return;
      }
      const offset = await promptInteger("Scan offset", "0", 0, 10_000);
      if (offset === undefined) {
        return;
      }
      const limit = await promptInteger("PRs per page (1–50)", "20", 1, 50);
      if (limit === undefined) {
        return;
      }
      const confirmation = await vscode.window.showWarningMessage(
        "Run one partial stored PR scan?",
        {
          modal: true,
          detail: "The fixed read-only query may inspect all stored PRs on the server before applying the page limit. This scan does not check GitHub freshness or establish completeness. No bearer token is sent."
        },
        "Run partial scan"
      );
      if (confirmation !== "Run partial scan") {
        return;
      }

      output.show(true);
      output.appendLine(`=== Partial stored PR scan for issue #${number} ===`);
      try {
        const config = vscode.workspace.getConfiguration("themisdbDevdb");
        const registration = await currentRepository(context, repositoryRegistry);
        const origin = registration.base_url;
        const timeout = config.get<number>("requestTimeoutMs", 15_000);
        const client = new DevDbClient(origin, undefined, timeout);
        const result = await client.scanIssuePrs(number, offset, limit);
        output.appendLine(`WARNING: ${result.user_notice}`);
        output.appendLine(JSON.stringify(result, null, 2));
        void vscode.window.showWarningMessage(result.user_notice);
      } catch (error) {
        reportError(output, error);
      }
    })
  );

  context.subscriptions.push(
    vscode.commands.registerCommand("themisdbDevdb.setBearerToken", async () => {
      try {
        const origin = (await currentRepository(context, repositoryRegistry)).base_url;
        const token = await vscode.window.showInputBox({
          title: `Store DevDB bearer token for ${origin}`,
          prompt: `Store a token for exactly ${origin} in this VS Code profile's SecretStorage namespace.`,
          password: true,
          ignoreFocusOut: true
        });
        if (token === undefined) {
          return;
        }
        validateBearerToken(token);
        const id = await profileId(context.globalState, true);
        if (!id) {
          throw new DevDbError("Cannot create the profile secret namespace.");
        }
        await context.secrets.store(secretKey(id, origin), token);
        vscode.window.showInformationMessage(`DevDB bearer token stored for ${origin}.`);
      } catch (error) {
        vscode.window.showErrorMessage(errorMessage(error));
      }
    })
  );

  context.subscriptions.push(
    vscode.commands.registerCommand("themisdbDevdb.clearBearerToken", async () => {
      try {
        const origin = (await currentRepository(context, repositoryRegistry)).base_url;
        const id = await profileId(context.globalState, false);
        if (id) {
          await context.secrets.delete(secretKey(id, origin));
        }
        await context.secrets.delete(LEGACY_SECRET_KEY);
        vscode.window.showInformationMessage(`Stored DevDB bearer token cleared for ${origin}.`);
      } catch (error) {
        vscode.window.showErrorMessage(errorMessage(error));
      }
    })
  );
}

export async function deactivate(): Promise<void> {
  await deactivateSetup();
}

async function diagnoseLegacyGlobalEndpoint(context: vscode.ExtensionContext): Promise<void> {
  const marker = "themisdbDevdb.legacyGlobalBaseUrlDiagnostic.v1";
  if (context.globalState.get(marker) === true) return;
  const legacy = vscode.workspace.getConfiguration("themisdbDevdb")
    .inspect<string>("baseUrl")?.globalValue;
  if (typeof legacy !== "string" || legacy.trim().length === 0) return;
  await context.globalState.update(marker, true);
  void vscode.window.showInformationMessage(
    "A legacy global themisdbDevdb.baseUrl setting was detected and is being ignored. " +
    "It will never be used as an endpoint or fallback. Run explicit ThemisDB setup for the current repository."
  );
}

function localSelectedPath(uri: vscode.Uri): string {
  const path = uri.fsPath;
  if (uri.scheme !== "file" || !isAbsolute(path) || path.startsWith("\\\\") || path.startsWith("//")) {
    throw new DevDbError("Select an absolute local file path.");
  }
  return path;
}

function workspaceIdentityToken(): string | undefined {
  try {
    return resolveSingleWorkspaceRepository(vscode.workspace.workspaceFolders).id;
  } catch {
    return undefined;
  }
}

function resolveCurrentWorkspaceRoot(): string | undefined {
  try {
    return resolveSingleWorkspaceRepository(vscode.workspace.workspaceFolders).root;
  } catch {
    return undefined;
  }
}

async function createClient(context: vscode.ExtensionContext): Promise<DevDbClient | undefined> {
  const config = vscode.workspace.getConfiguration("themisdbDevdb");
  const registry = new RepositoryRegistry(context.globalStorageUri.fsPath);
  const origin = (await currentRepository(context, registry)).base_url;
  const timeoutMs = config.get<number>("requestTimeoutMs", 15_000);
  const id = await profileId(context.globalState, false);
  const token = id ? await context.secrets.get(secretKey(id, origin)) : undefined;
  if (!token) {
    return new DevDbClient(origin, undefined, timeoutMs);
  }
  const useToken = "Send stored token";
  const noToken = "Continue without token";
  const choice = await vscode.window.showWarningMessage(
    `Send the stored DevDB token to ${origin}?`,
    { modal: true, detail: "Only approve this exact origin if you trust the service currently listening there." },
    useToken,
    noToken
  );
  if (choice !== useToken && choice !== noToken) {
    return undefined;
  }
  return new DevDbClient(origin, choice === useToken ? token : undefined, timeoutMs);
}

async function currentRepository(
  context: vscode.ExtensionContext,
  registry: RepositoryRegistry
): Promise<RepositoryRegistration> {
  const workspace = resolveSingleWorkspaceRepository(vscode.workspace.workspaceFolders);
  const registration = await registry.find(workspace.id);
  if (!registration || registration.path_identity.root !== workspace.root) {
    throw new DevDbError(
      "This workspace repository is not configured. Run ThemisDB DevDB setup explicitly; no other repository will be used."
    );
  }
  return registration;
}

async function promptInteger(
  title: string,
  defaultValue: string,
  minimum: number,
  maximum = Number.MAX_SAFE_INTEGER
): Promise<number | undefined> {
  const value = await vscode.window.showInputBox({
    title,
    value: defaultValue,
    validateInput: (candidate) => {
      if (!/^(0|[1-9][0-9]*)$/.test(candidate)) {
        return "Enter a whole number.";
      }
      const parsed = Number(candidate);
      return Number.isSafeInteger(parsed) && parsed >= minimum && parsed <= maximum
        ? undefined
        : `Enter a number from ${minimum} to ${maximum}.`;
    }
  });
  return value === undefined ? undefined : Number(value);
}

function reportError(output: vscode.OutputChannel, error: unknown): void {
  const message = errorMessage(error);
  output.appendLine(`Error: ${message}`);
  vscode.window.showErrorMessage(`ThemisDB DevDB: ${message}`);
}

function errorMessage(error: unknown): string {
  return error instanceof DevDbError || error instanceof Error ? error.message : String(error);
}
