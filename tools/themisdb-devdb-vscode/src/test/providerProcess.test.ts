import assert from "node:assert/strict";
import { spawn, type ChildProcessWithoutNullStreams } from "node:child_process";
import { once } from "node:events";
import { createServer } from "node:http";
import { mkdtempSync, rmSync } from "node:fs";
import Module from "node:module";
import type { AddressInfo } from "node:net";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { createInterface } from "node:readline";
import { test } from "node:test";
import {
  beginSetupReview, evidenceFromCompatibility, notInstalledState,
  SETUP_STATE_KEY, transitionSetupState
} from "../setupState";
import { RepositoryRegistry, repositoryIdForPath } from "../repositoryRegistry";

type Definition = { command: string; args: string[]; env: Record<string, string> };
type Provider = { provideMcpServerDefinitions(): Definition[] };

async function bounded<T>(promise: Promise<T>, description: string): Promise<T> {
  let timer: NodeJS.Timeout | undefined;
  try {
    return await Promise.race([
      promise,
      new Promise<never>((_, reject) => {
        timer = setTimeout(() => reject(new Error(`${description} timed out`)), 5000);
      })
    ]);
  } finally {
    if (timer) clearTimeout(timer);
  }
}

test("provider definition launches read-only MCP process and withdrawal does not terminate it", { timeout: 30000 }, async () => {
  const requests: Array<{ method: string | undefined; url: string | undefined; auth: string | undefined }> = [];
  const server = createServer((request, response) => {
    requests.push({ method: request.method, url: request.url, auth: request.headers.authorization });
    response.setHeader("content-type", "application/json");
    if (request.method === "GET" && request.url === "/entities/prs:42") {
      response.end(JSON.stringify({ blob: JSON.stringify({ id: "pr:42", number: 42, title: "Synthetic" }) }));
    } else if (request.method === "GET" && request.url === "/entities/prs:43") {
      response.writeHead(404).end("{}");
    } else if (request.method === "GET" && (request.url === "/health" || request.url === "/version")) {
      response.end('{"marker":"synthetic"}');
    } else if (request.method === "GET" && request.url === "/api/capabilities") {
      response.end(JSON.stringify({
        devdb_mcp: {
          contract_version: 1, read_tools_version: 1,
          provider_name: "ThemisDB DevDB", database_schema_version: 1,
          embedding_generation: "not-used-for-read-only-snapshot-tools"
        }
      }));
    } else if (request.method === "GET" && request.url === "/entities/devdb_bootstrap:v1") {
      response.end(JSON.stringify({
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
      }));
    } else if (request.method === "POST" && request.url === "/query/aql") {
      let body = "";
      request.on("data", chunk => { body += chunk; });
      request.on("end", () => {
        response.end(JSON.stringify({
          result: Array(JSON.parse(body).query.includes("IN issues") ? 8000 : 8200).fill(1),
          count: JSON.parse(body).query.includes("IN issues") ? 8000 : 8200
        }));
      });
      return;
    } else if (request.method === "GET" && request.url?.startsWith("/index/stats?table=")) {
      const table = new URL(request.url, "http://127.0.0.1").searchParams.get("table");
      response.end(JSON.stringify(table === "issues" ? [
        { table, column: "number", type: "regular" },
        { table, column: "state", type: "regular" },
        { table, column: "title", type: "fulltext" }
      ] : [
        { table, column: "number", type: "regular" },
        { table, column: "state", type: "regular" },
        { table, column: "merged", type: "regular" },
        { table, column: "base", type: "regular" },
        { table, column: "title", type: "fulltext" }
      ]));
    } else {
      response.writeHead(405).end("{}");
    }
  });
  server.listen(0, "127.0.0.1");
  await once(server, "listening");
  const origin = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;
  const globalStorage = mkdtempSync(join(tmpdir(), "themis-provider-registry-"));
  const workspaceRoot = join(globalStorage, "workspace");
  const workspace = repositoryIdForPath(workspaceRoot);
  const commands = new Map<string, () => Promise<void>>();
  let provider: Provider | undefined;
  let approve = false;
  let secretReads = 0;
  const vscode = {
    EventEmitter: class { event() {} fire() {} dispose() {} },
    McpStdioServerDefinition: class {
      constructor(public label: string, public command: string, public args: string[], public env: Record<string, string>) {}
    },
    lm: {
      registerMcpServerDefinitionProvider(id: string, value: Provider) {
        if (id === "themisdbDevdbReadOnly") provider = value;
        return { dispose() {} };
      }
    },
    commands: {
      registerCommand(name: string, handler: () => Promise<void>) {
        commands.set(name, handler);
        return { dispose() {} };
      },
      async executeCommand() {}
    },
    workspace: {
      workspaceFolders: [{ uri: { scheme: "file", fsPath: workspaceRoot } }],
      onDidChangeConfiguration() { return { dispose() {} }; },
      getConfiguration() {
        return { inspect(key: string) { return { globalValue: key === "baseUrl" ? origin : 2000 }; } };
      }
    },
    window: {
      createOutputChannel() { return { dispose() {} }; },
      async showWarningMessage() { return approve ? "Enable MCP" : undefined; },
      showInformationMessage() {},
      showErrorMessage(message: string) { throw new Error(message); }
    }
  };
  const loader = Module as unknown as { _load: (request: string, parent: unknown, isMain: boolean) => unknown };
  const previous = loader._load;
  let child: ChildProcessWithoutNullStreams | undefined;
  let exit: Promise<unknown[]> | undefined;
  try {
    loader._load = function (request, parent, isMain) {
      return request === "vscode" ? vscode : previous.call(this, request, parent, isMain);
    };
    const extension = require("../extension") as typeof import("../extension");
    const reviewed = beginSetupReview(
      notInstalledState(),
      { origin, installation: null }
    );
    const healthy = transitionSetupState(
      transitionSetupState(reviewed, "INSTALLED"),
      "HEALTHY",
      {
        ...reviewed.evidence,
        compatibility: evidenceFromCompatibility({
          status: "compatible",
          contract_version: 1,
          read_tools_version: 1,
          provider_name: "ThemisDB DevDB",
          database_schema_version: 1,
          embedding_generation: "not-used-for-read-only-snapshot-tools",
          server_version: { marker: "synthetic" },
          capabilities: {}
        })
      }
    );
    const state = transitionSetupState(healthy, "READY", {
      ...healthy.evidence,
      bootstrap: {
        repository: "makr-code/themisdb",
        database_schema_version: 1,
        issue_count: 8000,
        pr_count: 8200,
        completed_at: "2026-12-16T07:00:00.000Z"
      }
    });
    const registry = new RepositoryRegistry(globalStorage);
    await registry.initialize();
    await registry.create({
      workspace, originUrl: null, githubRepository: "makr-code/themisdb",
      port: (server.address() as AddressInfo).port,
      globalBackendsPath: join(globalStorage, "backends")
    });
    await registry.setupStorage(workspace.id).update(SETUP_STATE_KEY, state);
    extension.activate({
      subscriptions: [], extensionPath: resolve(__dirname, "../.."),
      globalStorageUri: { scheme: "file", fsPath: globalStorage },
      secrets: { async get() { secretReads++; return "synthetic-secret"; } },
      globalState: {
        get<T>(key: string) {
          return key === SETUP_STATE_KEY ? state as T : undefined;
        },
        async update() {}
      }
    } as unknown as import("vscode").ExtensionContext);
    loader._load = previous;
    assert.ok(provider);
    const enable = commands.get("themisdbDevdb.enableMcp");
    const disable = commands.get("themisdbDevdb.disableMcp");
    assert.ok(enable && disable);
    assert.deepEqual(provider.provideMcpServerDefinitions(), []);
    await enable();
    assert.deepEqual(provider.provideMcpServerDefinitions(), []);
    assert.equal(requests.length, 0);
    approve = true;
    await enable();
    const definitions = provider.provideMcpServerDefinitions();
    assert.equal(definitions.length, 1);
    const definition = definitions[0];
    assert.equal(definition.args[1], origin);
    assert.equal(secretReads, 0);

    child = spawn(definition.command, definition.args, {
      env: {
        ...(process.platform === "win32" ? { SystemRoot: process.env.SystemRoot } : {}),
        THEMIS_DEVDB_BEARER_TOKEN: "synthetic-inherited-token",
        NODE_OPTIONS: "--require synthetic-nonexistent-module",
        ...definition.env
      },
      stdio: ["pipe", "pipe", "pipe"]
    });
    exit = once(child, "exit");
    child.stderr.resume();
    const lines = createInterface({ input: child.stdout })[Symbol.asyncIterator]();
    const request = async (id: number, method: string, params: object = {}) => {
      child!.stdin.write(JSON.stringify({ jsonrpc: "2.0", id, method, params }) + "\n");
      const line = await bounded(lines.next(), method);
      assert.equal(line.done, false);
      const reply = JSON.parse(line.value as string);
      assert.equal(reply.id, id);
      assert.equal(reply.error, undefined);
      return reply.result;
    };
    const call = (id: number, name: string, args: object) =>
      request(id, "tools/call", { name, arguments: args });
    assert.equal((await request(1, "initialize", { protocolVersion: "2025-03-26" })).protocolVersion, "2025-03-26");
    child.stdin.write('{"jsonrpc":"2.0","method":"notifications/initialized"}\n');
    const list = await request(2, "tools/list");
    assert.deepEqual(list.tools.map((tool: { name: string }) => tool.name), [
      "themis_health", "themis_get_entity", "themis_trace_pr", "themis_analyze_pr_path_scope",
      "themis_trace_issue", "themis_scan_issue_prs", "themis_suggest_issue_prs", "themis_get_entities",
      "themis_get_repo_file", "themis_read_query", "themis_hybrid_readiness"
    ]);
    assert.equal((await call(3, "themis_put_entity", { table: "prs", number: 42 })).isError, true);
    assert.deepEqual(
      requests.map((request) => request.url).sort(),
      [
        "/api/capabilities", "/api/capabilities",
        "/entities/devdb_bootstrap:v1",
        "/health", "/health",
        "/index/stats?table=issues", "/index/stats?table=prs",
        "/query/aql", "/query/aql",
        "/version", "/version"
      ]
    );
    const found = await call(4, "themis_get_entity", { table: "prs", number: 42 });
    assert.equal(found.isError, false);
    assert.equal(JSON.parse(found.content[0].text).id, "pr:42");
    const failed = await call(5, "themis_get_entities", { table: "prs", numbers: [42, 43] });
    assert.equal(failed.isError, true);
    assert.equal(failed.content[0].text, "HTTP 404 GET /entities/prs:43.");
    await disable();
    assert.deepEqual(provider.provideMcpServerDefinitions(), []);
    assert.equal((await call(6, "themis_health", {})).isError, false);
    assert.deepEqual(requests.filter((request) =>
      request.url !== "/api/capabilities" &&
      request.url !== "/entities/devdb_bootstrap:v1" &&
      request.url !== "/health" &&
      !request.url?.startsWith("/index/stats?table=") &&
      request.url !== "/query/aql" &&
      request.url !== "/version"), [
      { method: "GET", url: "/entities/prs:42", auth: undefined },
      { method: "GET", url: "/entities/prs:42", auth: undefined },
      { method: "GET", url: "/entities/prs:43", auth: undefined }
    ]);
    assert.equal(requests.filter((request) => request.url === "/health").length, 3);
    assert.equal(requests.filter((request) => request.url === "/version").length, 3);
    assert.equal(
      requests.filter((request) => request.url === "/api/capabilities").length,
      2
    );
    assert.equal(secretReads, 0);
    child.stdin.end();
    assert.equal((await bounded(exit, "MCP process exit"))[0], 0);
  } finally {
    loader._load = previous;
    if (child && child.exitCode === null && child.signalCode === null) {
      child.kill();
      if (exit) await bounded(exit, "MCP process cleanup");
    }
    await new Promise<void>((done, fail) => server.close((error) => error ? fail(error) : done()));
    rmSync(globalStorage, { recursive: true, force: true });
  }
});
