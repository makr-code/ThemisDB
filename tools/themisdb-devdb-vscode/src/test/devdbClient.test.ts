import assert from "node:assert/strict";
import { createServer, type IncomingMessage, type Server, type ServerResponse } from "node:http";
import type { AddressInfo } from "node:net";
import { after, test } from "node:test";
import {
  DevDbClient,
  normalizeBaseUrl
} from "../devdbClient";

const servers: Server[] = [];

after(async () => {
  await Promise.all(
    servers.map(
      (server) =>
        new Promise<void>((resolve, reject) =>
          server.close((error) => (error ? reject(error) : resolve()))
        )
    )
  );
});

test("only accepts loopback HTTP(S) base URLs", () => {
  assert.equal(normalizeBaseUrl("http://127.0.0.1:28091/"), "http://127.0.0.1:28091");
  assert.equal(normalizeBaseUrl("https://[::1]:28091"), "https://[::1]:28091");
  assert.throws(() => normalizeBaseUrl("http://example.test"), /loopback/);
  assert.throws(() => normalizeBaseUrl("http://127.0.0.1:28091/api"), /must not include a path/);
  assert.throws(() => normalizeBaseUrl("http://user:pass@127.0.0.1:28091"), /credentials/);
});

test("bootstrap client confirms indexes, atomic entity batches, manifest and counts", async () => {
  const requests: Array<{ method?: string; path: string; body: unknown }> = [];
  const fetchImpl = (async (input: string | URL | Request, init?: RequestInit) => {
    const url = new URL(String(input));
    const body = init?.body === undefined ? undefined : JSON.parse(String(init.body));
    requests.push({ method: init?.method, path: url.pathname, body });
    if (url.pathname === "/entities/devdb_bootstrap:v1" && (init?.method ?? "GET") === "GET") {
      return Response.json({ blob: JSON.stringify({ status: "complete" }) });
    }
    if (url.pathname === "/query/aql") return Response.json({ result: [1], count: 1 });
    if (url.pathname === "/index/stats") {
      return Response.json(url.searchParams.get("table") === "issues" ? [
        { table: "issues", column: "number", type: "regular" },
        { table: "issues", column: "state", type: "regular" },
        { table: "issues", column: "title", type: "fulltext" }
      ] : [
        { table: "prs", column: "number", type: "regular" },
        { table: "prs", column: "state", type: "regular" },
        { table: "prs", column: "merged", type: "regular" },
        { table: "prs", column: "base", type: "regular" },
        { table: "prs", column: "title", type: "fulltext" }
      ]);
    }
    if (url.pathname === "/entities/batch") {
      const count = (body as { operations: unknown[] }).operations.length;
      return Response.json({ success: true, total: count, succeeded: count, failed: 0 });
    }
    return Response.json({ success: true, key: body?.key });
  }) as typeof fetch;
  const client = new DevDbClient("http://127.0.0.1:28092", undefined, 2_000, fetchImpl);

  await client.ensureDevdbTraceabilityIndexes();
  assert.equal(requests.filter(request => request.path === "/index/create").length, 8);
  await client.verifyDevdbTraceabilityIndexes();
  await client.writeBootstrapEntities("prs", [{
    number: 12, fixes: ["issue:4"], files: []
  }]);
  const batch = requests.find(request => request.path === "/entities/batch");
  const operation = (batch?.body as { operations: Array<{ key: string; blob: string }> }).operations[0];
  assert.equal(operation.key, "prs:12");
  assert.deepEqual(JSON.parse(operation.blob).fixes, "[\"issue:4\"]");
  await client.writePrSnapshots([
    { id: "pr_file_set:12", files_complete: true },
    { id: "pr_commit_set:12", commits_complete: true }
  ]);
  const snapshotBatch = [...requests].reverse().find(request =>
    request.path === "/entities/batch" &&
    (request.body as { operations?: unknown[] }).operations?.length === 2
  );
  assert.deepEqual(
    (snapshotBatch?.body as { operations: Array<{ key: string }> }).operations.map(item => item.key),
    ["pr_file_sets:12", "pr_commit_sets:12"]
  );
  await client.writeBootstrapManifest({ status: "complete" });
  assert.equal(
  requests.find(request => request.path === "/entities/devdb_bootstrap:v1")?.method,
  "PUT"
  );
  assert.deepEqual(await client.readBootstrapManifest(), { status: "complete" });
  assert.equal(await client.countBootstrapEntities("issues"), 1);
});

test("exact entity reads reject responses above the MCP entity byte limit", async () => {
  const { baseUrl, requests } = await startServer((_request, response) => {
    sendJson(response, 200, {
      blob: JSON.stringify({ id: "pr:42", number: 42, payload: "x".repeat(60_000) })
    });
  });

  await assert.rejects(
    new DevDbClient(baseUrl, undefined, 2_000).readEntity("prs", 42),
    /DevDB response for GET \/entities\/prs:42 exceeded the preview size limit/
  );
  assert.deepEqual(requests.map((request) => [request.method, request.url]), [
    ["GET", "/entities/prs:42"]
  ]);
});

test("entity batch reads selected keys sequentially and preserves request order", async () => {
  const { baseUrl, requests } = await startServer((request, response) => {
    const number = request.url?.split(":").pop();
    if (number === "42" || number === "43") {
      sendJson(response, 200, {
        blob: JSON.stringify({ id: `pr:${number}`, number: Number(number), title: `PR ${number}` })
      });
    } else {
      sendJson(response, 404, {});
    }
  });
  const result = await new DevDbClient(baseUrl, undefined, 2_000).readEntities("prs", [43, 42]);
  assert.deepEqual(result.map((item) => item.number), [43, 42]);
  assert.deepEqual(result.map((item) => item.entity.id), ["pr:43", "pr:42"]);
  assert.deepEqual(requests.map((request) => [request.method, request.url, request.authorization]), [
    ["GET", "/entities/prs:43", undefined],
    ["GET", "/entities/prs:42", undefined]
  ]);
});

test("entity batch validates all IDs before issuing a request", async () => {
  const { baseUrl, requests } = await startServer((_request, response) => sendJson(response, 200, {}));
  const client = new DevDbClient(baseUrl, undefined, 2_000);
  for (const [table, numbers] of [
    ["unknown", [42]], ["prs", []], ["prs", [42, 42]], ["prs", [0]],
    ["prs", [1.5]], ["prs", [Number.MAX_SAFE_INTEGER + 1]],
    ["prs", Array.from({ length: 9 }, (_, i) => i + 1)]
  ] as Array<[string, number[]]>) {
    await assert.rejects(client.readEntities(table, numbers), /not allowed|must contain|must be unique/);
  }
  assert.equal(requests.length, 0);
});

test("entity batch stops on a failed key without returning partial results", async () => {
  const { baseUrl, requests } = await startServer((request, response) => {
    if (request.url === "/entities/prs:42") {
      sendJson(response, 200, { blob: JSON.stringify({ id: "pr:42", number: 42 }) });
    } else {
      sendJson(response, 404, {});
    }
  });
  await assert.rejects(
    new DevDbClient(baseUrl, undefined, 2_000).readEntities("prs", [42, 43, 44]),
    /HTTP 404 GET \/entities\/prs:43/
  );
  assert.deepEqual(requests.map((request) => request.url), ["/entities/prs:42", "/entities/prs:43"]);
});

test("entity batch shares one timeout budget across sequential requests", async () => {
  const requests: string[] = [];
  const fetchImpl: typeof fetch = async (input, init) => {
    requests.push(String(input));
    if (requests.length === 1) {
      await new Promise((resolve) => setTimeout(resolve, 300));
      return new Response(JSON.stringify({
        blob: JSON.stringify({ id: "pr:42", number: 42 })
      }));
    }
    return new Promise<Response>((_resolve, reject) => {
      const signal = init?.signal;
      if (!signal) {
        reject(new Error("Missing request timeout signal."));
        return;
      }
      if (signal.aborted) {
        reject(signal.reason);
        return;
      }
      signal.addEventListener("abort", () => reject(signal.reason), { once: true });
    });
  };
  const client = new DevDbClient("http://127.0.0.1:1", undefined, 1_000, fetchImpl);
  await assert.rejects(client.readEntities("prs", [42, 43]), /request failed or timed out/);
  assert.deepEqual(requests, [
    "http://127.0.0.1:1/entities/prs:42",
    "http://127.0.0.1:1/entities/prs:43"
  ]);
});

test("health distinguishes full reachability from a partial response", async () => {
  const { baseUrl, requests } = await startServer((request, response) => {
    if (request.url === "/health") {
      sendJson(response, 200, { status: "ok" });
    } else {
      sendJson(response, 503, { error: "version endpoint unavailable" });
    }
  });
  const result = await new DevDbClient(baseUrl, undefined, 2_000).checkHealth();
  assert.equal(result.status, "partial");
  assert.deepEqual(result.health, { status: "ok" });
  assert.equal(result.version, undefined);
  assert.equal(requests.every((request) => request.method === "GET"), true);
  assert.deepEqual(requests.map((request) => request.url).sort(), ["/health", "/version"]);
});

test("MCP compatibility requires exact server capability and healthy endpoints", async () => {
  const compatible = await startServer((_request, response) => {
    if (_request.url === "/health") {
      sendJson(response, 200, { status: "ok" });
    } else if (_request.url === "/version") {
      sendJson(response, 200, { version: "2.4.0" });
    } else {
      sendJson(response, 200, {
        devdb_mcp: compatibleCapabilities()
      });
    }
  });
  const result = await new DevDbClient(
    compatible.baseUrl, undefined, 2_000
  ).checkMcpCompatibility(1);
  assert.equal(result.status, "compatible");
  assert.equal(result.contract_version, 1);
  assert.equal(result.database_schema_version, 1);
  assert.equal(result.embedding_generation, "not-used-for-read-only-snapshot-tools");
  assert.equal(result.provider_name, "ThemisDB DevDB");

  const incompatible = await startServer((_request, response) => {
    if (_request.url === "/api/capabilities") {
      sendJson(response, 200, {
        devdb_mcp: { ...compatibleCapabilities(), contract_version: 2 }
      });
    } else {
      sendJson(response, 200, { status: "ok" });
    }
  });
  await assert.rejects(
    new DevDbClient(incompatible.baseUrl, undefined, 2_000)
      .checkMcpCompatibility(1),
    /contract mismatch/
  );
  for (const [field, value] of [
    ["provider_name", undefined],
    ["database_schema_version", undefined],
    ["embedding_generation", undefined],
    ["database_schema_version", 2],
    ["embedding_generation", "used-for-tools"]
  ] as Array<[string, unknown]>) {
    const manifest = compatibleCapabilities() as Record<string, unknown>;
    if (value === undefined) delete manifest[field];
    else manifest[field] = value;
    const server = await startServer((request, response) => {
      if (request.url === "/api/capabilities") {
        sendJson(response, 200, { devdb_mcp: manifest });
      } else {
        sendJson(response, 200, request.url === "/version" ? { version: "2.4.0" } : { status: "ok" });
      }
    });
    await assert.rejects(
      new DevDbClient(server.baseUrl, undefined, 2_000).checkMcpCompatibility(1),
      /missing|invalid|incompatible/
    );
  }
});

function compatibleCapabilities() {
  return {
    contract_version: 1,
    read_tools_version: 1,
    provider_name: "ThemisDB DevDB",
    database_schema_version: 1,
    embedding_generation: "not-used-for-read-only-snapshot-tools"
  };
}

test("PR trace returns bounded read-only snapshots and preserves caveats", async () => {
  const shaA = "a".repeat(40);
  const shaB = "b".repeat(40);
  const { baseUrl, requests } = await startServer((request, response) => {
    const tableKey = request.url?.slice("/entities/".length);
    const documents: Record<string, object> = {
      "prs:42": {
        id: "pr:42",
        number: 42,
        url: "https://github.com/makr-code/ThemisDB/pull/42",
        title: "Example PR",
        fixes: ["issue:7"]
      },
      "pr_file_sets:42": {
        id: "pr_file_set:42",
        number: 42,
        repository: "makr-code/ThemisDB",
        pr: "pr:42",
        head_sha: shaA,
        base_sha: shaB,
        file_count: 2,
        files_complete: true,
        files: [
          { path: "src/first.cpp", status: "modified" },
          { path: "tests/second.cpp", status: "added" }
        ]
      },
      "pr_commit_sets:42": {
        id: "pr_commit_set:42",
        number: 42,
        repository: "makr-code/ThemisDB",
        pr: "pr:42",
        head_sha: shaA,
        base_sha: shaB,
        commit_count: 2,
        commits_complete: true,
        commits: [shaA, shaB]
      }
    };
    const document = tableKey ? documents[tableKey] : undefined;
    if (!document) {
      sendJson(response, 404, { error: "not found" });
      return;
    }
    sendJson(response, 200, { blob: JSON.stringify(document) });
  });

  const result = await new DevDbClient(baseUrl, undefined, 2_000).tracePullRequest(42, 1, 1);
  assert.equal(result.status, "available");
  if (result.status !== "available") {
    return;
  }
  assert.deepEqual(result.issue_links, ["issue:7"]);
  assert.equal(result.issue_links_source, "parsed_closing_references_only");
  assert.deepEqual(result.files.items, [{ path: "tests/second.cpp", status: "added" }]);
  assert.deepEqual(result.commits.items, [shaB]);
  assert.equal(result.snapshots_match, true);
  assert.equal(result.freshness, "not_checked_against_github");
  assert.equal(requests.every((request) => request.method === "GET"), true);
  assert.equal(requests.length, 3);
});

test("traces decode the importer's JSON-text array fields", async () => {
  const sha = "a".repeat(40);
  const documents: Record<string, object> = {
    "issues:7": {
      id: "issue:7", number: 7, state: "open", title: "Issue",
      url: "https://github.com/makr-code/ThemisDB/issues/7"
    },
    "prs:42": {
      id: "pr:42", number: 42, state: "open", title: "PR",
      url: "https://github.com/makr-code/ThemisDB/pull/42",
      fixes: JSON.stringify(["issue:7"])
    },
    "pr_file_sets:42": {
      id: "pr_file_set:42", number: 42, repository: "makr-code/ThemisDB",
      pr: "pr:42", head_sha: sha, base_sha: sha, files_complete: true, file_count: 1,
      files: JSON.stringify([{ path: "src/one.cpp", status: "modified" }])
    },
    "pr_commit_sets:42": {
      id: "pr_commit_set:42", number: 42, repository: "makr-code/ThemisDB",
      pr: "pr:42", head_sha: sha, base_sha: sha, commits_complete: true, commit_count: 1,
      commits: JSON.stringify([sha])
    }
  };
  const { baseUrl } = await startServer((request, response) => {
    const document = documents[request.url?.slice("/entities/".length) ?? ""];
    if (document) sendJson(response, 200, { blob: JSON.stringify(document) });
    else sendJson(response, 404, {});
  });
  const client = new DevDbClient(baseUrl, undefined, 2_000);
  const trace = await client.tracePullRequest(42);
  assert.equal(trace.status, "available");
  if (trace.status !== "available") throw new Error("PR not available");
  assert.deepEqual(trace.issue_links, ["issue:7"]);
  assert.equal(trace.files.total, 1);
  assert.equal(trace.commits.total, 1);
  assert.equal((await client.traceIssue(7, [42])).candidates[0].status, "matched");
  assert.equal((await client.analyzePrPathScope(42)).status, "observed");
});

test("encoded arrays reject malformed, non-array, and duplicate-key JSON", async () => {
  let encoded = "";
  const { baseUrl } = await startServer((request, response) => {
    if (request.url === "/entities/prs:42") {
      sendJson(response, 200, { blob: JSON.stringify({
        id: "pr:42", number: 42, title: "PR",
        url: "https://github.com/makr-code/ThemisDB/pull/42", fixes: encoded
      }) });
    } else {
      sendJson(response, 404, {});
    }
  });
  const client = new DevDbClient(baseUrl, undefined, 2_000);
  for (const value of ["[", "{}", '[{"a":1,"a":2}]']) {
    encoded = value;
    await assert.rejects(client.tracePullRequest(42), /invalid encoded fixes array/);
  }
});

test("encoded snapshot arrays fail closed for PR trace and path scope", async () => {
  let badTable = "pr_file_sets";
  const { baseUrl } = await startServer((request, response) => {
    const key = request.url?.slice("/entities/".length);
    if (key === "prs:42") {
      sendJson(response, 200, { blob: JSON.stringify({
        id: "pr:42", number: 42, title: "PR",
        url: "https://github.com/makr-code/ThemisDB/pull/42", fixes: []
      }) });
    } else if (key === `${badTable}:42`) {
      const field = badTable === "pr_file_sets" ? "files" : "commits";
      sendJson(response, 200, { blob: JSON.stringify({ [field]: "{}" }) });
    } else {
      sendJson(response, 404, {});
    }
  });
  const client = new DevDbClient(baseUrl, undefined, 2_000);
  await assert.rejects(client.tracePullRequest(42), /invalid encoded files array/);
  assert.equal((await client.analyzePrPathScope(42)).status, "unverifiable");
  badTable = "pr_commit_sets";
  await assert.rejects(client.tracePullRequest(42), /invalid encoded commits array/);
});

test("missing records are reported as unknown rather than empty", async () => {
  const { baseUrl } = await startServer((_, response) => sendJson(response, 404, { error: "not found" }));
  const client = new DevDbClient(baseUrl, undefined, 2_000);
  assert.deepEqual(await client.tracePullRequest(404), {
    status: "not_imported",
    number: 404,
    message: "PR metadata is not imported; this does not mean the PR is empty or missing on GitHub."
  });
});

test("missing snapshots stay explicitly incomplete when PR metadata exists", async () => {
  const { baseUrl } = await startServer((request, response) => {
    if (request.url === "/entities/prs:43") {
      sendJson(response, 200, {
        blob: JSON.stringify({
          id: "pr:43",
          number: 43,
          url: "https://github.com/makr-code/ThemisDB/pull/43",
          title: "PR without hydrated snapshots",
          fixes: []
        })
      });
    } else {
      sendJson(response, 404, { error: "not found" });
    }
  });
  const result = await new DevDbClient(baseUrl, undefined, 2_000).tracePullRequest(43);
  assert.equal(result.status, "available");
  if (result.status !== "available") {
    return;
  }
  assert.equal(result.files.status, "not_imported");
  assert.equal(result.commits.status, "not_imported");
  assert.equal(result.snapshots_match, null);
});

test("PR path scope counts only exact rules across one declared complete snapshot", async () => {
  const shaA = "a".repeat(40);
  const shaB = "b".repeat(40);
  const files = [
    { path: "src/one.cpp", status: "modified" },
    { path: "tests/one.cpp", status: "added" },
    { path: "docs/design.md", status: "modified" },
    { path: "docs/sub/design.markdown", status: "added" },
    { path: ".github/issues/012-expand-integration-test-coverage.md", status: "modified" },
    { path: "docs/design.MD", status: "modified" },
    { path: "docs/new.cpp", previous_path: "src/one.cpp", status: "renamed" }
  ];
  const { baseUrl, requests } = await startServer((request, response) => {
    if (request.url === "/entities/pr_file_sets:42") {
      sendJson(response, 200, { blob: JSON.stringify({
        id: "pr_file_set:42",
        number: 42,
        repository: "makr-code/ThemisDB",
        pr: "pr:42",
        head_sha: shaA,
        base_sha: shaB,
        files_complete: true,
        file_count: files.length,
        changed_path_count: files.length,
        files
      }) });
    } else {
      sendJson(response, 404, {});
    }
  });

  const result = await new DevDbClient(baseUrl, undefined, 2_000).analyzePrPathScope(42);
  assert.equal(result.status, "observed");
  assert.deepEqual(result.path_counts, { src_paths: 1, tests_paths: 1, docs_markdown_paths: 2 });
  assert.equal(result.unique_paths_examined, 7);
  assert.match(result.path_unit, /previous_path/);
  assert.match(result.path_rules.docs_markdown_paths, /case-sensitive/);
  assert.equal(result.snapshot?.status, "declared_complete_and_metadata_consistent");
  assert.equal(result.global_completeness, "not_established");
  assert.equal(result.freshness, "not_checked_against_github");
  assert.equal(JSON.stringify(result).includes(".github/issues/"), false);
  assert.deepEqual(requests.map((request) => [request.method, request.url]), [
    ["GET", "/entities/pr_file_sets:42"]
  ]);
});

test("PR path scope returns no counts for missing, incomplete, truncated, or malformed snapshots", async () => {
  const sha = "a".repeat(40);
  const makeSnapshot = (number: number, extra: Record<string, unknown> = {}) => ({
    id: `pr_file_set:${number}`,
    number,
    repository: "makr-code/ThemisDB",
    pr: `pr:${number}`,
    head_sha: sha,
    base_sha: sha,
    files_complete: true,
    file_count: 1,
    changed_path_count: 1,
    files: [{ path: "src/one.cpp", status: "modified" }],
    ...extra
  });
  const documents: Record<string, object> = {
    "pr_file_sets:2": makeSnapshot(2, { files_complete: false }),
    "pr_file_sets:3": makeSnapshot(3, { file_count: 2 }),
    "pr_file_sets:4": makeSnapshot(4, { files: [{ path: "src/../outside.cpp", status: "modified" }] }),
    "pr_file_sets:5": makeSnapshot(5, { changed_path_count: 2 }),
    "pr_file_sets:6": makeSnapshot(6, {
      files: [{ path: "src/one.cpp", previous_path: "old.cpp", status: "modified" }]
    }),
    "pr_file_sets:7": makeSnapshot(7, { file_count: 2, files: [
      { path: "src/one.cpp", status: "modified" },
      { path: "src/one.cpp", status: "modified" }
    ] }),
    "pr_file_sets:8": makeSnapshot(8, { file_count: 2, files: [
      { path: "src/one.cpp", status: "added" },
      { path: "src/one.cpp", status: "modified" }
    ] }),
    "pr_file_sets:9": makeSnapshot(9, { file_count: 2, files: [
      { path: "src/one.cpp", status: "added" },
      { path: "src/one.cpp", status: "removed" }
    ] })
  };
  const { baseUrl } = await startServer((request, response) => {
    const number = request.url?.slice("/entities/pr_file_sets:".length);
    const document = number ? documents[`pr_file_sets:${number}`] : undefined;
    if (document) sendJson(response, 200, { blob: JSON.stringify(document) });
    else sendJson(response, 404, {});
  });
  const client = new DevDbClient(baseUrl, undefined, 2_000);
  const expected = new Map([
    [1, "snapshot_not_imported"],
    [2, "snapshot_not_marked_complete"],
    [3, "snapshot_file_count_mismatch"],
    [4, "snapshot_file_entry_invalid"],
    [5, "snapshot_changed_path_count_mismatch"],
    [6, "snapshot_file_entry_invalid"],
    [7, "snapshot_file_entry_invalid"],
    [8, "snapshot_file_entry_invalid"]
  ]);
  for (const [number, reason] of expected) {
    const result = await client.analyzePrPathScope(number);
    assert.equal(result.status, "unverifiable");
    assert.equal(result.reason, reason);
    assert.equal("path_counts" in result, false);
  }
  const replacement = await client.analyzePrPathScope(9);
  assert.equal(replacement.status, "observed");
  assert.equal(replacement.path_counts?.src_paths, 1);
});

test("PR path scope validates the selected number before reading", async () => {
  let requests = 0;
  const client = new DevDbClient("http://127.0.0.1:28091", undefined, 2_000, async () => {
    requests += 1;
    return new Response("{}");
  });
  for (const value of [0, -1, 1.5, Number.MAX_SAFE_INTEGER + 1, true]) {
    await assert.rejects(client.analyzePrPathScope(value as number), /positive safe integer/);
  }
  assert.equal(requests, 0);
});

test("oversized PR file snapshots are unverifiable and cancelled at the strict trace bound", async () => {
  let chunksRead = 0;
  let cancelled = 0;
  const fetchLarge: typeof fetch = async () => {
    const stream = new ReadableStream<Uint8Array>({
      pull(controller) {
        chunksRead += 1;
        controller.enqueue(new Uint8Array(100_000));
      },
      cancel() {
        cancelled += 1;
      }
    }, { highWaterMark: 0 });
    return new Response(stream, { status: 200 });
  };
  const client = new DevDbClient("http://127.0.0.1:28091", undefined, 2_000, fetchLarge);
  const result = await client.analyzePrPathScope(42);
  assert.equal(result.status, "unverifiable");
  assert.equal(result.reason, "snapshot_invalid_or_over_limit");
  assert.equal("path_counts" in result, false);
  assert.equal(chunksRead, 3);
  assert.equal(cancelled, 1);
});

test("incomplete snapshots and redirects fail closed", async () => {
  const sha = "a".repeat(40);
  let redirect = false;
  const { baseUrl, requests } = await startServer((request, response) => {
    if (redirect) {
      response.writeHead(302, { Location: "http://127.0.0.1:1/redirect-target" });
      response.end();
      return;
    }
    const tableKey = request.url?.slice("/entities/".length);
    const documents: Record<string, object> = {
      "prs:9": {
        id: "pr:9",
        number: 9,
        url: "https://github.com/makr-code/ThemisDB/pull/9",
        title: "Example",
        fixes: []
      },
      "pr_file_sets:9": {
        id: "pr_file_set:9",
        number: 9,
        repository: "makr-code/ThemisDB",
        pr: "pr:9",
        head_sha: sha,
        base_sha: sha,
        file_count: 0,
        files_complete: false,
        files: []
      }
    };
    const document = tableKey ? documents[tableKey] : undefined;
    if (!document) {
      sendJson(response, 404, { error: "not found" });
    } else {
      sendJson(response, 200, { blob: JSON.stringify(document) });
    }
  });
  const client = new DevDbClient(baseUrl, "local-test-token", 2_000);
  await assert.rejects(client.tracePullRequest(9), /invalid or incomplete stored snapshot/);
  assert.equal(requests.every((request) => request.authorization === "Bearer local-test-token"), true);
  redirect = true;
  const health = await client.checkHealth();
  assert.equal(health.status, "unavailable");
  assert.equal(health.errors.every((message) => message.includes("refused HTTP redirect")), true);
  assert.equal(requests.slice(2).every((request) => request.url !== "/redirect-target"), true);
});

test("trace input is bounded and validated", async () => {
  const client = new DevDbClient("http://127.0.0.1:28091", undefined, 2_000);
  await assert.rejects(client.tracePullRequest(0), /positive safe integer/);
  await assert.rejects(client.tracePullRequest(1, -1), /non-negative safe integer/);
  await assert.rejects(client.tracePullRequest(1, 0, 101), /between 1 and 100/);
});

test("HTTP error bodies and status text are never reported", async () => {
  const fetchError: typeof fetch = async () =>
    new Response("sensitive-server-error", { status: 500, statusText: "sensitive-status" });
  const client = new DevDbClient("http://127.0.0.1:28091", undefined, 2_000, fetchError);
  const result = await client.checkHealth();
  assert.equal(result.status, "unavailable");
  assert.equal(result.errors.every((error) => error.includes("HTTP 500")), true);
  assert.equal(JSON.stringify(result).includes("sensitive"), false);
  await assert.rejects(client.tracePullRequest(42), (error: Error) => {
    assert.match(error.message, /HTTP 500/);
    assert.doesNotMatch(error.message, /sensitive/);
    return true;
  });
});

test("oversized streaming bodies are cancelled while reading", async () => {
  let chunksRead = 0;
  let cancelled = 0;
  const fetchLarge: typeof fetch = async () => {
    const stream = new ReadableStream<Uint8Array>({
      pull(controller) {
        chunksRead += 1;
        controller.enqueue(new Uint8Array(100_000));
      },
      cancel() {
        cancelled += 1;
      }
    }, { highWaterMark: 0 });
    return new Response(stream, { status: 200 });
  };
  const client = new DevDbClient("http://127.0.0.1:28091", undefined, 2_000, fetchLarge);
  await assert.rejects(client.tracePullRequest(42), /exceeded the preview size limit/);
  assert.equal(chunksRead, 21);
  assert.equal(cancelled, 1);
});

function traceDoc(kind: "issue" | "pr", number: number, extra: Record<string, unknown> = {}): object {
  return {
    id: `${kind}:${number}`, number, title: "Test", state: "open",
    url: `https://github.com/makr-code/ThemisDB/${kind === "issue" ? "issues" : "pull"}/${number}`,
    ...extra
  };
}

test("issue trace reads only selected PRs and requires exact closing references", async () => {
  const { baseUrl, requests } = await startServer((request, response) => {
    const docs: Record<string, object> = {
      "/entities/issues:7": traceDoc("issue", 7),
      "/entities/prs:10": traceDoc("pr", 10, { fixes: ["issue:7", "issue:70"] }),
      "/entities/prs:11": traceDoc("pr", 11, { fixes: ["issue:70"] })
    };
    const doc = docs[request.url ?? ""];
    if (doc) sendJson(response, 200, { blob: JSON.stringify(doc) });
    else sendJson(response, 404, {});
  });
  const client = new DevDbClient(baseUrl, undefined, 2_000);
  const complete = await client.traceIssue(7, [10, 11]);
  assert.equal(complete.issue.status, "stored_metadata");
  assert.deepEqual(complete.candidates.map((row) => row.status), ["matched", "not_matched"]);
  assert.deepEqual(complete.candidates[0].pr, traceDoc("pr", 10));
  assert.equal(complete.coverage, "caller_selected_only");
  assert.equal(complete.selected_scan_complete, true);
  assert.equal(complete.evidence, "parsed_closing_references_only");
  assert.equal(complete.freshness, "not_checked_against_github");
  const missing = await client.traceIssue(8, [12, 10]);
  assert.equal(missing.issue.status, "not_imported");
  assert.deepEqual(missing.candidates.map((row) => row.status), ["not_imported", "not_matched"]);
  assert.equal(missing.selected_scan_complete, false);
  assert.deepEqual(requests.map((r) => r.url), [
    "/entities/issues:7", "/entities/prs:10", "/entities/prs:11",
    "/entities/issues:8", "/entities/prs:12", "/entities/prs:10"
  ]);
  assert.ok(requests.every((r) => r.method === "GET" && r.authorization === undefined));
});

test("issue trace validates inputs before sending any request", async () => {
  let requests = 0;
  const client = new DevDbClient("http://127.0.0.1:1", undefined, 2_000, async () => {
    requests++;
    throw new Error("unexpected");
  });
  for (const [number, prs] of [
    [0, [1]], [true, [1]], [Number.MAX_SAFE_INTEGER + 1, [1]], [1, []],
    [1, [2, 2]], [1, [0]], [1, [1.2]], [1, [Number.MAX_SAFE_INTEGER + 1]],
    [1, Array.from({ length: 21 }, (_, i) => i + 1)], [1, "1"]
  ] as Array<[unknown, unknown]>) {
    await assert.rejects(client.traceIssue(number as number, prs as number[]));
  }
  assert.equal(requests, 0);
});

test("issue trace rejects malformed and ambiguous JSON and metadata but continues after invalid candidates", async () => {
  const valid = traceDoc("pr", 10, { fixes: ["issue:7"] });
  const invalidBodies: Record<string, string | Buffer> = {
    "11": JSON.stringify({ blob: JSON.stringify(traceDoc("pr", 11, { fixes: ["issue:7", "issue:7"] })) }),
    "12": JSON.stringify({ blob: JSON.stringify(traceDoc("pr", 12, { fixes: ["issue:07"] })) }),
    "13": JSON.stringify({ blob: JSON.stringify(traceDoc("pr", 13, { fixes: ["issue:7\n"] })) }),
    "14": JSON.stringify({ blob: JSON.stringify(traceDoc("pr", 14, { title: "bad\u0085", fixes: [] })) }),
    "15": JSON.stringify({ blob: JSON.stringify(traceDoc("pr", 15, { title: "\ud800", fixes: [] })) }),
    "16": JSON.stringify({ blob: JSON.stringify(traceDoc("pr", 16, { url: "https://evil.test", fixes: [] })) }),
    "17": JSON.stringify({ blob: JSON.stringify(traceDoc("pr", 17, { fixes: ["issue:9007199254740992"] })) }),
    "18": `{"blob":"{}","bl\\u006fb":"{}"}`,
    "19": JSON.stringify({ blob: '{"id":"pr:19","number":19,"x":{"a":1,"a":2}}' }),
    "20": JSON.stringify({ blob: JSON.stringify(traceDoc("pr", 20, { fixes: [] })).replace('"number":20', '"number":20.0') }),
    "21": Buffer.from([0xff, 0xfe]),
    "22": "x".repeat(262_145),
    "23": '{"blob":',
    "24": JSON.stringify({ blob: JSON.stringify(traceDoc("pr", 24, { title: "x".repeat(513), fixes: [] })) }),
    "25": JSON.stringify({ blob: JSON.stringify(traceDoc("pr", 25, { state: "unknown", fixes: [] })) })
  };
  const { baseUrl, requests } = await startServer((request, response) => {
    if (request.url === "/entities/issues:7") return sendJson(response, 200, { blob: JSON.stringify(traceDoc("issue", 7)) });
    const number = request.url?.split(":").pop() ?? "";
    if (number === "10") return sendJson(response, 200, { blob: JSON.stringify(valid) });
    response.writeHead(200).end(invalidBodies[number]);
  });
  const result = await new DevDbClient(baseUrl, undefined, 2_000).traceIssue(7, [
    11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 10
  ]);
  assert.deepEqual(result.candidates.map((row) => row.status), [...Array(15).fill("invalid"), "matched"]);
  assert.equal(result.selected_scan_complete, false);
  assert.equal(requests.length, 17);
});

test("issue failures are generic; candidate transport errors stop subsequent reads", async () => {
  let issueFails = true;
  const { baseUrl, requests } = await startServer((request, response) => {
    if (request.url === "/entities/issues:7") {
      if (issueFails) return response.writeHead(500).end("private issue data");
      return sendJson(response, 200, { blob: JSON.stringify(traceDoc("issue", 7)) });
    }
    if (request.url === "/entities/prs:10") return response.writeHead(302, { Location: "/secret" }).end();
    return sendJson(response, 200, { blob: JSON.stringify(traceDoc("pr", 11, { fixes: [] })) });
  });
  const client = new DevDbClient(baseUrl, undefined, 2_000);
  await assert.rejects(client.traceIssue(7, [10]), (error: Error) => {
    assert.match(error.message, /issue entity could not be read or is invalid/);
    assert.doesNotMatch(error.message, /private/);
    return true;
  });
  issueFails = false;
  const result = await client.traceIssue(7, [10, 11]);
  assert.deepEqual(result.candidates.map((row) => row.status), ["read_error", "not_checked"]);
  assert.deepEqual(requests.map((row) => row.url), ["/entities/issues:7", "/entities/issues:7", "/entities/prs:10"]);
});

test("issue metadata fails closed and valid non-BMP titles are counted in code points", async () => {
  let doc = traceDoc("issue", 7, { state: "broken" });
  const { baseUrl, requests } = await startServer((request, response) => {
    if (request.url === "/entities/issues:7") return sendJson(response, 200, { blob: JSON.stringify(doc) });
    return sendJson(response, 200, { blob: JSON.stringify(traceDoc("pr", 10, { fixes: ["issue:7"] })) });
  });
  const client = new DevDbClient(baseUrl, undefined, 2_000);
  await assert.rejects(client.traceIssue(7, [10]), /issue entity has invalid metadata/);
  assert.equal(requests.length, 1);
  doc = traceDoc("issue", 7, { title: "😀".repeat(512) });
  assert.equal((await client.traceIssue(7, [10])).issue.status, "stored_metadata");
  doc = traceDoc("issue", 7, { title: "😀".repeat(513) });
  await assert.rejects(client.traceIssue(7, [10]), /invalid metadata/);
});

test("candidate HTTP error is read_error without leaking response data", async () => {
  const { baseUrl, requests } = await startServer((request, response) => {
    if (request.url === "/entities/issues:7") return sendJson(response, 200, { blob: JSON.stringify(traceDoc("issue", 7)) });
    response.writeHead(500).end("private candidate data");
  });
  const result = await new DevDbClient(baseUrl, undefined, 2_000).traceIssue(7, [10, 11]);
  assert.deepEqual(result.candidates.map((row) => row.status), ["read_error", "not_checked"]);
  assert.doesNotMatch(JSON.stringify(result), /private/);
  assert.equal(requests.length, 2);
});

test("issue trace treats failed response streams and timeout as read errors", async () => {
  const issueBody = JSON.stringify({ blob: JSON.stringify(traceDoc("issue", 7)) });
  const fetchFailedStream: typeof fetch = async (input) => {
    if (String(input).endsWith("/entities/issues:7")) return new Response(issueBody);
    return new Response(new ReadableStream({ start(controller) { controller.error(new Error("private")); } }));
  };
  const failed = await new DevDbClient("http://127.0.0.1:1", undefined, 1_000, fetchFailedStream).traceIssue(7, [10, 11]);
  assert.deepEqual(failed.candidates.map((row) => row.status), ["read_error", "not_checked"]);
  const { baseUrl, requests } = await startServer((request, response) => {
    if (request.url === "/entities/issues:7") return sendJson(response, 200, { blob: JSON.stringify(traceDoc("issue", 7)) });
    response.writeHead(200);
    response.write("{");
    setTimeout(() => response.end(), 1_500);
  });
  const timedOut = await new DevDbClient(baseUrl, undefined, 1_000).traceIssue(7, [10, 11]);
  assert.deepEqual(timedOut.candidates.map((row) => row.status), ["read_error", "not_checked"]);
  assert.equal(requests.length, 2);
});

async function startServer(
  handler: (request: IncomingMessage, response: ServerResponse) => void
): Promise<{
  baseUrl: string;
  requests: Array<{ method: string | undefined; url: string | undefined; authorization: string | undefined }>;
}> {
  const requests: Array<{
    method: string | undefined;
    url: string | undefined;
    authorization: string | undefined;
  }> = [];
  const server = createServer((request, response) => {
    requests.push({
      method: request.method,
      url: request.url,
      authorization: request.headers.authorization
    });
    handler(request, response);
  });
  servers.push(server);
  await new Promise<void>((resolve, reject) => {
    server.once("error", reject);
    server.listen(0, "127.0.0.1", resolve);
  });
  const address = server.address() as AddressInfo;
  return { baseUrl: `http://127.0.0.1:${address.port}`, requests };
}

function sendJson(response: ServerResponse, status: number, body: unknown): void {
  response.writeHead(status, { "content-type": "application/json" });
  response.end(JSON.stringify(body));
}
