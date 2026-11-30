import assert from "node:assert/strict";
import { createServer } from "node:http";
import type { AddressInfo } from "node:net";
import { once } from "node:events";
import { test } from "node:test";
import { DevDbClient } from "../devdbClient";

test("issue candidate search uses bounded indexed title hits then verifies exact stored references", async () => {
  const requests: Array<{ method?: string; path?: string; authorization?: string; body: string }> = [];
  const issue = {
    id: "issue:7", number: 7, title: "Cache rebuild timeout",
    state: "open", url: "https://github.com/makr-code/ThemisDB/issues/7"
  };
  const pr = {
    id: "pr:42", number: 42, title: "Fix cache rebuild timeout",
    state: "open", url: "https://github.com/makr-code/ThemisDB/pull/42",
    fixes: ["issue:7"]
  };
  const http = createServer((request, response) => {
    let body = "";
    request.setEncoding("utf8").on("data", (chunk: string) => { body += chunk; });
    request.on("end", () => {
      requests.push({
        method: request.method, path: request.url,
        authorization: request.headers.authorization, body
      });
      response.setHeader("content-type", "application/json");
      if (request.method === "GET" && request.url === "/entities/issues:7") {
        response.end(JSON.stringify({ blob: JSON.stringify(issue) }));
      } else if (request.method === "POST" && request.url === "/search/fulltext") {
        const search = JSON.parse(body);
        response.end(JSON.stringify({
          table: "prs", column: "title", query: search.query, count: 1,
          results: [{ pk: "42", score: 1.25 }]
        }));
      } else if (request.method === "GET" && request.url === "/entities/prs:42") {
        response.end(JSON.stringify({ blob: JSON.stringify(pr) }));
      } else {
        response.writeHead(404).end("{}");
      }
    });
  });
  http.listen(0, "127.0.0.1");
  await once(http, "listening");
  try {
    const origin = `http://127.0.0.1:${(http.address() as AddressInfo).port}`;
    const result = await new DevDbClient(origin, undefined, 2_000).suggestIssuePrs(7, 5);
    assert.deepEqual(result.candidates.map((candidate) => [
      candidate.number, candidate.status, candidate.title_score
    ]), [[42, "matched", 1.25]]);
    assert.equal(result.status, "partial");
    assert.equal(result.selected_scan_complete, true);
    assert.equal(result.coverage, "indexed_pr_title_top_n_only");
    assert.equal(result.global_completeness, "not_established");
    assert.equal(result.freshness, "not_checked_against_github");
    assert.equal(result.snapshot, "not_atomic_issue_search_and_entity_reads");
    assert.match(result.interpretation ?? "", /no result proves/);
    assert.deepEqual(requests.map(({ method, path, authorization }) => [method, path, authorization]), [
      ["GET", "/entities/issues:7", undefined],
      ["POST", "/search/fulltext", undefined],
      ["GET", "/entities/issues:7", undefined],
      ["GET", "/entities/prs:42", undefined]
    ]);
    assert.deepEqual(JSON.parse(requests[1].body), {
      table: "prs", column: "title", query: issue.title, limit: 5
    });
  } finally {
    await new Promise<void>((resolve, reject) => http.close((err) => err ? reject(err) : resolve()));
  }
});

test("issue candidate search rejects unsafe clients, invalid candidates, and missing index without fallback", async () => {
  let requests = 0;
  const never: typeof fetch = async () => { requests++; throw new Error("unexpected"); };
  for (const [number, limit] of [
    [0, 10], [Number.MAX_SAFE_INTEGER + 1, 10], [7, 0], [7, 21], [7, true]
  ] as Array<[unknown, unknown]>) {
    await assert.rejects(new DevDbClient("http://127.0.0.1:1", undefined, 1_000, never)
      .suggestIssuePrs(number as number, limit as number));
  }
  await assert.rejects(new DevDbClient("http://localhost:1", undefined, 1_000, never).suggestIssuePrs(7));
  await assert.rejects(new DevDbClient("http://127.0.0.1:1", "secret", 1_000, never).suggestIssuePrs(7));
  assert.equal(requests, 0);

  const issue = {
    id: "issue:7", number: 7, title: "Issue title", state: "open",
    url: "https://github.com/makr-code/ThemisDB/issues/7"
  };
  const invalidHits: unknown[] = [
    [{ pk: "prs:42", score: 1 }],
    [{ pk: "42", score: Number.NaN }],
    [{ pk: "42", score: 1 }, { pk: "42", score: 0.5 }]
  ];
  for (const hits of invalidHits) {
    let call = 0;
    const fetcher: typeof fetch = async () => {
      call++;
      return new Response(call === 1 ? JSON.stringify({ blob: JSON.stringify(issue) }) :
        JSON.stringify({ table: "prs", column: "title", query: "Issue title",
          count: (hits as unknown[]).length, results: hits }));
    };
    await assert.rejects(new DevDbClient("http://127.0.0.1:1", undefined, 1_000, fetcher).suggestIssuePrs(7));
    assert.equal(call, 2);
  }

  const paths: string[] = [];
  let call = 0;
  const missingIndex: typeof fetch = async (input) => {
    paths.push(String(input));
    call++;
    if (call === 1) {
      return new Response(JSON.stringify({ blob: JSON.stringify(issue) }));
    }
    return new Response("private index detail", { status: 400 });
  };
  await assert.rejects(
    new DevDbClient("http://127.0.0.1:1", undefined, 1_000, missingIndex).suggestIssuePrs(7),
    (error: Error) => error.message.includes("no AQL fallback") && !error.message.includes("private")
  );
  assert.deepEqual(paths, [
    "http://127.0.0.1:1/entities/issues:7",
    "http://127.0.0.1:1/search/fulltext"
  ]);
});

test("no indexed title candidates are not reported as proof of no fixing PR", async () => {
  let call = 0;
  const issue = {
    id: "issue:7", number: 7, title: "Issue title", state: "open",
    url: "https://github.com/makr-code/ThemisDB/issues/7"
  };
  const fetcher: typeof fetch = async () => {
    call++;
    if (call === 1) {
      return new Response(JSON.stringify({ blob: JSON.stringify(issue) }));
    }
    return new Response(JSON.stringify({
      table: "prs", column: "title", query: "Issue title", count: 0, results: []
    }));
  };
  const result = await new DevDbClient("http://127.0.0.1:1", undefined, 1_000, fetcher).suggestIssuePrs(7);
  assert.equal(result.status, "no_title_candidates");
  assert.equal(result.global_completeness, "not_established");
  assert.equal(result.freshness, "not_checked_against_github");
  assert.equal(result.selected_scan_complete, false);
  assert.deepEqual(result.candidates, []);
});
