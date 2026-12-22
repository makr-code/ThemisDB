import assert from "node:assert/strict";
import Module from "node:module";
import { mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { test } from "node:test";
import type { Installation } from "../backendSetup";
import { SETUP_STATE_KEY, type SetupState } from "../setupState";

interface Scenario {
  cancelChoice?: boolean;
  deny?: "lookup" | "install" | "start" | "use";
  remote?: boolean;
  trusted?: boolean;
  failure?: boolean;
  cancelInstall?: boolean;
}

async function runScenario(scenario: Scenario = {}) {
  const globalStorage = mkdtempSync(join(tmpdir(), "themis-setup-wizard-"));
  const handlers = new Map<string, () => Promise<void>>();
  const events: string[] = [];
  const notices: string[] = [];
  const errors: string[] = [];
  const stateValues = new Map<string, unknown>();
  const phases: string[] = [];
  const installation: Installation = {
    directory: join(globalStorage, "backends", "repositories", "a".repeat(64)),
    runtimeIdentity: "b".repeat(64),
    executable: "fixture-not-executed", config: "fixture-not-loaded", model: false,
    tag: "v2.4.0-alpha", port: 28092, executableSha256: "a".repeat(64), configSha256: "b".repeat(64),
    packageName: "backend.zip",
    packageSource: "https://github.com/makr-code/ThemisDB/releases/download/v2.4.0-alpha/backend.zip",
    packageSha256: "a".repeat(64)
  };
  const vscode = {
    env: { remoteName: scenario.remote ? "ssh-remote" : undefined },
    ProgressLocation: { Notification: 15 },
    ConfigurationTarget: { Global: 1 },
    workspace: {
      isTrusted: scenario.trusted !== false,
      workspaceFolders: [{
        uri: { scheme: "file", fsPath: join(globalStorage, "repo") }
      }],
      getConfiguration() { return { async update() { events.push("settings"); } }; }
    },
    commands: {
      registerCommand(name: string, handler: () => Promise<void>) {
        handlers.set(name, handler);
        return { dispose() {} };
      }
    },
    window: {
      async showQuickPick(choices: Array<{ action?: string }>) {
        if (scenario.cancelChoice) return undefined;
        return choices.find(value => value.action === "install") ?? choices[0];
      },
      async showInputBox(options: { title?: string }) {
        if (options.title?.includes("current workspace repository") ||
            options.title?.includes("GitHub repository")) return "makr-code/ThemisDB";
        if (options.title?.includes("GitHub API token")) return "";
        return "28092";
      },
      async showInformationMessage(message: string, options: { detail?: string } = {}, ...choices: string[]) {
        notices.push(`${message}\n${options.detail ?? ""}`);
        if ((message.startsWith("Look up") && scenario.deny === "lookup") ||
            (message.startsWith("http://") && scenario.deny === "use")) return undefined;
        return choices[0];
      },
      async showWarningMessage(message: string, options: { detail?: string }, ...choices: string[]) {
        notices.push(`${message}\n${options.detail ?? ""}`);
        if ((message.includes("download and install") && scenario.deny === "install") ||
            (message.startsWith("Start ") && scenario.deny === "start") ||
            (message.startsWith("Initialize ") && scenario.deny === "use")) return undefined;
        return choices[0];
      },
      async showErrorMessage(message: string) { errors.push(message); },
      async withProgress(options: { title: string }, run: (progress: unknown, token: unknown) => Promise<unknown>) {
        return run({ report() {} }, {
          isCancellationRequested: scenario.cancelInstall && options.title.startsWith("Installing"),
          onCancellationRequested() { return { dispose() {} }; }
        });
      }
    }
  };
  const core = {
    ...require("../backendSetup") as typeof import("../backendSetup"),
    BackendProcess: class {
      running = false;
      async start() { events.push("start"); if (scenario.failure) throw new Error("backend failed verification"); this.running = true; }
      async stop() { events.push("stop"); this.running = false; }
      dispose() {}
    },
    async publishedReleases() {
      events.push("lookup");
      return [{ tag: "v2.4.0-alpha", preview: true, assets: [] }];
    },
    platformAsset() { return { name: "backend.zip", source: "https://github.com/makr-code/ThemisDB/releases/download/v2.4.0-alpha/backend.zip", size: 100, sha256: "a".repeat(64) }; },
    async installBackend(
      _root: string,
      _release: unknown,
      _asset: unknown,
      _port: number,
      _model: boolean,
      _repositoryId: string,
      signal: AbortSignal
    ) {
      events.push("install");
      signal.throwIfAborted();
      return installation;
    },
    async loadInstallation() { events.push("verify-files"); return installation; }
  };
  const devdb = {
    normalizeBaseUrl(value: string) {
      const url = new URL(value);
      if (url.protocol !== "http:") throw new Error("invalid origin");
      return url.origin;
    },
    DevDbClient: class {
      async checkHealth() { return { status: "reachable", base_url: "http://127.0.0.1:28092", errors: [] }; }
      async checkMcpCompatibility() {
        events.push("compatibility");
        return {
          status: "compatible",
          contract_version: 1,
          read_tools_version: 1,
          provider_name: "ThemisDB DevDB",
          database_schema_version: 1,
          embedding_generation: "not-used-for-read-only-snapshot-tools",
          server_version: { version: "2.4.0" },
          capabilities: {}
        };
      }
    }
  };
  const loader = Module as unknown as { _load: (request: string, parent: unknown, isMain: boolean) => unknown };
  const original = loader._load;
  const modulePath = require.resolve("../setupWizard");
  delete require.cache[modulePath];
  loader._load = function (request, parent, isMain) {
    if (request === "vscode") return vscode;
    if (request === "./backendSetup") return core;
    if (request === "./devdbClient") return devdb;
    if (request === "./devdbBootstrap") return {
      ...require("../devdbBootstrap") as typeof import("../devdbBootstrap"),
      async bootstrapDevDb() {
        events.push("bootstrap");
        return {
          repository: "makr-code/themisdb",
          database_schema_version: 1,
          issue_count: 100,
          pr_count: 100,
          completed_at: "2026-12-16T07:00:00.000Z"
        };
      }
    };
    return original.call(this, request, parent, isMain);
  };
  try {
    const wizard = require("../setupWizard") as typeof import("../setupWizard");
    wizard.registerSetup({
      subscriptions: [],
      globalStorageUri: { scheme: "file", fsPath: globalStorage },
      globalState: {
        get<T>(key: string) { return stateValues.get(key) as T | undefined; },
        async update(key: string, value: unknown) {
          stateValues.set(key, value);
          if (key === "themisdbDevdb.lastSetupDirectory") events.push("receipt-pointer");
          if (key === SETUP_STATE_KEY) phases.push((value as SetupState).phase);
        }
      }
    } as unknown as import("vscode").ExtensionContext, {
      appendLine() {}, show() {}
    } as unknown as import("vscode").OutputChannel);
    assert.equal(events.length, 0, "registration must not contact GitHub, write, start or activate MCP");
    const setup = handlers.get("themisdbDevdb.setup");
    assert.ok(setup);
    await setup();
    try {
      const manifest = JSON.parse(readFileSync(
        join(globalStorage, "repository-registry.json"), "utf8"
      )) as { repositories: Array<{ setup: { phase: string } }> };
      if (manifest.repositories[0]) phases.push(manifest.repositories[0].setup.phase);
    } catch { /* setup can be cancelled before registry creation */ }
    rmSync(globalStorage, { recursive: true, force: true });
    return { events, errors, notices, handlers, phases };
  } finally { loader._load = original; delete require.cache[modulePath]; }
}

test("guided setup has independent lookup, download, process-start and settings consent gates", async () => {
  assert.deepEqual((await runScenario({ cancelChoice: true })).events, []);
  assert.deepEqual((await runScenario({ deny: "lookup" })).events, []);
  assert.deepEqual((await runScenario({ deny: "install" })).events, ["lookup"]);
  assert.deepEqual((await runScenario({ deny: "start" })).events, ["lookup", "install"]);
  assert.deepEqual((await runScenario({ deny: "use" })).events, ["lookup", "install", "verify-files", "start", "compatibility"]);
  const allowed = await runScenario();
  assert.deepEqual(allowed.events, ["lookup", "install", "verify-files", "start", "compatibility", "bootstrap"]);
  assert.deepEqual(allowed.phases, ["READY"]);
  assert.deepEqual(allowed.errors, []);
  assert.ok(allowed.notices.some(text => text.includes("NOT GA") && text.includes("SHA-256")));
  assert.ok(allowed.notices.some(text => text.includes("NOT sandboxed") && text.includes("No automatic startup")));
  assert.ok(allowed.notices.some(text => text.includes("Not stored: issue/PR bodies")));
});

test("untrusted and remote windows cannot provision or start, and verification failures do not save the URL", async () => {
  for (const scenario of [{ trusted: false }, { remote: true }]) {
    const result = await runScenario(scenario);
    assert.deepEqual(result.events, []);
    assert.equal(result.errors.length, 1);
  }
  const failed = await runScenario({ failure: true });
  assert.ok(!failed.events.includes("settings"));
  assert.deepEqual(failed.phases, ["INSTALLED"]);
  assert.match(failed.errors[0], /failed verification/);
});

test("stop command does not touch processes that this window did not start", async () => {
  const result = await runScenario({ cancelChoice: true });
  await result.handlers.get("themisdbDevdb.stopBackend")!();
  assert.deepEqual(result.events, []);
  assert.ok(result.notices.some(text => text.includes("No process was stopped")));
});

test("user cancellation does not start a backend, change settings or report success/error", async () => {
  const result = await runScenario({ cancelInstall: true });
  assert.deepEqual(result.events, ["lookup", "install"]);
  assert.deepEqual(result.errors, []);
  assert.ok(result.notices.some(text => text.includes("setup cancelled")));
});
