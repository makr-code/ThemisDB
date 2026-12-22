import assert from "node:assert/strict";
import Module from "node:module";
import { test } from "node:test";

test("dashboard is inert until a valid action and dispatches only approved commands", async () => {
  const handlers = new Map<string, () => void>();
  const executed: Array<unknown[]> = [];
  const errors: string[] = [];
  let messageHandler: ((message: unknown) => Promise<void>) | undefined;
  let disposeHandler: (() => void) | undefined;
  let receiverDisposed = false;
  let options: unknown;
  let rejectNext = false;
  let release: (() => void) | undefined;
  let block = false;
  const webview = {
    html: "",
    onDidReceiveMessage(handler: typeof messageHandler) {
      messageHandler = handler;
      return { dispose() { receiverDisposed = true; } };
    }
  };
  const vscode = {
    ViewColumn: { Active: -1 },
    EventEmitter: class { event() {} fire() {} dispose() {} },
    lm: { registerMcpServerDefinitionProvider() { return { dispose() {} }; } },
    workspace: {
      onDidChangeConfiguration() { return { dispose() {} }; },
      getConfiguration() { return { inspect() { return {}; } }; }
    },
    commands: {
      registerCommand(name: string, handler: () => void) {
        handlers.set(name, handler);
        return { dispose() {} };
      },
      async executeCommand(...args: unknown[]) {
        executed.push(args);
        if (rejectNext) { rejectNext = false; throw new Error("sensitive details"); }
        if (block) await new Promise<void>((resolve) => { release = resolve; });
      }
    },
    window: {
      createOutputChannel() { return { dispose() {} }; },
      createWebviewPanel(_type: string, _title: string, _column: number, panelOptions: unknown) {
        options = panelOptions;
        return { webview, onDidDispose(handler: () => void) { disposeHandler = handler; } };
      },
      async showErrorMessage(message: string) { errors.push(message); }
    }
  };
  const loader = Module as unknown as { _load: (request: string, parent: unknown, isMain: boolean) => unknown };
  const original = loader._load;
  loader._load = function (request, parent, isMain) {
    return request === "vscode" ? vscode : original.call(this, request, parent, isMain);
  };
  try {
    const extension = require("../extension") as typeof import("../extension");
    extension.activate({
      subscriptions: [],
      globalStorageUri: { scheme: "file", fsPath: process.cwd() },
      globalState: {
        get() { return undefined; },
        async update() {}
      }
    } as unknown as import("vscode").ExtensionContext);
    const open = handlers.get("themisdbDevdb.openSecurityDashboard");
    assert.ok(open);
    await new Promise((resolve) => setImmediate(resolve));
    executed.length = 0;
    open();
    assert.deepEqual(executed, []);
    assert.deepEqual(options, { enableScripts: true, enableCommandUris: false, localResourceRoots: [] });
    assert.match(webview.html, /default-src 'none'; script-src 'nonce-[A-Za-z0-9+/=]+'; style-src 'nonce-[A-Za-z0-9+/=]+'; connect-src 'none'/);
    assert.match(webview.html, /<html lang="en">/);
    assert.match(webview.html, /may enable it in Copilot immediately after confirmation/);
    assert.match(webview.html, /does not guarantee process termination or revoke access or credentials/);
    assert.match(webview.html, /Check and stop running or forwarded servers in the host's MCP controls/);
    assert.equal((webview.html.match(/<button type="button"/g) ?? []).length, 11);
    assert.doesNotMatch(webview.html, /<a\b|<form\b|<iframe\b|https?:|command:/i);
    assert.ok(messageHandler);
    for (const bad of [null, [], "checkHealth", {}, { action: "checkHealth", token: "secret" },
      { action: "themisdbDevdb.setBearerToken" }, { action: "__proto__" },
      Object.create({ action: "checkHealth" })]) {
      await messageHandler(bad);
    }
    assert.deepEqual(executed, []);
    const allowed = [
      ["setup", "themisdbDevdb.setup"],
      ["syncGithub", "themisdbDevdb.syncGithub"],
      ["syncRepository", "themisdbDevdb.syncRepository"],
      ["importReviewedChat", "themisdbDevdb.importReviewedChat"],
      ["showSetupState", "themisdbDevdb.showSetupState"],
      ["enableAgentPlugin", "themisdbDevdb.enableAgentPlugin"],
      ["disableAgentPlugin", "themisdbDevdb.disableAgentPlugin"],
      ["enableDevdbMcp", "themisdbDevdb.enableMcp"],
      ["enableCodeqlMcp", "themisdbDevdb.enableCodeqlMcp"],
      ["tracePullRequest", "themisdbDevdb.tracePullRequest"],
      ["checkHealth", "themisdbDevdb.checkHealth"]
    ];
    for (const [action, command] of allowed) {
      await messageHandler({ action });
      assert.deepEqual(executed.at(-1), [command]);
    }
    block = true;
    const pending = messageHandler({ action: "enableDevdbMcp" });
    await messageHandler({ action: "enableCodeqlMcp" });
    assert.equal(executed.length, 12);
    assert.ok(release);
    release();
    await pending;
    block = false;
    rejectNext = true;
    await messageHandler({ action: "checkHealth" });
    assert.deepEqual(errors, ["The DevDB action could not be completed."]);
    assert.ok(disposeHandler);
    disposeHandler();
    assert.equal(receiverDisposed, true);
  } finally {
    loader._load = original;
  }
});
