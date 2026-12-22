import assert from "node:assert/strict";
import { mkdtempSync, readFileSync, rmSync } from "node:fs";
import Module from "node:module";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { test } from "node:test";
import { secretKey } from "../security";
import { RepositoryRegistry, repositoryIdForPath } from "../repositoryRegistry";

test("the extension no longer exposes a global endpoint selector", () => {
  const manifest = JSON.parse(readFileSync(resolve(__dirname, "../../package.json"), "utf8"));
  assert.equal(manifest.contributes.configuration.properties["themisdbDevdb.baseUrl"], undefined);
});

test("secret keys distinguish origin and profile and normalize equivalent origins", () => {
  assert.equal(secretKey("profile-a", "http://127.0.0.1:80/"), secretKey("profile-a", "http://127.0.0.1"));
  assert.notEqual(secretKey("profile-a", "http://127.0.0.1:28080"), secretKey("profile-a", "http://127.0.0.1:28091"));
  assert.notEqual(secretKey("profile-a", "http://127.0.0.1:28080"), secretKey("profile-b", "http://127.0.0.1:28080"));
});

test("commands require explicit per-origin token choice and ignore untrusted workspace endpoint", async () => {
  const commands = new Map<string, () => Promise<void>>();
  const secrets = new Map<string, string>();
  const state = new Map<string, unknown>();
  const requests: Array<{ url: string; method: string; body: string | null; authorization: string | null }> = [];
  const output: string[] = [];
  const warningMessages: string[] = [];
  const informationMessages: string[] = [];
  const inputQueue: string[] = [];
  const globalStorage = mkdtempSync(join(tmpdir(), "themis-security-registry-"));
  const workspaceRoot = join(globalStorage, "workspace");
  const workspaceIdentity = repositoryIdForPath(workspaceRoot);
  let globalOrigin = "http://127.0.0.1:28080";
  let workspaceOrigin = "http://127.0.0.1:9999";
  let promptChoice: string | undefined;
  let tokenInput: string | undefined = "first-token";
  let lastPrompt = "";

  const vscode = {
    EventEmitter: class {
      event() {}
      fire() {}
      dispose() {}
    },
    lm: { registerMcpServerDefinitionProvider() { return { dispose() {} }; } },
    commands: {
      registerCommand(name: string, handler: () => Promise<void>) {
        commands.set(name, handler);
        return { dispose() {} };
      },
      async executeCommand() {}
    },
    workspace: {
      isTrusted: false,
      workspaceFolders: [{ uri: { scheme: "file", fsPath: workspaceRoot } }],
      onDidChangeConfiguration() { return { dispose() {} }; },
      getConfiguration() {
        return {
          inspect() {
            return {
              defaultValue: "http://127.0.0.1:28091",
              globalValue: globalOrigin,
              workspaceValue: workspaceOrigin,
              workspaceFolderValue: workspaceOrigin
            };
          },
          get(_key: string, fallback: number) {
            return fallback;
          }
        };
      }
    },
    window: {
      createOutputChannel() {
        return {
          appendLine(line: string) { output.push(line); },
          show() {},
          dispose() {}
        };
      },
      async showInputBox() { return inputQueue.shift() ?? tokenInput; },
      async showWarningMessage(message: string) {
        lastPrompt = message;
        warningMessages.push(message);
        return promptChoice;
      },
      async showInformationMessage(message: string) { informationMessages.push(message); },
      async showErrorMessage(message: string) { output.push(message); }
    }
  };
  const context = {
    subscriptions: [],
    globalStorageUri: { scheme: "file", fsPath: globalStorage },
    globalState: {
      get(key: string) { return state.get(key); },
      async update(key: string, value: unknown) { state.set(key, value); }
    },
    secrets: {
      async get(key: string) { return secrets.get(key); },
      async store(key: string, value: string) { secrets.set(key, value); },
      async delete(key: string) { secrets.delete(key); }
    }
  };
  const originalFetch = globalThis.fetch;
  const moduleLoader = Module as unknown as {
    _load: (request: string, parent: unknown, isMain: boolean) => unknown
  };
  const originalLoad = moduleLoader._load;
  moduleLoader._load = function (request, parent, isMain) {
    return request === "vscode" ? vscode : originalLoad.call(this, request, parent, isMain);
  };
  globalThis.fetch = async (input, init) => {
    const url = String(input);
    requests.push({
      url,
      method: init?.method ?? "GET",
      body: typeof init?.body === "string" ? init.body : null,
      authorization: new Headers(init?.headers).get("authorization")
    });
    if (url.endsWith("/query/aql")) {
      return new Response(JSON.stringify({
        table: "prs", count: 1, result: [{ number: 42, fixes: ["issue:7"] }]
      }), { status: 200 });
    }
    return new Response('{"status":"ok"}', { status: 200 });
  };
  try {
    const registry = new RepositoryRegistry(globalStorage);
    await registry.initialize();
    await registry.create({
      workspace: workspaceIdentity,
      originUrl: null,
      githubRepository: "makr-code/themisdb",
      port: 28080,
      globalBackendsPath: join(globalStorage, "backends")
    });
    const extension = require("../extension") as typeof import("../extension");
    extension.activate(context as unknown as import("vscode").ExtensionContext);
    await new Promise(resolve => setTimeout(resolve, 0));
    assert.equal(state.get("themisdbDevdb.legacyGlobalBaseUrlDiagnostic.v1"), true);
    assert.equal(
      informationMessages.filter(message => message.includes("legacy global themisdbDevdb.baseUrl")).length,
      1
    );
    assert.match(informationMessages[0], /ignored.*never be used as an endpoint or fallback.*explicit ThemisDB setup/);
    extension.activate(context as unknown as import("vscode").ExtensionContext);
    await new Promise(resolve => setTimeout(resolve, 0));
    assert.equal(
      informationMessages.filter(message => message.includes("legacy global themisdbDevdb.baseUrl")).length,
      1
    );
    const manifest = JSON.parse(readFileSync(resolve(__dirname, "../../package.json"), "utf8"));
    assert.ok(manifest.activationEvents.includes("onCommand:themisdbDevdb.scanIssuePullRequests"));
    assert.ok(manifest.contributes.commands.some(
      (command: { command: string }) => command.command === "themisdbDevdb.scanIssuePullRequests"
    ));
    const run = async (name: string) => {
      const command = commands.get(`themisdbDevdb.${name}`);
      assert.ok(command);
      await command();
    };

    await run("setBearerToken");
    promptChoice = "Send stored token";
    await run("checkHealth");
    assert.match(lastPrompt, /http:\/\/127\.0\.0\.1:28080/);
    assert.equal(requests.length, 2);
    assert.equal(requests.every((request) => request.url.startsWith(globalOrigin)), true);
    assert.equal(requests.every((request) => request.authorization === "Bearer first-token"), true);

    globalOrigin = "http://127.0.0.1:28081";
    workspaceOrigin = "http://127.0.0.1:28080";
    await run("checkHealth");
    assert.equal(requests.slice(2).every((request) => request.url.startsWith("http://127.0.0.1:28080")), true);
    assert.equal(requests.slice(2).every((request) => request.authorization === "Bearer first-token"), true);

    tokenInput = "second-token";
    await run("setBearerToken");
    promptChoice = "Continue without token";
    await run("checkHealth");
    assert.match(lastPrompt, /http:\/\/127\.0\.0\.1:28080/);
    assert.equal(requests.slice(4).every((request) => request.authorization === null), true);
    promptChoice = undefined;
    await run("checkHealth");
    assert.equal(requests.length, 6);
    promptChoice = "Send stored token";
    await run("checkHealth");
    assert.equal(requests.slice(6).every((request) => request.authorization === "Bearer second-token"), true);
    await run("checkHealth");
    assert.match(lastPrompt, /http:\/\/127\.0\.0\.1:28080/);
    assert.equal(requests.slice(8).every((request) => request.authorization === "Bearer second-token"), true);

    state.set("themisdbDevdb.profileNamespace", "different-profile");
    await run("checkHealth");
    assert.equal(requests.slice(10).every((request) => request.authorization === null), true);
    assert.equal(output.some((line) => line.includes("first-token") || line.includes("second-token")), false);

    const beforeCancelledScan = requests.length;
    inputQueue.push("7", "0", "20");
    promptChoice = undefined;
    await run("scanIssuePullRequests");
    assert.equal(requests.length, beforeCancelledScan, "cancelled confirmation must not send a request");

    inputQueue.push("7", "0", "20");
    promptChoice = "Run partial scan";
    await run("scanIssuePullRequests");
    const scanRequest = requests.at(-1);
    assert.ok(scanRequest);
    assert.equal(scanRequest.method, "POST");
    assert.equal(scanRequest.url, "http://127.0.0.1:28080/query/aql");
    assert.equal(scanRequest.body, JSON.stringify({
      query: "FOR p IN prs LIMIT 0, 20 RETURN {number:p.number,fixes:p.fixes}", allow_full_scan: true
    }));
    assert.equal(scanRequest.authorization, null, "direct partial scan must never send a stored bearer token");
    const caveat = "This is a partial, single-page scan. Overall completeness and GitHub freshness are not established; a missing match does not prove that no PR references this issue.";
    assert.ok(output.some((line) => line === `WARNING: ${caveat}`));
    assert.ok(warningMessages.includes(caveat), "the caveat must be displayed outside any model-generated summary");
  } finally {
    globalThis.fetch = originalFetch;
    moduleLoader._load = originalLoad;
    rmSync(globalStorage, { recursive: true, force: true });
  }
});
