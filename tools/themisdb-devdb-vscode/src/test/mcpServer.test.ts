import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { createHash } from "node:crypto";
import { createServer } from "node:http";
import type { AddressInfo } from "node:net";
import { resolve } from "node:path";
import { createInterface } from "node:readline";
import { once } from "node:events";
import { test } from "node:test";
import { mcpOrigin } from "../mcpSecurity";
import {
  DEVDB_MCP_ADAPTER_VERSION,
  DEVDB_MCP_CONTRACT_VERSION
} from "../mcpCompatibility";

test("MCP rejects hostnames and non-loopback origins", () => {
  assert.throws(() => mcpOrigin("http://localhost:28091"), /numeric loopback/);
  assert.throws(() => mcpOrigin("http://example.test"), /loopback/);
  assert.equal(mcpOrigin("http://127.0.0.1:28091"), "http://127.0.0.1:28091");
  assert.equal(mcpOrigin("http://[::1]:28091"), "http://[::1]:28091");
});

test("live pilot MCP traces stored issue and PR snapshots", {
  skip: process.env.THEMIS_DEVDB_LIVE_PILOT !== "1",
  timeout: 60_000
}, async () => {
  const child = spawn(process.execPath, [
    resolve(__dirname, "../mcpServer.js"),
    process.env.THEMIS_DEVDB_LIVE_URL ?? "http://127.0.0.1:28091", "15000",
    String(DEVDB_MCP_CONTRACT_VERSION), DEVDB_MCP_ADAPTER_VERSION
  ], {
    env: {
      ...process.env, THEMIS_DEVDB_BEARER_TOKEN: "", NODE_OPTIONS: "", NODE_PATH: "",
      NODE_USE_ENV_PROXY: "", HTTP_PROXY: "", HTTPS_PROXY: "", http_proxy: "",
      https_proxy: "", ALL_PROXY: "", all_proxy: ""
    },
    stdio: ["pipe", "pipe", "pipe"]
  });
  const exited = once(child, "exit");
  const lines = createInterface({ input: child.stdout })[Symbol.asyncIterator]();
  const request = async (id: number, method: string, params: object = {}) => {
    child.stdin.write(JSON.stringify({ jsonrpc: "2.0", id, method, params }) + "\n");
    const line = await lines.next();
    assert.equal(line.done, false, "MCP server exited before replying");
    const response = JSON.parse(line.value as string);
    assert.equal(response.id, id);
    assert.equal(response.error, undefined);
    return response.result;
  };
  const call = async (id: number, name: string, args: object) => {
    const response = await request(id, "tools/call", { name, arguments: args });
    assert.equal(response.isError, false, `${name}: ${response.content?.[0]?.text}`);
    return JSON.parse(response.content[0].text);
  };
  try {
    const init = await request(1, "initialize", { protocolVersion: "2025-03-26" });
    assert.equal(init.protocolVersion, "2025-03-26");
    child.stdin.write('{"jsonrpc":"2.0","method":"notifications/initialized"}\n');
    const list = await request(2, "tools/list");
    assert.deepEqual(list.tools.map((tool: { name: string }) => tool.name), [
      "themis_health", "themis_get_entity", "themis_trace_pr", "themis_analyze_pr_path_scope",
      "themis_trace_issue", "themis_scan_issue_prs", "themis_suggest_issue_prs", "themis_get_entities",
      "themis_graph_traverse", "themis_get_repo_file", "themis_read_query",
      "themis_hybrid_readiness"
    ]);
    assert.match(list.tools[5].description, /explicitly repeat the result's user_notice/);
    assert.equal((await call(3, "themis_health", {})).status, "reachable");
    const entity = await call(4, "themis_get_entity", { table: "issues", number: 66 });
    assert.equal(entity.id, "issue:66");
    assert.equal(entity.number, 66);
    const entities = await call(5, "themis_get_entities", { table: "issues", numbers: [66] });
    assert.deepEqual(entities.map((item: { number: number }) => item.number), [66]);
    const trace = await call(5, "themis_trace_pr", { number: 67, limit: 3 });
    assert.equal(trace.status, "available");
    assert.equal(trace.files.status, "stored_snapshot");
    assert.equal(trace.commits.status, "stored_snapshot");
    assert.equal(trace.files.total, 17);
    assert.equal(trace.commits.total, 6);
    assert.equal(trace.snapshots_match, true);
    const issue = await call(6, "themis_trace_issue", { number: 66, pr_numbers: [67] });
    assert.equal(issue.candidates[0].status, "matched");
    const blocked = await request(7, "tools/call", { name: "themis_vector_insert", arguments: {} });
    assert.equal(blocked.isError, true);
  } finally {
    child.stdin.end();
    const [code] = await exited;
    assert.equal(code, 0, "MCP server did not exit cleanly");
  }
});

test("stdio MCP exposes only bounded read tools and never sends inherited bearer tokens", async () => {
  const requests: Array<{ path: string | undefined; method: string | undefined; auth: string | undefined }> = [];
  const postBodies: unknown[] = [];
  const searchBodies: unknown[] = [];
  let scanRows: unknown[] = [{ number: 42, fixes: ["issue:7"] }];
  const http = createServer((request, response) => {
    requests.push({ path: request.url, method: request.method, auth: request.headers.authorization });
    response.setHeader("content-type", "application/json");
    if (request.method === "POST" && request.url === "/query/aql") {
      let body = "";
      request.setEncoding("utf8").on("data", (chunk: string) => { body += chunk; });
      request.on("end", () => {
        const parsed = JSON.parse(body);
        postBodies.push(parsed);
        if (parsed.query.includes("COLLECT AGGREGATE") &&
            parsed.query.includes("pr_commit_sets")) {
          response.end(JSON.stringify({
            table: "pr_commit_sets", count: 0, result: [], groups: []
          }));
        } else if (parsed.query.includes("COLLECT AGGREGATE")) {
          response.end(JSON.stringify({
            table: "prs", count: 1, result: [], groups: [{ n: 1 }]
          }));
        } else if (parsed.query.includes("RETURN d.number")) {
          response.end(JSON.stringify({ table: "prs", count: 1, result: [42] }));
        } else {
          response.end(JSON.stringify({ table: "prs", count: scanRows.length, result: scanRows }));
        }
      });
    } else if (request.method === "POST" && request.url === "/graph/traverse") {
      response.end(JSON.stringify({
        start_vertex: "pr:1000", max_depth: 1,
        visited: ["pr:1000", "issue:880"], visited_count: 2
      }));
    } else if (request.method === "POST" && request.url === "/search/fulltext") {
      let body = "";
      request.setEncoding("utf8").on("data", (chunk: string) => { body += chunk; });
      request.on("end", () => {
        const search = JSON.parse(body);
        searchBodies.push(search);
        response.end(JSON.stringify({
          table: "prs", column: "title", query: search.query, count: 1,
          results: [{ pk: "42", score: 1.25 }]
        }));
      });
    } else if (request.url === "/api/capabilities") {
      response.end(JSON.stringify({
        devdb_mcp: {
          contract_version: 1, read_tools_version: 1,
          provider_name: "ThemisDB DevDB", database_schema_version: 1,
          embedding_generation: "not-used-for-read-only-snapshot-tools",
          graph_traversal_contract_version: 1
        }
      }));
    } else if (request.url === "/vector/index/config") {
      response.end(JSON.stringify({
        configured: false,
        backend: "brute-force",
        model_id: null,
        dimensions: null
      }));
    } else if (request.url ===
        `/entities/repo_files:${createHash("sha256")
          .update("src/index/graph_index.cpp").digest("hex")}`) {
      const path = "src/index/graph_index.cpp";
      const content = "int graph_index_probe = 1;\n";
      response.end(JSON.stringify({
        blob: JSON.stringify({
          id: `file:${createHash("sha256").update(path).digest("hex")}`,
          root_id: "a".repeat(64),
          path_hash: createHash("sha256").update(path).digest("hex"),
          path,
          content_hash: createHash("sha256").update(content).digest("hex"),
          content,
          bytes: Buffer.byteLength(content),
          deleted: false
        })
      }));
    } else if (request.url ===
        `/entities/repo_files:${createHash("sha256")
          .update("src/index/large_snapshot.cpp").digest("hex")}`) {
      const path = "src/index/large_snapshot.cpp";
      const content = "x".repeat(61_000);
      response.end(JSON.stringify({
        blob: JSON.stringify({
          id: `file:${createHash("sha256").update(path).digest("hex")}`,
          root_id: "a".repeat(64),
          path_hash: createHash("sha256").update(path).digest("hex"),
          path,
          content_hash: createHash("sha256").update(content).digest("hex"),
          content,
          bytes: Buffer.byteLength(content),
          deleted: false
        })
      }));
    } else if (request.url ===
        `/entities/repo_files:${createHash("sha256")
          .update("src/index/bom_snapshot.cpp").digest("hex")}`) {
      const path = "src/index/bom_snapshot.cpp";
      const decodedContent = "int bom_probe = 1;\n";
      const rawContent = Buffer.concat([
        Buffer.from([0xef, 0xbb, 0xbf]),
        Buffer.from(decodedContent)
      ]);
      response.end(JSON.stringify({
        blob: JSON.stringify({
          id: `file:${createHash("sha256").update(path).digest("hex")}`,
          root_id: "a".repeat(64),
          path_hash: createHash("sha256").update(path).digest("hex"),
          path,
          content_hash: createHash("sha256").update(rawContent).digest("hex"),
          content: decodedContent,
          bytes: rawContent.length,
          deleted: false
        })
      }));
    } else if (request.url === "/entities/prs:42") {
      response.end(JSON.stringify({ blob: JSON.stringify({
        id: "pr:42", number: 42, title: "PR", url: "https://github.com/makr-code/ThemisDB/pull/42",
        fixes: ["issue:7"], state: "open"
      }) }));
    } else if (request.url === "/entities/prs:43") {
      response.end(JSON.stringify({ blob: JSON.stringify({
        id: "pr:43", number: 43, title: "Another PR", state: "open"
      }) }));
    } else if (request.url === "/entities/issues:7") {
      response.end(JSON.stringify({ blob: JSON.stringify({
        id: "issue:7", number: 7, title: "Issue", state: "open",
        url: "https://github.com/makr-code/ThemisDB/issues/7"
      }) }));
    } else if (request.url === "/entities/issues:8" || request.url === "/entities/issues:11") {
      const number = Number(request.url.split(":").pop());
      response.end(JSON.stringify({ blob: JSON.stringify({
        id: `issue:${number}`, number, title: "x".repeat(34_000)
      }) }));
    } else if (request.url === "/entities/issues:10") {
      response.end(JSON.stringify({ blob: JSON.stringify({
        id: "issue:10", number: 10, title: "x".repeat(61_000)
      }) }));
    } else if (request.url === "/entities/issues:8") {
      response.end(JSON.stringify({ blob: JSON.stringify({
        id: "issue:8", number: 8, title: "x".repeat(61_000)
      }) }));
    } else if (request.url === "/entities/pr_file_sets:42") {
      const sha = "a".repeat(40);
      const files = [
        { path: "src/one.cpp", status: "modified" },
        { path: "tests/one.cpp", status: "added" },
        { path: "docs/one.md", status: "modified" }
      ];
      response.end(JSON.stringify({ blob: JSON.stringify({
        id: "pr_file_set:42",
        number: 42,
        repository: "makr-code/ThemisDB",
        pr: "pr:42",
        head_sha: sha,
        base_sha: sha,
        files_complete: true,
        file_count: files.length,
        changed_path_count: files.length,
        files
      }) }));
    } else if (request.url?.startsWith("/entities/")) {
      response.writeHead(404).end("{}");
    } else {
      response.end('{"ok":true}');
    }
  });
  http.listen(0, "127.0.0.1");
  await once(http, "listening");
  const port = (http.address() as AddressInfo).port;
  const child = spawn(process.execPath, [
    resolve(__dirname, "../mcpServer.js"), `http://127.0.0.1:${port}`, "2000",
    String(DEVDB_MCP_CONTRACT_VERSION), DEVDB_MCP_ADAPTER_VERSION
  ], {
    env: { ...process.env, THEMIS_DEVDB_BEARER_TOKEN: "must-not-be-used" },
    stdio: ["pipe", "pipe", "pipe"]
  });
  const lines = createInterface({ input: child.stdout })[Symbol.asyncIterator]();
  let stderr = "";
  child.stderr.setEncoding("utf8").on("data", (chunk: string) => { stderr += chunk; });
  const request = async (id: number, method: string, params: object = {}) => {
    child.stdin.write(JSON.stringify({ jsonrpc: "2.0", id, method, params }) + "\n");
    const line = await lines.next();
    assert.equal(line.done, false);
    return JSON.parse(line.value as string);
  };
  try {
    const init = await request(1, "initialize", { protocolVersion: "2025-03-26" });
    assert.equal(init.result.protocolVersion, "2025-03-26");
    child.stdin.write('{"jsonrpc":"2.0","method":"notifications/initialized"}\n');
    const list = await request(2, "tools/list");
    assert.deepEqual(list.result.tools.map((tool: { name: string }) => tool.name), [
      "themis_health", "themis_get_entity", "themis_trace_pr", "themis_analyze_pr_path_scope",
      "themis_trace_issue", "themis_scan_issue_prs", "themis_suggest_issue_prs", "themis_get_entities",
      "themis_graph_traverse", "themis_get_repo_file", "themis_read_query",
      "themis_hybrid_readiness"
    ]);
    const entityTool = list.result.tools[1];
    assert.equal(entityTool.annotations.readOnlyHint, true);
    assert.equal(entityTool.inputSchema.additionalProperties, false);
    assert.deepEqual(entityTool.inputSchema.properties.table.enum,
      ["issues", "prs", "pr_file_sets", "pr_commit_sets"]);
    assert.match(entityTool.description, /capped at 60,000 bytes/);
    const pathScopeTool = list.result.tools[3];
    assert.equal(pathScopeTool.annotations.readOnlyHint, true);
    assert.equal(pathScopeTool.inputSchema.additionalProperties, false);
    assert.match(pathScopeTool.description, /do not identify missing tests or documentation/);
    const issueTool = list.result.tools[4];
    assert.equal(issueTool.annotations.readOnlyHint, true);
    assert.equal(issueTool.inputSchema.additionalProperties, false);
    const scanTool = list.result.tools[5];
    assert.equal(scanTool.annotations.readOnlyHint, true);
    assert.match(scanTool.description, /may read all PRs/);
    assert.match(scanTool.description, /No stable snapshot/);
    const suggestTool = list.result.tools[6];
    assert.equal(suggestTool.annotations.readOnlyHint, true);
    assert.equal(suggestTool.inputSchema.additionalProperties, false);
    assert.match(suggestTool.description, /not exhaustive/);
    const entityBatchTool = list.result.tools[7];
    assert.equal(entityBatchTool.annotations.readOnlyHint, true);
    assert.equal(entityBatchTool.inputSchema.additionalProperties, false);
    assert.equal(entityBatchTool.inputSchema.properties.numbers.maxItems, 8);
    assert.equal(entityBatchTool.inputSchema.properties.numbers.uniqueItems, true);
    assert.match(entityBatchTool.description, /Any failed read fails the whole call/);
    for (const name of ["themis_aql_query", "themis_put_entity", "themis_create_edge",
      "themis_vector_insert", "themis_vector_search", "themis_api_get"]) {
      assert.equal((await request(3, "tools/call", { name, arguments: { path: "/query/aql" } })).result.isError, true);
    }
    const graphTool = list.result.tools[8];
    assert.equal(graphTool.inputSchema.properties.max_depth.maximum, 4);
    const repoTool = list.result.tools[9];
    assert.equal(repoTool.inputSchema.properties.path.maxLength, 4096);
    const readQueryTool = list.result.tools[10];
    assert.deepEqual(readQueryTool.inputSchema.properties.operation.enum, [
      "count", "page_numbers"
    ]);
    assert.equal(list.result.tools[11].annotations.readOnlyHint, true);
    for (const args of [
      { table: "unknown", number: 42 }, { table: "prs/../../vector", number: 42 },
      { table: "prs", number: 0 }, { table: "prs", number: "42" },
      { table: "prs", number: 42, path: "/vector/search" }, { number: 42 }
    ]) {
      assert.equal((await request(3, "tools/call", {
        name: "themis_get_entity", arguments: args
      })).result.isError, true);
    }
    for (const args of [
      { table: "unknown", numbers: [42] }, { table: "prs", numbers: [] },
      { table: "prs", numbers: [42, 42] }, { table: "prs", numbers: [0] },
      { table: "prs", numbers: [42.5] }, { table: "prs", numbers: Array.from({ length: 9 }, (_, i) => i + 1) },
      { table: "prs", numbers: [42], query: "FOR p IN prs RETURN p" }, { numbers: [42] }
    ]) {
      assert.equal((await request(3, "tools/call", {
        name: "themis_get_entities", arguments: args
      })).result.isError, true);
    }
    assert.equal((await request(4, "tools/call", {
      name: "themis_health", arguments: { path: "/vector/index/load" }
    })).result.isError, true);
    assert.equal((await request(5, "tools/call", {
      name: "themis_trace_pr", arguments: { number: 42, path: "/graph/edge" }
    })).result.isError, true);
    assert.equal((await request(5, "tools/call", {
      name: "themis_trace_pr", arguments: { number: "42/../../vector/index/load" }
    })).result.isError, true);
    assert.equal((await request(5, "tools/call", {
      name: "themis_trace_pr", arguments: { number: 42, limit: 101 }
    })).result.isError, true);
    for (const args of [
      { number: 7, pr_numbers: [42], path: "/query/aql" },
      { number: 7, pr_numbers: [42, 42] }, { number: 7, pr_numbers: [] },
      { number: 7, pr_numbers: ["42/../../vector"] }, { number: 0, pr_numbers: [42] },
      { number: 7 }, { number: 7, pr_numbers: Array.from({ length: 21 }, (_, i) => i + 1) }
    ]) {
      assert.equal((await request(5, "tools/call", { name: "themis_trace_issue", arguments: args })).result.isError, true);
    }
    for (const args of [
      { number: 7, query: "REMOVE p IN prs" }, { number: 7, path: "/query/aql" },
      { number: "7 LIMIT 0 REMOVE", limit: 1 }, { number: 7, offset: "0 RETURN 1" },
      { number: 7, offset: 10001 }, { number: 7, limit: 51 }, { number: 7, limit: null },
      { number: true }, { offset: 0 }, { number: 7, allow_full_scan: false }
    ]) {
      assert.equal((await request(5, "tools/call", { name: "themis_scan_issue_prs", arguments: args })).result.isError, true);
    }
    for (const args of [
      { number: 7, aql: "REMOVE p IN prs" }, { number: 7, limit: 21 },
      { number: "7" }, { number: 7, path: "/entities/prs:42" }
    ]) {
      assert.equal((await request(5, "tools/call", {
        name: "themis_suggest_issue_prs", arguments: args
      })).result.isError, true);
    }
    for (const args of [
      { number: true }, { number: 0 }, { number: "42" },
      { number: 42, path: "/query/aql" }, { number: 42, query: "REMOVE p IN prs" }
    ]) {
      assert.equal((await request(5, "tools/call", {
        name: "themis_analyze_pr_path_scope", arguments: args
      })).result.isError, true);
    }
    assert.deepEqual(
      requests.map((request) => request.path).sort(),
      ["/api/capabilities", "/health", "/version"]
    );
    assert.equal((await request(6, "tools/call", { name: "themis_health", arguments: {} })).result.isError, false);
    const trace = await request(7, "tools/call", { name: "themis_trace_pr", arguments: { number: 42 } });
    assert.equal(trace.result.isError, false);
    assert.deepEqual(JSON.parse(trace.result.content[0].text).issue_links, ["issue:7"]);
    const pathScope = await request(8, "tools/call", {
      name: "themis_analyze_pr_path_scope", arguments: { number: 42 }
    });
    assert.equal(pathScope.result.isError, false);
    const scope = JSON.parse(pathScope.result.content[0].text);
    assert.equal(scope.status, "observed");
    assert.deepEqual(scope.path_counts, { src_paths: 1, tests_paths: 1, docs_markdown_paths: 1 });
    const missingScope = await request(9, "tools/call", {
      name: "themis_analyze_pr_path_scope", arguments: { number: 43 }
    });
    assert.equal(missingScope.result.isError, true);
    assert.equal(JSON.parse(missingScope.result.content[0].text).reason, "snapshot_not_imported");
    assert.equal("path_counts" in JSON.parse(missingScope.result.content[0].text), false);
    const issue = await request(8, "tools/call", {
      name: "themis_trace_issue", arguments: { number: 7, pr_numbers: [42] }
    });
    assert.equal(issue.result.isError, false);
    assert.equal(JSON.parse(issue.result.content[0].text).candidates[0].status, "matched");
    const scan = await request(10, "tools/call", {
      name: "themis_scan_issue_prs", arguments: { number: 7, offset: 2, limit: 1 }
    });
    assert.equal(scan.result.isError, false);
    const scanResult = JSON.parse(scan.result.content[0].text);
    assert.equal(scanResult.candidates[0].status, "matched");
    assert.match(scanResult.user_notice, /partial, single-page scan/);
    assert.equal(scanResult.global_completeness, "not_established");
    assert.equal(scan.result.content[1].type, "text");
    assert.equal(scan.result.content[1].text, `Important limitation: ${scanResult.user_notice}`);
    assert.deepEqual(postBodies[0], {
      query: "FOR p IN prs LIMIT 2, 1 RETURN {number:p.number,fixes:p.fixes}", allow_full_scan: true
    });
    const suggestions = await request(11, "tools/call", {
      name: "themis_suggest_issue_prs", arguments: { number: 7, limit: 5 }
    });
    assert.equal(suggestions.result.isError, false);
    const suggested = JSON.parse(suggestions.result.content[0].text);
    assert.equal(suggested.candidates[0].status, "matched");
    assert.equal(suggested.candidates[0].title_score, 1.25);
    assert.equal(suggested.global_completeness, "not_established");
    assert.deepEqual(searchBodies, [{
      table: "prs", column: "title", query: "Issue", limit: 5
    }]);
    const entity = await request(13, "tools/call", {
      name: "themis_get_entity", arguments: { table: "issues", number: 7 }
    });
    assert.equal(entity.result.isError, false);
    assert.deepEqual(JSON.parse(entity.result.content[0].text), {
      id: "issue:7", number: 7, title: "Issue", state: "open",
      url: "https://github.com/makr-code/ThemisDB/issues/7"
    });
    const entityBatch = await request(16, "tools/call", {
      name: "themis_get_entities", arguments: { table: "prs", numbers: [43, 42] }
    });
    assert.equal(entityBatch.result.isError, false);
    assert.deepEqual(JSON.parse(entityBatch.result.content[0].text).map(
      (item: { number: number }) => item.number
    ), [43, 42]);
    const partialBatch = await request(17, "tools/call", {
      name: "themis_get_entities", arguments: { table: "prs", numbers: [42, 44] }
    });
    assert.equal(partialBatch.result.isError, true);
    assert.equal(partialBatch.result.content[0].text, "HTTP 404 GET /entities/prs:44.");
    const oversizedBatch = await request(18, "tools/call", {
      name: "themis_get_entities", arguments: { table: "issues", numbers: [8, 11] }
    });
    assert.equal(oversizedBatch.result.isError, true);
    assert.equal(oversizedBatch.result.content[0].text,
      "Batch result exceeds MCP output limit; request fewer entities.");
    const oversizedEntity = await request(14, "tools/call", {
      name: "themis_get_entity", arguments: { table: "issues", number: 10 }
    });
    assert.equal(oversizedEntity.result.isError, true);
    assert.match(oversizedEntity.result.content[0].text,
      /DevDB response for GET \/entities\/issues:10 exceeded the preview size limit/);
    const missingEntity = await request(15, "tools/call", {
      name: "themis_get_entity", arguments: { table: "issues", number: 9 }
    });
    assert.equal(missingEntity.result.isError, true);
    assert.equal(missingEntity.result.content[0].text, "HTTP 404 GET /entities/issues:9.");
    const graph = await request(19, "tools/call", {
      name: "themis_graph_traverse",
      arguments: { start_vertex: "pr:1000", max_depth: 1 }
    });
    assert.equal(graph.result.isError, false);
    assert.deepEqual(JSON.parse(graph.result.content[0].text).visited, [
      "pr:1000", "issue:880"
    ]);
    for (const args of [
      { start_vertex: "", max_depth: 1 },
      { start_vertex: "pr:1", max_depth: 5 },
      { start_vertex: "pr:1", path: "/entities/prs:1" }
    ]) {
      assert.equal((await request(20, "tools/call", {
        name: "themis_graph_traverse", arguments: args
      })).result.isError, true);
    }
    const repo = await request(21, "tools/call", {
      name: "themis_get_repo_file", arguments: { path: "src/index/graph_index.cpp" }
    });
    assert.equal(repo.result.isError, false);
    assert.equal(JSON.parse(repo.result.content[0].text).path, "src/index/graph_index.cpp");
    const largeRepo = await request(21, "tools/call", {
      name: "themis_get_repo_file", arguments: { path: "src/index/large_snapshot.cpp" }
    });
    assert.equal(largeRepo.result.isError, false);
    const largeRepoResult = JSON.parse(largeRepo.result.content[0].text);
    assert.equal(largeRepoResult.content, null);
    assert.equal(largeRepoResult.content_omitted, true);
    assert.equal(largeRepoResult.content_bytes, 61_000);
    const bomRepo = await request(21, "tools/call", {
      name: "themis_get_repo_file", arguments: { path: "src/index/bom_snapshot.cpp" }
    });
    assert.equal(bomRepo.result.isError, false);
    assert.equal(JSON.parse(bomRepo.result.content[0].text).content,
      "int bom_probe = 1;\n");
    assert.equal((await request(22, "tools/call", {
      name: "themis_get_repo_file", arguments: { path: "../secret" }
    })).result.isError, true);
    const page = await request(23, "tools/call", {
      name: "themis_read_query",
      arguments: { operation: "page_numbers", collection: "prs", limit: 1 }
    });
    assert.equal(page.result.isError, false);
    assert.deepEqual(JSON.parse(page.result.content[0].text).numbers, [42]);
    assert.deepEqual(postBodies.at(-1), {
      query: "FOR d IN prs LIMIT 0, 1 RETURN d.number",
      allow_full_scan: true
    });
    const emptyCount = await request(23, "tools/call", {
      name: "themis_read_query",
      arguments: { operation: "count", collection: "pr_commit_sets" }
    });
    assert.equal(emptyCount.result.isError, false);
    assert.equal(JSON.parse(emptyCount.result.content[0].text).count, 0);
    for (const args of [
      { operation: "delete", collection: "prs" },
      { operation: "page_numbers", collection: "repo_files", limit: 1 },
      { operation: "count", collection: "prs", query: "REMOVE p IN prs" },
      { operation: "page_numbers", collection: "prs", limit: 101 }
    ]) {
      assert.equal((await request(24, "tools/call", {
        name: "themis_read_query", arguments: args
      })).result.isError, true);
    }
    const hybrid = await request(25, "tools/call", {
      name: "themis_hybrid_readiness", arguments: {}
    });
    assert.equal(hybrid.result.isError, false);
    assert.equal(JSON.parse(hybrid.result.content[0].text).search_enabled, false);
    scanRows = [{ number: 42, fixes: null }];
    const old = await request(11, "tools/call", { name: "themis_scan_issue_prs", arguments: { number: 7 } });
    assert.equal(old.result.isError, true);
    assert.equal(JSON.parse(old.result.content[0].text).diagnostic,
      "missing_or_null_fixes_may_indicate_old_runtime_or_invalid_record");
    scanRows = [];
    const empty = await request(12, "tools/call", { name: "themis_scan_issue_prs", arguments: { number: 7 } });
    assert.equal(empty.result.isError, true);
    assert.equal(JSON.parse(empty.result.content[0].text).empty_page_projection, "not_observed");
    assert.deepEqual(requests.map((r) => r.path).sort(), [
      "/entities/pr_commit_sets:42", "/entities/pr_file_sets:42", "/entities/prs:42",
      "/entities/pr_file_sets:42", "/entities/pr_file_sets:43", "/entities/issues:7",
      "/entities/issues:7", "/entities/issues:8", "/entities/issues:9", "/entities/prs:42",
      "/entities/issues:11",
      "/entities/prs:43", "/entities/prs:42", "/entities/prs:44",
      "/entities/issues:7", "/search/fulltext", "/entities/issues:7", "/entities/prs:42",
      "/entities/prs:42", "/entities/issues:10", "/health", "/health",
      "/version", "/version",
      "/api/capabilities",
      "/api/capabilities", 
      "/api/capabilities",
      "/api/capabilities", "/graph/traverse",
      "/api/capabilities",
      `/entities/repo_files:${createHash("sha256").update("src/index/graph_index.cpp").digest("hex")}`,
      `/entities/repo_files:${createHash("sha256").update("src/index/large_snapshot.cpp").digest("hex")}`,
      `/entities/repo_files:${createHash("sha256").update("src/index/bom_snapshot.cpp").digest("hex")}`,
      "/vector/index/config",
      "/query/aql", "/query/aql", "/query/aql", "/query/aql", "/query/aql"
    ].sort());
    assert.equal(requests.every((r) => (r.method === "GET" ||
      (r.method === "POST" &&
        ["/query/aql", "/search/fulltext", "/graph/traverse"].includes(r.path ?? ""))) &&
      r.auth === undefined), true);
    assert.equal(stderr.includes("must-not-be-used"), false);
  } finally {
    child.stdin.end();
    await once(child, "exit");
    await new Promise<void>((done, fail) => http.close((err) => err ? fail(err) : done()));
  }
});

test("server refuses invalid origins before processing MCP input", async () => {
  for (const origin of ["http://localhost:1234", "http://private-user:private-token@example.test"]) {
    const child = spawn(process.execPath, [
      resolve(__dirname, "../mcpServer.js"), origin, "2000",
      String(DEVDB_MCP_CONTRACT_VERSION), DEVDB_MCP_ADAPTER_VERSION
    ], {
      stdio: ["pipe", "pipe", "pipe"]
    });
    let stdout = "";
    let stderr = "";
    child.stdout.setEncoding("utf8").on("data", (chunk: string) => { stdout += chunk; });
    child.stderr.setEncoding("utf8").on("data", (chunk: string) => { stderr += chunk; });
    child.stdin.end();
    const [code] = await once(child, "close");
    assert.equal(code, 1);
    assert.equal(stdout, "");
    assert.equal(stderr, "ThemisDB DevDB MCP stopped: configuration or internal error.\n");
  }
});

test("oversized stdio input fails with a fixed, non-data-bearing stderr message", async () => {
  const child = spawn(process.execPath, [
    resolve(__dirname, "../mcpServer.js"), "http://127.0.0.1:28091", "2000",
    String(DEVDB_MCP_CONTRACT_VERSION), DEVDB_MCP_ADAPTER_VERSION
  ], { stdio: ["pipe", "pipe", "pipe"] });
  let stdout = "";
  let stderr = "";
  child.stdout.setEncoding("utf8").on("data", (chunk: string) => { stdout += chunk; });
  child.stderr.setEncoding("utf8").on("data", (chunk: string) => { stderr += chunk; });
  child.stdin.on("error", () => {});
  child.stdin.end("private-input" + "x".repeat(128_001) + "\n");
  const [code] = await once(child, "close");
  assert.equal(code, 1);
  assert.equal(stdout, "");
  assert.equal(stderr, "ThemisDB DevDB MCP stopped: configuration or internal error.\n");
});
