import assert from "node:assert/strict";
import { createServer } from "node:http";
import type { AddressInfo } from "node:net";
import { once } from "node:events";
import { test } from "node:test";
import { DevDbClient } from "../devdbClient";

function envelope(result: unknown[]): object {
  return { table: "prs", count: result.length, result };
}

test("scan sends one fixed credential-free POST and reports only partial page evidence", async () => {
  const requests: Array<{ method?: string; url?: string; authorization?: string; body: string }> = [];
  const http = createServer((request, response) => {
    let body = "";
    request.setEncoding("utf8").on("data", (chunk: string) => { body += chunk; });
    request.on("end", () => {
      requests.push({ method: request.method, url: request.url, authorization: request.headers.authorization, body });
      response.writeHead(200, { "content-type": "application/json" }).end(JSON.stringify(envelope([
        { number: 10.0, fixes: ["issue:7", "issue:70"] },
        { number: 11, fixes: ["issue:70"] }
      ])));
    });
  });
  http.listen(0, "127.0.0.1");
  await once(http, "listening");
  try {
    const origin = `http://127.0.0.1:${(http.address() as AddressInfo).port}`;
    const result = await new DevDbClient(origin, undefined, 2_000).scanIssuePrs(7, 4, 2);
    assert.deepEqual(requests, [{
      method: "POST", url: "/query/aql", authorization: undefined,
      body: JSON.stringify({
        query: "FOR p IN prs LIMIT 4, 2 RETURN {number:p.number,fixes:p.fixes}", allow_full_scan: true
      })
    }]);
    assert.deepEqual(result.candidates.map((row) => row.status), ["matched", "not_matched"]);
    assert.equal(result.status, "partial");
    assert.equal(result.suggested_next_offset, 6);
    assert.equal(result.coverage, "single_unordered_page_only");
    assert.equal(result.global_completeness, "not_established");
    assert.match(result.user_notice, /partial, single-page scan/);
    assert.match(result.user_notice, /completeness and GitHub freshness are not established/);
    assert.match(result.user_notice, /missing match does not prove/);
    assert.equal(result.snapshot, "not_atomic_page_order_not_stable");
    assert.equal(result.server_scan_bound, "limit_applied_after_fetch");
    assert.equal(result.freshness, "not_checked_against_github");
    assert.match(result.interpretation, /Never infer absence/);
  } finally {
    await new Promise<void>((resolve, reject) => http.close((err) => err ? reject(err) : resolve()));
  }
});

test("scan decodes imported JSON-text fixes and rejects malformed encodings", async () => {
  const client = new DevDbClient("http://127.0.0.1:1", undefined, 1_000,
    async () => new Response(JSON.stringify(envelope([
      { number: 10, fixes: '["issue:7"]' },
      { number: 11, fixes: '["issue:8"]' },
      { number: 12, fixes: "[" },
      { number: 13, fixes: "{}" }
    ]))));
  const scan = await client.scanIssuePrs(7);
  assert.deepEqual(scan.candidates.map((row) => row.status),
    ["matched", "not_matched", "unverifiable", "unverifiable"]);
  assert.equal(scan.status, "unverifiable");
});

test("scan rejects invalid numbers, hostnames and token-bearing clients before network", async () => {
  let requests = 0;
  const fetcher: typeof fetch = async () => { requests++; throw new Error("unexpected"); };
  const client = new DevDbClient("http://127.0.0.1:1", undefined, 1_000, fetcher);
  for (const [number, offset, limit] of [
    [0, 0, 1], [true, 0, 1], [Number.MAX_SAFE_INTEGER + 1, 0, 1], ["7", 0, 1],
    [7, -1, 1], [7, 10001, 1], [7, 1.5, 1], [7, true, 1],
    [7, 0, 0], [7, 0, 51], [7, 0, null], [7, 0, "1"]
  ] as Array<[unknown, unknown, unknown]>) {
    await assert.rejects(client.scanIssuePrs(number as number, offset as number, limit as number));
  }
  await assert.rejects(new DevDbClient("http://localhost:1", undefined, 1_000, fetcher).scanIssuePrs(7));
  await assert.rejects(new DevDbClient("http://127.0.0.1:1", "secret", 1_000, fetcher).scanIssuePrs(7));
  assert.equal(requests, 0);
});

test("scan marks old projections, invalid references, numbers, duplicate rows and empty pages unverifiable", async () => {
  let result: unknown[] = [
    { number: 1, fixes: null }, { number: 2, fixes: ["issue:7"] },
    { number: 3 }, { number: 4, fixes: ["issue:07"] },
    { number: 5, fixes: ["issue:7", "issue:7"] }, { number: 6, fixes: ["issue:7\n"] },
    { number: 7, fixes: ["issue:9007199254740992"] }, { number: true, fixes: [] },
    { number: 3.5, fixes: [] }, { number: 0, fixes: [] }, { number: 2 ** 53, fixes: [] },
    null, { number: 8, fixes: ["issue:7"] }, { number: 8.0, fixes: [] }
  ];
  const client = new DevDbClient("http://127.0.0.1:1", undefined, 1_000,
    async () => new Response(JSON.stringify(envelope(result))));
  const scan = await client.scanIssuePrs(7);
  assert.equal(scan.status, "unverifiable");
  assert.equal(scan.candidates[1].status, "matched");
  assert.ok(scan.candidates.every((row, i) => i === 1 || row.status === "unverifiable"));
  assert.equal(scan.candidates[12].reason, "duplicate_pr_number");
  assert.equal(scan.candidates[13].reason, "duplicate_pr_number");
  assert.equal(scan.diagnostic, "missing_or_null_fixes_may_indicate_old_runtime_or_invalid_record");
  assert.doesNotMatch(JSON.stringify(scan), /"fixes"/);
  result = [];
  const empty = await client.scanIssuePrs(7);
  assert.equal(empty.status, "unverifiable");
  assert.equal(empty.empty_page_projection, "not_observed");
  assert.equal(empty.suggested_next_offset, null);
});

test("scan rejects invalid envelopes, duplicate keys, bad UTF-8, oversize and redirect", async () => {
  const badBodies: Array<string | Uint8Array> = [
    '{"table":"prs","count":1,"result":[]}',
    '{"table":"prs","count":1.0,"result":[{}]}',
    '{"table":"prs","count":0,"result":[],"result":[]}',
    '{"table":"prs","count":0,"result":[],"entities":[{}]}',
    "x".repeat(262_145), new Uint8Array([0xff])
  ];
  for (const body of badBodies) {
    const client = new DevDbClient("http://127.0.0.1:1", undefined, 1_000,
      async () => new Response(body as BodyInit));
    await assert.rejects(client.scanIssuePrs(7));
  }
  const paths: string[] = [];
  const http = createServer((request, response) => {
    paths.push(request.url ?? "");
    response.writeHead(302, { Location: "/secret" }).end("private body");
  });
  http.listen(0, "127.0.0.1");
  await once(http, "listening");
  try {
    const origin = `http://127.0.0.1:${(http.address() as AddressInfo).port}`;
    await assert.rejects(new DevDbClient(origin, undefined, 1_000).scanIssuePrs(7), (error: Error) => {
      assert.match(error.message, /HTTP 302/);
      assert.doesNotMatch(error.message, /private/);
      return true;
    });
    assert.deepEqual(paths, ["/query/aql"]);
  } finally {
    await new Promise<void>((resolve, reject) => http.close((err) => err ? reject(err) : resolve()));
  }
});

test("scan stops on failed body streams and bounds continuation", async () => {
  const failed: typeof fetch = async () =>
    new Response(new ReadableStream({ start(controller) { controller.error(new Error("private")); } }));
  await assert.rejects(new DevDbClient("http://127.0.0.1:1", undefined, 1_000, failed).scanIssuePrs(7),
    (error: Error) => !error.message.includes("private"));
  const fetcher: typeof fetch = async () => new Response(JSON.stringify(envelope([{ number: 1, fixes: [] }])));
  const client = new DevDbClient("http://127.0.0.1:1", undefined, 1_000, fetcher);
  assert.equal((await client.scanIssuePrs(7, 10000, 1)).suggested_next_offset, null);
  assert.equal((await client.scanIssuePrs(7, 0, 2)).suggested_next_offset, null);
});

test("scan enforces stream limit and rejects unexpected success statuses", async () => {
  let chunks = 0;
  let cancelled = 0;
  const large: typeof fetch = async () => new Response(new ReadableStream<Uint8Array>({
    pull(controller) { chunks++; controller.enqueue(new Uint8Array(100_000)); },
    cancel() { cancelled++; }
  }, { highWaterMark: 0 }));
  await assert.rejects(new DevDbClient("http://127.0.0.1:1", undefined, 1_000, large).scanIssuePrs(7), /size limit/);
  assert.equal(chunks, 3);
  assert.equal(cancelled, 1);
  const created: typeof fetch = async () => new Response("private", { status: 201 });
  await assert.rejects(new DevDbClient("http://127.0.0.1:1", undefined, 1_000, created).scanIssuePrs(7),
    (error: Error) => error.message.includes("HTTP 201") && !error.message.includes("private"));
});

test("scan times out an actual stalled HTTP response without leaking a server body", async () => {
  const http = createServer((_, response) => {
    response.writeHead(200);
    response.write("private");
    setTimeout(() => response.end(), 1_500);
  });
  http.listen(0, "127.0.0.1");
  await once(http, "listening");
  try {
    const origin = `http://127.0.0.1:${(http.address() as AddressInfo).port}`;
    await assert.rejects(new DevDbClient(origin, undefined, 1_000).scanIssuePrs(7),
      (error: Error) => error.message.includes("timed out") && !error.message.includes("private"));
  } finally {
    await new Promise<void>((resolve, reject) => http.close((err) => err ? reject(err) : resolve()));
  }
});
