import assert from "node:assert/strict";
import { createServer } from "node:http";
import type { AddressInfo } from "node:net";
import Module from "node:module";
import { resolve } from "node:path";
import * as vscode from "vscode";

type Loader = (request: string, parent: { filename?: string } | undefined, isMain: boolean) => unknown;

export async function run(): Promise<void> {
  const requests: string[] = [];
  const postBodies: unknown[] = [];
  const searchBodies: unknown[] = [];
  const server = createServer((request, response) => {
    requests.push(`${request.method} ${request.url}`);
    assert.equal(request.headers.authorization, undefined);
    response.setHeader("content-type", "application/json");
    if (request.method === "POST" && request.url === "/query/aql") {
      let body = "";
      request.setEncoding("utf8").on("data", (chunk: string) => { body += chunk; });
      request.on("end", () => {
        postBodies.push(JSON.parse(body));
        response.end(JSON.stringify({ table: "prs", count: 1, result: [{ number: 42, fixes: ["issue:7"] }] }));
      });
    } else if (request.method === "POST" && request.url === "/search/fulltext") {
      let body = "";
      request.setEncoding("utf8").on("data", (chunk: string) => { body += chunk; });
      request.on("end", () => {
        const search = JSON.parse(body);
        searchBodies.push(search);
        response.end(JSON.stringify({
          table: "prs", column: "title", query: "Host test", count: 1,
          results: [{ pk: "42", score: 1.25 }]
        }));
      });
    } else if (request.url === "/entities/prs:44") {
      response.statusCode = 404;
      response.end("{}");
    } else if (request.url === "/entities/issues:7" || request.url === "/entities/prs:42" ||
               request.url === "/entities/prs:43") {
      const issue = request.url === "/entities/issues:7";
      const number = issue ? 7 : request.url === "/entities/prs:43" ? 43 : 42;
      response.end(JSON.stringify({ blob: JSON.stringify({
        id: `${issue ? "issue" : "pr"}:${number}`, number, title: "Host test", state: "open",
        url: `https://github.com/makr-code/ThemisDB/${issue ? "issues" : "pull"}/${number}`,
        ...(issue ? {} : { fixes: ["issue:7"] })
      }) }));
    } else if (request.url === "/entities/pr_file_sets:42") {
      const sha = "a".repeat(40);
      const files = [
        { path: "src/host.cpp", status: "modified" },
        { path: "tests/host.cpp", status: "added" },
        { path: "docs/host.md", status: "modified" }
      ];
      response.end(JSON.stringify({ blob: JSON.stringify({
        id: "pr_file_set:42", number: 42, repository: "makr-code/ThemisDB", pr: "pr:42",
        head_sha: sha, base_sha: sha, files_complete: true, file_count: files.length,
        changed_path_count: files.length, files
      }) }));
    } else if (request.url === "/api/capabilities") {
      response.end(JSON.stringify({
        devdb_mcp: {
          contract_version: 1, read_tools_version: 1,
          provider_name: "ThemisDB DevDB", database_schema_version: 1,
          embedding_generation: "not-used-for-read-only-snapshot-tools"
        }
      }));
    } else {
      response.end('{"marker":"host-test"}');
    }
  });
  await new Promise<void>((resolve, reject) => {
    server.once("error", reject);
    server.listen(0, "127.0.0.1", resolve);
  });
  const origin = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;
  const loader = Module as unknown as { _load: Loader };
  const originalLoad = loader._load;
  let provider: vscode.McpServerDefinitionProvider<vscode.McpStdioServerDefinition> | undefined;
  let approvalShown = false;
  const window = Object.create(vscode.window) as typeof vscode.window;
  Object.defineProperty(window, "showWarningMessage", {
    value: async (message: string) => {
      assert.match(message, /Enable unauthenticated read-only MCP/);
      assert.ok(message.includes(origin));
      approvalShown = true;
      return "Enable MCP";
    }
  });
  Object.defineProperty(window, "showQuickPick", {
    value: async (choices: Array<{ action?: string }>) =>
      choices.find((choice) => choice.action === "connect")
  });
  Object.defineProperty(window, "showInputBox", {
    value: async () => origin
  });
  Object.defineProperty(window, "showInformationMessage", {
    value: async (message: string) => {
      if (message.startsWith("Check ")) return "Check backend";
      if (message.startsWith(`${origin}:`)) return "Use this backend";
      return undefined;
    }
  });
  const lm = Object.create(vscode.lm) as typeof vscode.lm;
  Object.defineProperty(lm, "registerMcpServerDefinitionProvider", {
    value: (id: string, actual: vscode.McpServerDefinitionProvider<vscode.McpStdioServerDefinition>) => {
      if (id === "themisdbDevdbReadOnly") provider = actual;
      else assert.equal(id, "themisdbDevdbCodeql");
      return vscode.lm.registerMcpServerDefinitionProvider(id, actual);
    }
  });
  const wrapped = { ...vscode, window, lm } as typeof vscode;
  const cancellation = new vscode.CancellationTokenSource();
  const extensionDist = resolve(__dirname, "..").toLowerCase();
  loader._load = function (request, parent, isMain) {
    const parentPath = parent?.filename?.toLowerCase();
    return request === "vscode" && parentPath !== undefined &&
      parentPath.startsWith(`${extensionDist}\\`)
      ? wrapped : originalLoad.call(this, request, parent, isMain);
  };
  try {
    await vscode.workspace.getConfiguration("themisdbDevdb").update(
      "baseUrl", origin, vscode.ConfigurationTarget.Global
    );
    const extension = vscode.extensions.getExtension("makr-code.themisdb-devdb-vscode-preview");
    assert.ok(extension, "development extension was not found");
    await extension.activate();
    assert.ok(provider, "real VS Code MCP provider registration was not called");
    const initial = await provider.provideMcpServerDefinitions(cancellation.token);
    assert.deepEqual(initial, []);
    assert.ok((await vscode.commands.getCommands(true)).includes("themisdbDevdb.enableMcp"));
    await vscode.commands.executeCommand("themisdbDevdb.setup");
    await vscode.commands.executeCommand("themisdbDevdb.enableMcp");
    assert.equal(approvalShown, true);
    const definitions = await provider.provideMcpServerDefinitions(cancellation.token);
    assert.equal(definitions?.length, 1);
    assert.equal(definitions[0].args[1], origin);
    assert.equal(definitions[0].env.THEMIS_DEVDB_BEARER_TOKEN, "");
    console.log("HOST PASS: real provider registration, inactive default, opt-in and definition; confirmation simulated");

    await new Promise((resolve) => setTimeout(resolve, 1500));
    const deadline = Date.now() + 15000;
    let tool = vscode.lm.tools.find((item) => item.name.includes("themis_health"));
    while (!tool && Date.now() < deadline) {
      await new Promise((resolve) => setTimeout(resolve, 250));
      tool = vscode.lm.tools.find((item) => item.name.includes("themis_health"));
    }
    if (!tool) {
      throw new Error("HOST BLOCKED: MCP tool not exposed by VS Code client within 15 seconds");
    }
    console.log(`HOST PASS: VS Code MCP client discovered ${tool.name}`);
    const invoked = await Promise.race([
      vscode.lm.invokeTool(tool.name, { input: {}, toolInvocationToken: undefined }).then((result) => ({ result })),
      new Promise<undefined>((resolve) => setTimeout(() => resolve(undefined), 10000))
    ]);
    if (!invoked) {
      throw new Error("HOST BLOCKED: VS Code MCP tool invocation did not complete within 10 seconds");
    }
    assert.deepEqual(
      requests.filter((item) =>
        item === "GET /health" ||
        item === "GET /version" ||
        item === "GET /api/capabilities").sort(),
      [
        "GET /api/capabilities",
        "GET /api/capabilities",
        "GET /api/capabilities",
        "GET /health",
        "GET /health",
        "GET /health",
        "GET /health",
        "GET /health",
        "GET /version",
        "GET /version",
        "GET /version",
        "GET /version",
        "GET /version"
      ]
    );
    assert.match(JSON.stringify(invoked.result), /host-test/);
    console.log("HOST PASS: VS Code MCP client invoked health against isolated fake service");
    const issueTool = vscode.lm.tools.find((item) => item.name.includes("themis_trace_issue"));
    assert.ok(issueTool, "VS Code MCP client did not discover issue tracing");
    const issueResult = await Promise.race([
      vscode.lm.invokeTool(issueTool.name, {
        input: { number: 7, pr_numbers: [42] }, toolInvocationToken: undefined
      }).then((result) => ({ result })),
      new Promise<undefined>((resolve) => setTimeout(() => resolve(undefined), 10000))
    ]);
    assert.ok(issueResult, "issue trace invocation timed out");
    const text = issueResult.result.content.find((part) => part instanceof vscode.LanguageModelTextPart);
    assert.ok(text instanceof vscode.LanguageModelTextPart);
    const issueTrace = JSON.parse(text.value);
    assert.equal(issueTrace.coverage, "caller_selected_only");
    assert.equal(issueTrace.candidates[0].status, "matched");
    assert.deepEqual(requests.slice(-2), ["GET /entities/issues:7", "GET /entities/prs:42"]);
    console.log("HOST PASS: VS Code MCP client invoked selected issue trace against isolated fake service");
    const pathScopeTool = vscode.lm.tools.find((item) => item.name.includes("themis_analyze_pr_path_scope"));
    assert.ok(pathScopeTool, "VS Code MCP client did not discover PR path scope analysis");
    const pathScopeResult = await Promise.race([
      vscode.lm.invokeTool(pathScopeTool.name, {
        input: { number: 42 }, toolInvocationToken: undefined
      }).then((result) => ({ result })),
      new Promise<undefined>((resolve) => setTimeout(() => resolve(undefined), 10000))
    ]);
    assert.ok(pathScopeResult, "PR path scope analysis timed out");
    const pathScopeText = pathScopeResult.result.content.find((part) => part instanceof vscode.LanguageModelTextPart);
    assert.ok(pathScopeText instanceof vscode.LanguageModelTextPart);
    const pathScope = JSON.parse(pathScopeText.value);
    assert.equal(pathScope.status, "observed");
    assert.deepEqual(pathScope.path_counts, { src_paths: 1, tests_paths: 1, docs_markdown_paths: 1 });
    assert.equal(requests.at(-1), "GET /entities/pr_file_sets:42");
    console.log("HOST PASS: VS Code MCP client invoked bounded PR path scope analysis");
    const scanTool = vscode.lm.tools.find((item) => item.name.includes("themis_scan_issue_prs"));
    assert.ok(scanTool, "VS Code MCP client did not discover issue scan");
    const scanResult = await Promise.race([
      vscode.lm.invokeTool(scanTool.name, {
        input: { number: 7, offset: 2, limit: 1 }, toolInvocationToken: undefined
      }).then((result) => ({ result })),
      new Promise<undefined>((resolve) => setTimeout(() => resolve(undefined), 10000))
    ]);
    assert.ok(scanResult, "issue scan invocation timed out");
    const scanText = scanResult.result.content.find((part) => part instanceof vscode.LanguageModelTextPart);
    assert.ok(scanText instanceof vscode.LanguageModelTextPart);
    const scan = JSON.parse(scanText.value);
    assert.equal(scan.status, "partial");
    assert.equal(scan.candidates[0].status, "matched");
    assert.deepEqual(postBodies, [{
      query: "FOR p IN prs LIMIT 2, 1 RETURN {number:p.number,fixes:p.fixes}", allow_full_scan: true
    }]);
    assert.equal(requests.at(-1), "POST /query/aql");
    console.log("HOST PASS: VS Code MCP client invoked fixed read-only issue scan");
    const candidateTool = vscode.lm.tools.find((item) => item.name.includes("themis_suggest_issue_prs"));
    assert.ok(candidateTool, "VS Code MCP client did not discover issue candidate search");
    const candidateResult = await Promise.race([
      vscode.lm.invokeTool(candidateTool.name, {
        input: { number: 7, limit: 5 }, toolInvocationToken: undefined
      }).then((result) => ({ result })),
      new Promise<undefined>((resolve) => setTimeout(() => resolve(undefined), 10000))
    ]);
    assert.ok(candidateResult, "issue candidate search invocation timed out");
    const candidateText = candidateResult.result.content.find((part) => part instanceof vscode.LanguageModelTextPart);
    assert.ok(candidateText instanceof vscode.LanguageModelTextPart);
    const suggestions = JSON.parse(candidateText.value);
    assert.equal(suggestions.status, "partial");
    assert.equal(suggestions.selected_scan_complete, true);
    assert.equal(suggestions.global_completeness, "not_established");
    assert.equal(suggestions.candidates.length, 1);
    assert.equal(suggestions.candidates[0].number, 42);
    assert.equal(suggestions.candidates[0].status, "matched");
    assert.equal(suggestions.candidates[0].title_score, 1.25);
    assert.deepEqual(searchBodies, [{
      table: "prs", column: "title", query: "Host test", limit: 5
    }]);
    assert.deepEqual(requests.slice(-4), [
      "GET /entities/issues:7",
      "POST /search/fulltext",
      "GET /entities/issues:7",
      "GET /entities/prs:42"
    ]);
    console.log("HOST PASS: VS Code MCP client invoked BM25 issue candidate search and verified exact stored fixes reference");
    const batchTool = vscode.lm.tools.find((item) => item.name.includes("themis_get_entities"));
    assert.ok(batchTool, "VS Code MCP client did not discover selected entity batch reads");
    const invokeBatch = async (numbers: number[]) => {
      const result = await Promise.race([
        vscode.lm.invokeTool(batchTool.name, {
          input: { table: "prs", numbers }, toolInvocationToken: undefined
        }),
        new Promise<never>((_, reject) => setTimeout(() => reject(new Error("batch read timed out")), 10000))
      ]);
      const text = result.content.find((part) => part instanceof vscode.LanguageModelTextPart);
      assert.ok(text instanceof vscode.LanguageModelTextPart);
      return text.value;
    };
    const batch = JSON.parse(await invokeBatch([43, 42])) as Array<{ number: number }>;
    assert.deepEqual(batch.map((item) => item.number), [43, 42]);
    assert.deepEqual(requests.slice(-2), ["GET /entities/prs:43", "GET /entities/prs:42"]);
    assert.match(await invokeBatch([42, 44]), /HTTP 404 GET \/entities\/prs:44/);
    assert.deepEqual(requests.slice(-2), ["GET /entities/prs:42", "GET /entities/prs:44"]);
    console.log("HOST PASS: VS Code MCP client invoked ordered selected batch and rejected partial failure");
  } finally {
    loader._load = originalLoad;
    cancellation.dispose();
    if ((await vscode.commands.getCommands(true)).includes("themisdbDevdb.disableMcp")) {
      await vscode.commands.executeCommand("themisdbDevdb.disableMcp");
    }
    await new Promise<void>((resolve, reject) => server.close((error) => error ? reject(error) : resolve()));
  }
}
