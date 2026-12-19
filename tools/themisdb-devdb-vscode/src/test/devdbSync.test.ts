import assert from "node:assert/strict";
import { test } from "node:test";
import { syncDevDb, type SyncTarget } from "../devdbSync";

const BOOTSTRAP_START = "2026-12-16T06:00:00.000Z";
const COMPLETED_AT = "2026-12-16T08:00:00.000Z";

class FakeSyncTarget implements SyncTarget {
  bootstrap: Record<string, unknown> = {
    format: "themisdb-github-bootstrap-v1",
    schema_version: 1,
    status: "complete",
    repository: "example/project",
    indexes_ready: true,
    phase: "complete",
    next_page: 1,
    started_at: BOOTSTRAP_START,
    updated_at: COMPLETED_AT,
    completed_at: COMPLETED_AT,
    issue_count: 1,
    pr_count: 1
  };
  sync: Record<string, unknown> | null = null;
  readonly writes = new Map<string, Record<string, unknown>>();
  readonly snapshots = new Map<string, Record<string, unknown>>();
  readonly manifestWrites: Array<Record<string, unknown>> = [];

  async ensureDevdbTraceabilityIndexes(): Promise<void> {}
  async verifyDevdbTraceabilityIndexes(): Promise<void> {}
  async readBootstrapManifest(): Promise<Record<string, unknown>> {
    return { ...this.bootstrap };
  }
  async readSyncManifest(): Promise<Record<string, unknown> | null> {
    return this.sync ? { ...this.sync } : null;
  }
  async writeSyncManifest(manifest: Record<string, unknown>): Promise<void> {
    this.sync = { ...manifest };
    this.manifestWrites.push({ ...manifest });
  }
  async writeBootstrapEntities(
    table: "issues" | "prs",
    records: Array<Record<string, unknown>>
  ): Promise<void> {
    for (const record of records) this.writes.set(`${table}:${record.number}`, record);
  }
  async writeBootstrapManifest(): Promise<void> {}
  async writePrSnapshots(records: Array<Record<string, unknown>>): Promise<void> {
    for (const record of records) this.snapshots.set(record.id as string, record);
  }
  async countBootstrapEntities(table: "issues" | "prs"): Promise<number> {
    return table === "issues" ? 1 : 1;
  }
}

test("incremental sync writes only records newer than the bootstrap watermark", async () => {
  const target = new FakeSyncTarget();
  const pages: string[] = [];
  const fetchImpl = (async (input: string | URL | Request, init?: RequestInit) => {
    const url = new URL(String(input));
    pages.push(`${url.pathname}?${url.search}`);
    assert.equal(init?.redirect, "manual");
    if (url.pathname.endsWith("/issues")) {
      return Response.json([
        {
          number: 2,
          title: "Updated",
          state: "open",
          labels: [],
          html_url: "https://github.com/example/project/issues/2",
          created_at: "2026-12-15T00:00:00Z",
          updated_at: "2026-12-16T09:00:00Z"
        },
        {
          number: 1,
          title: "Old",
          state: "open",
          labels: [],
          html_url: "https://github.com/example/project/issues/1",
          created_at: "2026-12-15T00:00:00Z",
          updated_at: "2026-12-16T05:00:00Z"
        }
      ]);
    }
    const pull = {
      number: 3,
      title: "Updated PR",
      state: "closed",
      merged_at: "2026-12-16T08:30:00Z",
      base: { ref: "develop", sha: "b".repeat(40) },
      head: { sha: "a".repeat(40) },
      changed_files: 1,
      commits: 1,
      html_url: "https://github.com/example/project/pull/3",
      created_at: "2026-12-15T00:00:00Z",
      updated_at: "2026-12-16T08:30:00Z",
      merge_commit_sha: null,
      body: "Fixes #2"
    };
    if (/\/pulls$/.test(url.pathname)) return Response.json([pull]);
    if (url.pathname.endsWith("/pulls/3/files")) {
      return Response.json([{ filename: "src/example.ts", status: "modified" }]);
    }
    if (url.pathname.endsWith("/pulls/3/commits")) {
      return Response.json([{ sha: "a".repeat(40) }]);
    }
    if (url.pathname.endsWith("/pulls/3")) return Response.json(pull);
    throw new Error(`Unexpected URL: ${url}`);
  }) as typeof fetch;

  const result = await syncDevDb({
    target,
    repository: "example/project",
    fetchImpl,
    now: () => new Date("2026-12-16T09:30:00.000Z")
  });

  assert.equal(result.issues_updated, 1);
  assert.equal(result.prs_updated, 1);
  assert.equal(result.pr_snapshots_updated, 1);
  assert.equal(target.writes.has("issues:2"), true);
  assert.equal(target.writes.has("issues:1"), false);
  assert.equal(target.writes.has("prs:3"), true);
  assert.equal(target.snapshots.get("pr_file_set:3")?.files_complete, true);
  assert.equal(target.snapshots.get("pr_commit_set:3")?.commits_complete, true);
  assert.equal(target.sync?.status, "complete");
  assert.equal(target.sync?.watermark, BOOTSTRAP_START);
  assert.equal(pages.filter(page => /\/(?:issues|pulls)\?/.test(page)).length, 2);
  assert.ok(pages
    .filter(page => /\/(?:issues|pulls)\?/.test(page))
    .every(page => page.includes("sort=updated") && page.includes("direction=desc")));
});

test("incremental sync resumes a durable phase and page checkpoint", async () => {
  const target = new FakeSyncTarget();
  target.sync = {
    format: "themisdb-github-sync-v1",
    schema_version: 1,
    status: "in_progress",
    repository: "example/project",
    phase: "prs",
    page: 3,
    watermark: BOOTSTRAP_START,
    started_at: "2026-12-16T09:00:00.000Z",
    updated_at: "2026-12-16T09:05:00.000Z",
    issues_updated: 5,
    prs_updated: 2
  };
  const pages: number[] = [];
  const result = await syncDevDb({
    target,
    repository: "example/project",
    fetchImpl: (async (input: string | URL | Request) => {
      const url = new URL(String(input));
      pages.push(Number(url.searchParams.get("page")));
      return Response.json([]);
    }) as typeof fetch,
    now: () => new Date("2026-12-16T09:30:00.000Z")
  });

  assert.deepEqual(pages, [3]);
  assert.equal(result.issues_updated, 5);
  assert.equal(result.prs_updated, 2);
  assert.equal(result.pr_snapshots_updated, 0);
  assert.equal(target.sync?.status, "complete");
});

test("incremental sync records explicitly incomplete limit-bounded PR snapshots", async () => {
  const target = new FakeSyncTarget();
  const snapshotCalls: string[] = [];
  const pull = {
    number: 4,
    title: "Large PR",
    state: "open",
    merged_at: null,
    base: { ref: "develop", sha: "d".repeat(40) },
    head: { sha: "c".repeat(40) },
    changed_files: 3_000,
    commits: 251,
    html_url: "https://github.com/example/project/pull/4",
    created_at: "2026-12-15T00:00:00Z",
    updated_at: "2026-12-16T09:00:00Z",
    merge_commit_sha: null,
    body: ""
  };
  const fetchImpl = (async (input: string | URL | Request) => {
    const url = new URL(String(input));
    snapshotCalls.push(url.pathname);
    if (url.pathname.endsWith("/issues")) return Response.json([]);
    if (/\/pulls$/.test(url.pathname)) return Response.json([pull]);
    if (url.pathname.endsWith("/pulls/4")) return Response.json(pull);
    throw new Error(`Limit case must not fetch ${url}`);
  }) as typeof fetch;

  const result = await syncDevDb({
    target,
    repository: "example/project",
    fetchImpl,
    now: () => new Date("2026-12-16T09:30:00.000Z")
  });

  assert.equal(result.pr_snapshots_updated, 1);
  assert.equal(snapshotCalls.some(path => path.endsWith("/files") || path.endsWith("/commits")), false);
  assert.equal(target.snapshots.get("pr_file_set:4")?.files_complete, false);
  assert.equal(target.snapshots.get("pr_commit_set:4")?.commits_complete, false);
});

test("incremental sync overlaps from the previous sync start watermark", async () => {
  const target = new FakeSyncTarget();
  target.sync = {
    format: "themisdb-github-sync-v1",
    schema_version: 1,
    status: "complete",
    repository: "example/project",
    phase: "prs",
    page: 1,
    watermark: "2026-12-16T07:00:00.000Z",
    started_at: "2026-12-16T08:00:00.000Z",
    updated_at: "2026-12-16T08:30:00.000Z",
    completed_at: "2026-12-16T08:30:00.000Z",
    issues_updated: 1,
    prs_updated: 1
  };
  await syncDevDb({
    target,
    repository: "example/project",
    fetchImpl: async () => Response.json([]),
    now: () => new Date("2026-12-16T09:30:00.000Z")
  });
  assert.equal(target.manifestWrites[0].watermark, "2026-12-16T08:00:00.000Z");
});

test("incremental sync rejects a different repository and malformed bootstrap", async () => {
  const target = new FakeSyncTarget();
  await assert.rejects(
    syncDevDb({ target, repository: "other/project", fetchImpl: async () => Response.json([]) }),
    /completed bootstrap/
  );

  target.bootstrap.status = "in_progress";
  await assert.rejects(
    syncDevDb({ target, repository: "example/project", fetchImpl: async () => Response.json([]) }),
    /completed bootstrap/
  );
});
