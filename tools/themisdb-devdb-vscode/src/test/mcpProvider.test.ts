import assert from "node:assert/strict";
import { execFileSync, spawnSync } from "node:child_process";
import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import Module from "node:module";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { test } from "node:test";
import {
  beginSetupReview, evidenceFromCompatibility, notInstalledState,
  SETUP_STATE_KEY, transitionSetupState
} from "../setupState";
import { RepositoryRegistry, repositoryIdForPath } from "../repositoryRegistry";

test("MCP is explicitly enabled, scoped to user origin, and invalidated on configuration change", async (t) => {
  const commands = new Map<string, () => Promise<void>>();
  const contextValues = new Map<string, unknown>();
  const errors: string[] = [];
  const information: string[] = [];
  let choice: string | undefined;
  let origin = "http://127.0.0.1:28091";
  let configChanged: ((event: { affectsConfiguration(key: string): boolean }) => void) | undefined;
  let foldersChanged: (() => void) | undefined;
  let provider: { provideMcpServerDefinitions(): Array<{ args: string[]; env: Record<string, unknown> }> } | undefined;
  let codeqlProvider: typeof provider;
  let selected: Array<Array<{ scheme: string; fsPath: string }> | undefined> = [];
  let delayedSelection: Promise<Array<{ scheme: string; fsPath: string }> | undefined> | undefined;
  let delayedWarning: Promise<string | undefined> | undefined;
  let warningDetail = "";
  let warningCount = 0;
  let pauseNextMcpDisable: Promise<void> | undefined;
  let secretReads = 0;
  let modelInputs: Array<string | undefined> = [];
  let modelProgressCalls = 0;
  const stateValues = new Map<string, unknown>();
  const healthyCompatibility = {
    status: "compatible" as const,
    contract_version: 1,
    read_tools_version: 1 as const,
    provider_name: "ThemisDB DevDB",
    database_schema_version: 1 as const,
    embedding_generation: "not-used-for-read-only-snapshot-tools" as const,
    server_version: { status: "ok", version: "2.4.0" },
    capabilities: {}
  };
  const healthyState = () => {
    const reviewed = beginSetupReview(
      notInstalledState(),
      { origin, installation: null }
    );
    const healthy = transitionSetupState(
      transitionSetupState(reviewed, "INSTALLED"),
      "HEALTHY",
      { ...reviewed.evidence, compatibility: evidenceFromCompatibility(healthyCompatibility) }
    );
    return transitionSetupState(healthy, "READY", {
      ...healthy.evidence,
      bootstrap: {
        repository: "makr-code/themisdb",
        database_schema_version: 1,
        issue_count: 8000,
        pr_count: 8200,
        completed_at: "2026-12-16T07:00:00.000Z"
      }
    });
  };
  stateValues.set(SETUP_STATE_KEY, healthyState());
  const globalStorage = mkdtempSync(join(tmpdir(), "themis-vsix-registry-"));
  const workspaceRoot = join(globalStorage, "workspace");
  const workspaceIdentity = repositoryIdForPath(workspaceRoot);
  const registry = new RepositoryRegistry(globalStorage);
  await registry.initialize();
  await registry.create({
    workspace: workspaceIdentity,
    originUrl: null,
    githubRepository: "makr-code/themisdb",
    port: 28091,
    globalBackendsPath: join(globalStorage, "backends")
  });
  const repositoryStorage = registry.setupStorage(workspaceIdentity.id);
  await repositoryStorage.update(SETUP_STATE_KEY, healthyState());
  let workspaceFolders = [{ uri: { scheme: "file", fsPath: workspaceRoot } }];
  const vscode = {
    ProgressLocation: { Notification: 1 },
    EventEmitter: class {
      event() {}
      fire() {}
      dispose() {}
    },
    McpStdioServerDefinition: class {
      constructor(public label: string, public command: string, public args: string[], public env: object) {}
    },
    lm: {
      registerMcpServerDefinitionProvider(id: string, value: typeof provider) {
        if (id === "themisdbDevdbReadOnly") provider = value;
        else if (id === "themisdbDevdbCodeql") codeqlProvider = value;
        else assert.fail(`Unexpected provider ${id}`);
        return { dispose() {} };
      }
    },
    commands: {
      registerCommand(name: string, handler: () => Promise<void>) {
        commands.set(name, handler);
        return { dispose() {} };
      },
      async executeCommand(_command: string, key: string, value: unknown) {
        contextValues.set(key, value);
        if (key === "themisdbDevdb.mcpEnabled" && value === false && pauseNextMcpDisable) {
          const pause = pauseNextMcpDisable;
          pauseNextMcpDisable = undefined;
          await pause;
        }
      }
    },
    workspace: {
      get workspaceFolders() { return workspaceFolders; },
      onDidChangeConfiguration(callback: typeof configChanged) { configChanged = callback; return { dispose() {} }; },
      onDidChangeWorkspaceFolders(callback: () => void) {
        foldersChanged = callback;
        return { dispose() {} };
      },
      getConfiguration() {
        return {
          inspect(key: string) {
            return key === "baseUrl"
              ? { globalValue: origin, workspaceValue: "http://127.0.0.1:9999" }
              : { globalValue: 2000, workspaceValue: 9999 };
          }
        };
      }
    },
    window: {
      createOutputChannel() { return { dispose() {} }; },
      async showWarningMessage(_message: string, options?: { detail?: string }) {
        warningCount++;
        warningDetail = options?.detail ?? "";
        return delayedWarning ?? choice;
      },
      async showOpenDialog() { return delayedSelection ?? selected.shift(); },
      async showInputBox() { return modelInputs.shift(); },
      async withProgress(_options: unknown, task: (progress: { report(): void }, token: { isCancellationRequested: boolean; onCancellationRequested(): { dispose(): void } }) => Promise<void>) {
        modelProgressCalls++;
        await task({ report() {} }, { isCancellationRequested: false, onCancellationRequested: () => ({ dispose() {} }) });
      },
      async showErrorMessage(message: string) { errors.push(message); },
      async showInformationMessage(message: string) { information.push(message); }
    }
  };
  const loader = Module as unknown as { _load: (request: string, parent: unknown, isMain: boolean) => unknown };
  const previous = loader._load;
  const previousFetch = globalThis.fetch;
  globalThis.fetch = (async (input: string | URL | Request, init?: RequestInit) => {
    const url = String(input);
    if (url.endsWith("/entities/devdb_bootstrap:v1")) {
      return new Response(JSON.stringify({
        blob: JSON.stringify({
          format: "themisdb-github-bootstrap-v1",
          schema_version: 1,
          status: "complete",
          repository: "makr-code/themisdb",
          indexes_ready: true,
          phase: "complete",
          next_page: 1,
          started_at: "2026-12-16T06:00:00.000Z",
          updated_at: "2026-12-16T07:00:00.000Z",
          completed_at: "2026-12-16T07:00:00.000Z",
          issue_count: 8000,
          pr_count: 8200
        })
      }), { status: 200, headers: { "content-type": "application/json" } });
    }
    if (url.endsWith("/query/aql")) {
      const body = JSON.parse(String(init?.body ?? "{}"));
      return new Response(
        JSON.stringify({
          result: Array(body.query?.includes("IN issues") ? 8000 : 8200).fill(1),
          count: body.query?.includes("IN issues") ? 8000 : 8200
        }),
        { status: 200, headers: { "content-type": "application/json" } }
      );
    }
    const parsed = new URL(url);
    if (parsed.pathname === "/index/stats") {
      const table = parsed.searchParams.get("table");
      return Response.json(table === "issues" ? [
        { table, column: "number", type: "regular" },
        { table, column: "state", type: "regular" },
        { table, column: "title", type: "fulltext" }
      ] : [
        { table, column: "number", type: "regular" },
        { table, column: "state", type: "regular" },
        { table, column: "merged", type: "regular" },
        { table, column: "base", type: "regular" },
        { table, column: "title", type: "fulltext" }
      ]);
    }
    if (url.endsWith("/api/capabilities")) {
      return new Response(JSON.stringify({
        devdb_mcp: {
          contract_version: 1, read_tools_version: 1,
          provider_name: "ThemisDB DevDB", database_schema_version: 1,
          embedding_generation: "not-used-for-read-only-snapshot-tools"
        }
      }), { status: 200, headers: { "content-type": "application/json" } });
    }
    return new Response(
      JSON.stringify({ status: "ok", version: "2.4.0" }),
      { status: 200, headers: { "content-type": "application/json" } }
    );
  }) as typeof fetch;
  loader._load = function (request, parent, isMain) {
    return request === "vscode" ? vscode : previous.call(this, request, parent, isMain);
  };
  try {
    const extension = require("../extension") as typeof import("../extension");
    extension.activate({
      subscriptions: [], extensionPath: resolve(__dirname, "../.."),
      globalStorageUri: { scheme: "file", fsPath: globalStorage },
      secrets: { async get() { secretReads++; return "secret"; } },
      globalState: {
        get<T>(key: string) { return stateValues.get(key) as T | undefined; },
        async update(key: string, value: unknown) { stateValues.set(key, value); }
      }
    } as unknown as import("vscode").ExtensionContext);
    const download = commands.get("themisdbDevdb.downloadModel");
    assert.ok(download);
    modelInputs = ["https://huggingface.co/example/model/resolve/main/model.gguf", "model.gguf", "a".repeat(64), "1"];
    selected = [[{ scheme: "file", fsPath: resolve(__dirname, "../..") }]];
    choice = undefined;
    await download();
    assert.equal(modelProgressCalls, 0);
    assert.match(warningDetail, /Source: https:\/\/huggingface\.co/);
    assert.match(warningDetail, /Destination: .*model\.gguf/);
    assert.match(warningDetail, /not installed into or loaded by ThemisDB/);
    assert.equal(secretReads, 0);
    const pull = commands.get("themisdbDevdb.pullOllamaModel");
    assert.ok(pull);
    modelInputs = ["qwen:7b", "11434"];
    await pull();
    assert.equal(modelProgressCalls, 0);
    assert.match(warningDetail, /127\.0\.0\.1:11434\/api\/pull/);
    assert.match(warningDetail, /existing store managed by that Ollama service/);
    assert.match(warningDetail, /cannot enforce a size limit/);
    assert.match(warningDetail, /No GGUF export or ThemisDB integration/);
    modelInputs = ["https://evil"];
    await pull();
    assert.equal(modelProgressCalls, 0);
    assert.match(errors.at(-1) ?? "", /Invalid Ollama model/);
    modelInputs = [undefined];
    await pull();
    assert.equal(modelProgressCalls, 0);
    const ollama = require("../ollamaPull") as typeof import("../ollamaPull");
    const previousPull = ollama.pullOllamaModel;
    let pulled: { model: string; port: string } | undefined;
    try {
      ollama.pullOllamaModel = async (options) => { pulled = options; };
      modelInputs = ["qwen:7b", "11434"];
      choice = "Pull model";
      await pull();
      assert.equal(modelProgressCalls, 1);
      assert.equal(pulled?.model, "qwen:7b");
      assert.equal(pulled?.port, "11434");
      assert.match(information.at(-1) ?? "", /not independently verified/);
    } finally {
      ollama.pullOllamaModel = previousPull;
      choice = undefined;
    }
    assert.ok(provider);
    assert.deepEqual(provider.provideMcpServerDefinitions(), []);
    const enablePlugin = commands.get("themisdbDevdb.enableAgentPlugin");
    const disablePlugin = commands.get("themisdbDevdb.disableAgentPlugin");
    assert.ok(enablePlugin && disablePlugin);
    await enablePlugin();
    assert.match(warningDetail, /may enable the plugin in Copilot immediately/);
    assert.equal(contextValues.get("themisdbDevdb.agentPluginEnabled"), false);
    choice = "Make plugin available";
    await enablePlugin();
    assert.equal(contextValues.get("themisdbDevdb.agentPluginEnabled"), true);
    assert.match(information.at(-1) ?? "", /may be enabled in Copilot/);
    await disablePlugin();
    assert.equal(contextValues.get("themisdbDevdb.agentPluginEnabled"), false);
    let approvePlugin: ((value: string | undefined) => void) | undefined;
    delayedWarning = new Promise((resolve) => { approvePlugin = resolve; });
    const pendingPlugin = enablePlugin();
    await new Promise((resolve) => setTimeout(resolve, 0));
    await disablePlugin();
    assert.ok(approvePlugin);
    approvePlugin("Make plugin available");
    await pendingPlugin;
    assert.equal(contextValues.get("themisdbDevdb.agentPluginEnabled"), false);
    delayedWarning = undefined;
    choice = undefined;
    const enable = commands.get("themisdbDevdb.enableMcp");
    const disable = commands.get("themisdbDevdb.disableMcp");
    assert.ok(enable && disable);
    let resumeDisable!: () => void;
    pauseNextMcpDisable = new Promise((resolve) => { resumeDisable = resolve; });
    const warningCountBeforeRace = warningCount;
    choice = "Enable MCP";
    const pendingEnable = enable();
    await disable();
    resumeDisable();
    await pendingEnable;
    assert.equal(warningCount, warningCountBeforeRace);
    assert.deepEqual(provider.provideMcpServerDefinitions(), []);
    assert.equal(contextValues.get("themisdbDevdb.mcpEnabled"), false);
    let approveMcp!: (value: string | undefined) => void;
    delayedWarning = new Promise((resolve) => { approveMcp = resolve; });
    const pendingApproval = enable();
    await new Promise((resolve) => setTimeout(resolve, 0));
    configChanged?.({ affectsConfiguration: (key) => key === "themisdbDevdb.requestTimeoutMs" });
    approveMcp("Enable MCP");
    await pendingApproval;
    assert.deepEqual(provider.provideMcpServerDefinitions(), []);
    assert.equal(contextValues.get("themisdbDevdb.mcpEnabled"), false);
    delayedWarning = undefined;
    choice = undefined;
    await repositoryStorage.update(SETUP_STATE_KEY, notInstalledState());
    choice = "Enable MCP";
    await enable();
    assert.deepEqual(provider.provideMcpServerDefinitions(), []);
    assert.match(errors.at(-1) ?? "", /healthy setup/);
    await repositoryStorage.update(SETUP_STATE_KEY, healthyState());
    choice = undefined;
    await enable();
    assert.deepEqual(provider.provideMcpServerDefinitions(), []);
    choice = "Enable MCP";
    await enable();
    const [definition] = provider.provideMcpServerDefinitions();
    assert.equal(definition.args[1], origin);
    assert.equal(definition.args[2], "2000");
    assert.equal(definition.env.THEMIS_DEVDB_BEARER_TOKEN, "");
    assert.equal(JSON.stringify(definition).includes("secret"), false);
    assert.equal(secretReads, 0);
    assert.equal(contextValues.get("themisdbDevdb.mcpEnabled"), true);
    assert.equal(
      (repositoryStorage.get(SETUP_STATE_KEY) as { phase: string }).phase,
      "MCP_ENABLED"
    );
    await disable();
    assert.equal(
      (repositoryStorage.get(SETUP_STATE_KEY) as { phase: string }).phase,
      "READY"
    );
    assert.deepEqual(provider.provideMcpServerDefinitions(), []);
    assert.equal(information.at(-1), "DevDB MCP definition withdrawn. This does not guarantee process termination or revoke access or credentials. Check and stop any running or forwarded servers in the host's MCP controls.");
    await enable();
    assert.equal(provider.provideMcpServerDefinitions().length, 1);
    configChanged?.({ affectsConfiguration: (key) => key === "themisdbDevdb.requestTimeoutMs" });
    await new Promise(resolve => setTimeout(resolve, 50));
    assert.deepEqual(provider.provideMcpServerDefinitions(), []);
    assert.equal(contextValues.get("themisdbDevdb.mcpEnabled"), false);
    choice = "Enable MCP";
    await enable();
    assert.equal(provider.provideMcpServerDefinitions().length, 1);
    workspaceFolders = [
      { uri: { scheme: "file", fsPath: workspaceRoot } },
      { uri: { scheme: "file", fsPath: join(globalStorage, "second") } }
    ];
    foldersChanged?.();
    assert.deepEqual(provider.provideMcpServerDefinitions(), []);
    await new Promise(resolve => setTimeout(resolve, 50));
    assert.equal(contextValues.get("themisdbDevdb.mcpEnabled"), false);
    workspaceFolders = [];
    foldersChanged?.();
    assert.deepEqual(provider.provideMcpServerDefinitions(), []);
    workspaceFolders = [{ uri: { scheme: "file", fsPath: join(globalStorage, "replacement") } }];
    foldersChanged?.();
    await enable();
    assert.deepEqual(provider.provideMcpServerDefinitions(), []);
    assert.match(errors.at(-1) ?? "", /not configured/);
    workspaceFolders = [{ uri: { scheme: "file", fsPath: workspaceRoot } }];
    foldersChanged?.();
    await disable();

    assert.ok(codeqlProvider);
    const enableCodeql = commands.get("themisdbDevdb.enableCodeqlMcp");
    const disableCodeql = commands.get("themisdbDevdb.disableCodeqlMcp");
    assert.ok(enableCodeql && disableCodeql);
    const input = resolve(__dirname, "selected.sarif");
    const python = resolve(__dirname, "trusted-python");
    selected = [[{ scheme: "file", fsPath: input }], [{ scheme: "file", fsPath: python }]];
    choice = undefined;
    await enableCodeql();
    assert.deepEqual(codeqlProvider.provideMcpServerDefinitions(), []);
    assert.match(warningDetail, /may be sent to the selected Copilot model/);
    selected = [[{ scheme: "file", fsPath: input }], [{ scheme: "file", fsPath: python }]];
    choice = "Enable CodeQL MCP";
    await enableCodeql();
    const [codeql] = codeqlProvider.provideMcpServerDefinitions();
    assert.equal(codeql.args[0], "-I");
    assert.equal(codeql.args[1], "-B");
    assert.equal(codeql.args[2], "-c");
    assert.equal(codeql.args[5], "--input");
    assert.equal(codeql.args[6], input);
    assert.equal(codeql.env.THEMIS_DEVDB_BEARER_TOKEN, "");
    assert.equal(secretReads, 0);
    assert.equal(contextValues.get("themisdbDevdb.codeqlMcpEnabled"), true);
    const pythonAvailable = spawnSync("python", ["--version"]).status === 0;
    await t.test("bundled CodeQL server runs in isolated Python mode", { skip: !pythonAvailable }, () => {
      const directory = mkdtempSync(join(tmpdir(), "themis-codeql-test-"));
      try {
        const path = join(directory, "selected.sarif");
        writeFileSync(path, JSON.stringify({
          version: "2.1.0", runs: [{ tool: { driver: { name: "CodeQL" } }, results: [{
            ruleId: "cpp/example", message: { text: "PRIVATE" }, locations: []
          }] }]
        }));
        const args = [...codeql.args];
        args[6] = path;
        const output = execFileSync("python", args, {
          encoding: "utf8",
          input: '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"themis_codeql_findings","arguments":{}}}\n'
        });
        const reply = JSON.parse(output);
        assert.equal(JSON.parse(reply.result.content[0].text).result_count, 1);
        assert.equal(output.includes("PRIVATE"), false);
      } finally {
        rmSync(directory, { recursive: true, force: true });
      }
    });
    await disableCodeql();
    assert.equal(information.at(-1), "CodeQL snapshot MCP definition withdrawn. This does not guarantee process termination or revoke access or credentials. Check and stop any running or forwarded servers in the host's MCP controls.");
    assert.deepEqual(codeqlProvider.provideMcpServerDefinitions(), []);
    selected = [[{ scheme: "https", fsPath: input }]];
    await enableCodeql();
    assert.deepEqual(codeqlProvider.provideMcpServerDefinitions(), []);
    assert.match(errors.at(-1) ?? "", /absolute local file/);
    selected = [[{ scheme: "file", fsPath: "\\\\server\\share\\input.sarif" }]];
    await enableCodeql();
    assert.deepEqual(codeqlProvider.provideMcpServerDefinitions(), []);
    assert.match(errors.at(-1) ?? "", /absolute local file/);
    selected = [undefined];
    await enableCodeql();
    assert.deepEqual(codeqlProvider.provideMcpServerDefinitions(), []);
    let resolveSelection!: (value: Array<{ scheme: string; fsPath: string }> | undefined) => void;
    delayedSelection = new Promise((resolvePromise) => { resolveSelection = resolvePromise; });
    const pending = enableCodeql();
    await Promise.resolve();
    await disableCodeql();
    resolveSelection([{ scheme: "file", fsPath: input }]);
    await pending;
    delayedSelection = undefined;
    assert.deepEqual(codeqlProvider.provideMcpServerDefinitions(), []);
    await new Promise(resolve => setTimeout(resolve, 200));
  } finally {
    globalThis.fetch = previousFetch;
    loader._load = previous;
    rmSync(globalStorage, { recursive: true, force: true });
  }
});
