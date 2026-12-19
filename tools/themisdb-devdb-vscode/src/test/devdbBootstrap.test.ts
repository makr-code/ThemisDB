import assert from "node:assert/strict";
import { test } from "node:test";
import {
  bootstrapDevDb, issueDocument, pullRequestDocument,
  validateGitHubToken, validateRepository, type BootstrapTarget
} from "../devdbBootstrap";
import { DevDbError } from "../devdbClient";

const COMPLETED_AT = "2026-12-16T07:00:00.000Z";

class FakeTarget implements BootstrapTarget {
  manifest: Record<string, unknown> | null = null;
  indexCalls = 0;
  indexVerificationCalls = 0;
  readonly stored = new Map<string, Record<string, unknown>>();
  failWrites = 0;
  writeAttempts = 0;

  async ensureDevdbTraceabilityIndexes(): Promise<void> {
    this.indexCalls++;
  }

  async verifyDevdbTraceabilityIndexes(): Promise<void> {
    this.indexVerificationCalls++;
  }

  async writeBootstrapEntities(
    table: "issues" | "prs",
    records: Array<Record<string, unknown>>
  ): Promise<void> {
    this.writeAttempts++;
    if (this.failWrites > 0) {
      this.failWrites--;
      throw new DevDbError("rate limited", 429);
    }
    for (const record of records) {
      this.stored.set(`${table}:${record.number}`, { ...record });
    }
  }

  async readBootstrapManifest(): Promise<Record<string, unknown> | null> {
    return this.manifest === null ? null : { ...this.manifest };
  }

  async writeBootstrapManifest(manifest: Record<string, unknown>): Promise<void> {
    this.manifest = { ...manifest };
  }

  async countBootstrapEntities(table: "issues" | "prs"): Promise<number> {
    return [...this.stored.keys()].filter(key => key.startsWith(`${table}:`)).length;
  }
}

test("bootstrap minimizes GitHub issue and PR metadata", () => {
  assert.equal(validateRepository(" Makr-Code/ThemisDB "), "makr-code/themisdb");
  assert.throws(() => validateRepository("https://github.com/makr-code/ThemisDB"), /OWNER\/REPO/);
  assert.equal(validateGitHubToken("github_pat_example-token"), "github_pat_example-token");
  assert.throws(() => validateGitHubToken("token with spaces"), /unsupported/);

  const issue = issueDocument({
    number: 12,
    title: "Synthetic issue",
    state: "open",
    labels: [{ name: "bug" }],
    html_url: "https://github.com/makr-code/ThemisDB/issues/12",
    updated_at: "2026-01-01T00:00:00Z",
    created_at: "2025-01-01T00:00:00Z",
    pull_request: undefined,
    body: "never-store"
  });
  assert.ok(issue);
  assert.equal("body" in issue, false);
  assert.equal("author" in issue, false);
  assert.deepEqual(issue.labels, ["bug"]);
  assert.equal(issueDocument({ pull_request: {} }), null);

  const pr = pullRequestDocument({
    number: 22,
    title: "Synthetic PR",
    state: "closed",
    merged_at: "2026-01-02T00:00:00Z",
    base: { ref: "develop" },
    html_url: "https://github.com/makr-code/ThemisDB/pull/22",
    updated_at: "2026-01-02T00:00:00Z",
    created_at: "2026-01-01T00:00:00Z",
    merge_commit_sha: "a".repeat(40),
    body: "Fixes #12 and #13.\nFixes other/repo#99.\nCloses https://github.com/makr-code/ThemisDB/issues/14."
  }, "makr-code/ThemisDB");
  assert.equal("body" in pr, false);
  assert.deepEqual(pr.fixes, ["issue:12", "issue:13", "issue:14"]);
  assert.deepEqual(pr.files, []);
  assert.equal(pr.files_complete, false);
});

test("bootstrap initializes indexes, imports full pagination and records final readiness", async () => {
  const target = new FakeTarget();
  const requests: string[] = [];
  const fetchImpl = (async (input: string | URL | Request, init?: RequestInit) => {
    const url = new URL(String(input));
    requests.push(url.pathname + url.search);
    assert.equal(init?.redirect, "manual");
    assert.equal(init?.credentials, "omit");
    assert.equal(init?.headers && (init.headers as Record<string, string>).Authorization, undefined);
    if (url.pathname.endsWith("/issues")) {
      return Response.json([{
        number: 1, title: "Issue", state: "open", labels: [],
        html_url: "https://github.com/example/project/issues/1",
        created_at: "2026-01-01T00:00:00Z", updated_at: "2026-01-01T00:00:00Z"
      }]);
    }
    if (url.pathname.endsWith("/pulls")) {
      return Response.json([{
        number: 2, title: "PR", state: "closed", merged_at: null,
        base: { ref: "develop" },
        html_url: "https://github.com/example/project/pull/2",
        created_at: "2026-01-01T00:00:00Z", updated_at: "2026-01-02T00:00:00Z",
        merge_commit_sha: null, body: ""
      }]);
    }
    return new Response("{}", { status: 404 });
  }) as typeof fetch;

  const evidence = await bootstrapDevDb({
    target,
    repository: "example/project",
    fetchImpl,
    now: () => new Date(COMPLETED_AT)
  });

  assert.equal(target.indexCalls, 1);
  assert.equal(requests.filter(value => value.includes("/issues")).length, 1);
  assert.equal(requests.filter(value => value.includes("/pulls")).length, 1);
  assert.deepEqual(evidence, {
    repository: "example/project",
    database_schema_version: 1,
    issue_count: 1,
    pr_count: 1,
    completed_at: COMPLETED_AT
  });
  assert.equal(target.manifest?.status, "complete");
  assert.equal(target.manifest?.phase, "complete");
  assert.equal(target.stored.has("issues:1"), true);
  assert.equal(target.stored.has("prs:2"), true);
});

test("bootstrap resumes from a durable page checkpoint without recreating indexes", async () => {
  const target = new FakeTarget();
  target.manifest = {
    format: "themisdb-github-bootstrap-v1",
    schema_version: 1,
    status: "in_progress",
    repository: "example/project",
    indexes_ready: true,
    phase: "issues",
    next_page: 2,
    started_at: "2026-12-16T06:00:00.000Z",
    updated_at: "2026-12-16T06:30:00.000Z"
  };
  target.stored.set("issues:1", { number: 1 });
  const pages: number[] = [];
  const fetchImpl = (async (input: string | URL | Request) => {
    const url = new URL(String(input));
    pages.push(Number(url.searchParams.get("page")));
    if (url.pathname.endsWith("/issues")) {
      return Response.json([{
        number: 2, title: "Resumed", state: "closed", labels: [],
        html_url: "https://github.com/example/project/issues/2",
        created_at: "2026-01-01T00:00:00Z", updated_at: "2026-01-02T00:00:00Z"
      }]);
    }
    return Response.json([]);
  }) as typeof fetch;

  const evidence = await bootstrapDevDb({
    target, repository: "example/project", fetchImpl,
    now: () => new Date(COMPLETED_AT)
  });
  assert.equal(target.indexCalls, 0);
  assert.deepEqual(pages, [2, 1]);
  assert.equal(evidence.issue_count, 2);
  assert.equal(evidence.pr_count, 0);
});

test("bootstrap accepts bounded GitHub PR pages above the previous 2 MiB limit", async () => {
  const target = new FakeTarget();
  const fetchImpl = (async (input: string | URL | Request) => {
    const url = new URL(String(input));
    return Response.json(url.pathname.endsWith("/issues") ? [] : [{
      number: 3,
      title: "Large transient body",
      state: "open",
      merged_at: null,
      base: { ref: "develop" },
      html_url: "https://github.com/example/project/pull/3",
      created_at: "2026-01-01T00:00:00Z",
      updated_at: "2026-01-02T00:00:00Z",
      merge_commit_sha: null,
      body: "x".repeat(3_000_000)
    }]);
  }) as typeof fetch;
  const evidence = await bootstrapDevDb({
    target, repository: "example/project", fetchImpl
  });
  assert.equal(evidence.pr_count, 1);
  assert.equal("body" in target.stored.get("prs:3")!, false);
});

test("bootstrap retries an idempotent partial write and leaves cancellation resumable", async () => {
  const target = new FakeTarget();
  target.failWrites = 1;
  const fetchImpl = (async (input: string | URL | Request) => {
    const url = new URL(String(input));
    return url.pathname.endsWith("/issues")
      ? Response.json([{
          number: 7, title: "Retry", state: "open", labels: [],
          html_url: "https://github.com/example/project/issues/7",
          created_at: "2026-01-01T00:00:00Z", updated_at: "2026-01-01T00:00:00Z"
        }])
      : Response.json([]);
  }) as typeof fetch;
  await bootstrapDevDb({ target, repository: "example/project", fetchImpl });
  assert.equal(target.writeAttempts, 2);
  assert.equal(target.stored.size, 1);
  assert.equal(target.manifest?.status, "complete");

  const cancelledTarget = new FakeTarget();
  const controller = new AbortController();
  await assert.rejects(bootstrapDevDb({
    target: cancelledTarget,
    repository: "example/project",
    signal: controller.signal,
    fetchImpl: (async () => {
      controller.abort();
      throw new DOMException("cancelled", "AbortError");
    }) as typeof fetch
  }), error => error instanceof DOMException && error.name === "AbortError");
  assert.equal(cancelledTarget.manifest?.status, "in_progress");
  assert.equal(cancelledTarget.manifest?.indexes_ready, true);
  assert.equal(cancelledTarget.stored.size, 0);
});

test("bootstrap rejects repository mismatch and stale completed evidence", async () => {
  const target = new FakeTarget();
  target.manifest = {
    format: "themisdb-github-bootstrap-v1",
    schema_version: 1,
    status: "complete",
    repository: "other/project",
    indexes_ready: true,
    phase: "complete",
    next_page: 1,
    started_at: "2026-12-16T06:00:00.000Z",
    updated_at: COMPLETED_AT,
    completed_at: COMPLETED_AT,
    issue_count: 1,
    pr_count: 1
  };
  await assert.rejects(
    bootstrapDevDb({ target, repository: "example/project" }),
    /already initialized/
  );

  target.manifest.repository = "example/project";
  await assert.rejects(
    bootstrapDevDb({ target, repository: "example/project" }),
    /no longer matches/
  );
});
