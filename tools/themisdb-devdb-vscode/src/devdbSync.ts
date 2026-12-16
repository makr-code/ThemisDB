import { DevDbError } from "./devdbClient";
import {
  issueDocument, pullRequestDocument, validateGitHubToken, validateRepository,
  type BootstrapTarget
} from "./devdbBootstrap";

const GITHUB_API = "https://api.github.com";
const PAGE_SIZE = 100;
const MAX_PAGE = 100_000;
const MAX_RESPONSE_BYTES = 10_000_000;
const MAX_ATTEMPTS = 4;

export interface SyncTarget extends BootstrapTarget {
  readSyncManifest(signal?: AbortSignal): Promise<Record<string, unknown> | null>;
  writeSyncManifest(manifest: Record<string, unknown>, signal?: AbortSignal): Promise<void>;
  writePrSnapshots(
    records: Array<Record<string, unknown>>,
    signal?: AbortSignal
  ): Promise<void>;
}

export interface SyncOptions {
  target: SyncTarget;
  repository: string;
  githubToken?: string;
  signal?: AbortSignal;
  fetchImpl?: typeof fetch;
  now?: () => Date;
  onProgress?: (message: string) => void;
}

export interface SyncResult {
  repository: string;
  issues_updated: number;
  prs_updated: number;
  pr_snapshots_updated: number;
  synced_through: string;
  completed_at: string;
}

interface SyncManifest {
  format: "themisdb-github-sync-v1";
  schema_version: 1;
  status: "in_progress" | "complete";
  repository: string;
  phase: "issues" | "prs";
  page: number;
  watermark: string;
  started_at: string;
  updated_at: string;
  issues_updated: number;
  prs_updated: number;
  completed_at?: string;
}

export async function syncDevDb(options: SyncOptions): Promise<SyncResult> {
  const repository = validateRepository(options.repository);
  const token = validateGitHubToken(options.githubToken ?? "");
  const target = options.target;
  const fetchImpl = options.fetchImpl ?? fetch;
  const now = options.now ?? (() => new Date());

  throwIfAborted(options.signal);
  const bootstrap = await target.readBootstrapManifest(options.signal);
  if (!bootstrap ||
      bootstrap.status !== "complete" ||
      bootstrap.repository !== repository ||
      typeof bootstrap.started_at !== "string") {
    throw new DevDbError(
      "DevDB must have a completed bootstrap for this exact repository before incremental sync.",
      undefined,
      "invalid"
    );
  }

  const stored = parseSyncManifest(
    await target.readSyncManifest(options.signal),
    repository
  );
  let manifest = stored;
  let prSnapshotsUpdated = 0;
  if (!manifest || manifest.status === "complete") {
    manifest = {
      format: "themisdb-github-sync-v1",
      schema_version: 1,
      status: "in_progress",
      repository,
      phase: "issues",
      page: 1,
      watermark: manifest?.started_at ?? latestCompletedWatermark(bootstrap),
      started_at: now().toISOString(),
      updated_at: now().toISOString(),
      issues_updated: 0,
      prs_updated: 0
    };
    await retryWrite(() => target.writeSyncManifest({ ...manifest! }, options.signal), options.signal);
  }

  while (manifest.status === "in_progress") {
    throwIfAborted(options.signal);
    options.onProgress?.(
      `Syncing ${manifest.phase} after ${manifest.watermark}, page ${manifest.page}`
    );
    const raw = await fetchUpdatedPage(
      fetchImpl, repository, manifest.phase, manifest.page, token, options.signal
    );
    const updated: Array<Record<string, unknown>> = [];
    const updatedRaw: Array<Record<string, unknown>> = [];
    let reachedWatermark = raw.length === 0;
    for (const value of raw) {
      const record = requireRecord(value);
      const updatedAt = record.updated_at;
      if (typeof updatedAt !== "string" || !Number.isFinite(Date.parse(updatedAt))) {
        throw new DevDbError("GitHub returned an invalid updated_at value.", undefined, "invalid");
      }
      if (Date.parse(updatedAt) < Date.parse(manifest.watermark)) {
        reachedWatermark = true;
        break;
      }
      const document = manifest.phase === "issues"
        ? issueDocument(value)
        : pullRequestDocument(value, repository);
      if (document) {
        updated.push(document);
        updatedRaw.push(record);
      }
    }

    if (updated.length > 0) {
      if (manifest.phase === "prs") {
        const snapshots = await hydrateUpdatedPullRequestSnapshots(
          fetchImpl,
          repository,
          updatedRaw,
          token,
          options.signal,
          message => options.onProgress?.(message)
        );
        for (const batch of chunks(snapshots, 100)) {
          await retryWrite(
            () => target.writePrSnapshots(batch, options.signal),
            options.signal
          );
        }
        prSnapshotsUpdated += snapshots.length / 2;
      }
      const batches = chunks(updated, PAGE_SIZE);
      for (const batch of batches) {
        await retryWrite(
          () => target.writeBootstrapEntities(manifest!.phase, batch, options.signal),
          options.signal
        );
      }
      if (manifest.phase === "issues") {
        manifest.issues_updated += updated.length;
      } else {
        manifest.prs_updated += updated.length;
      }
    }

    if (!reachedWatermark && raw.length === PAGE_SIZE) {
      manifest.page++;
    } else if (manifest.phase === "issues") {
      manifest.phase = "prs";
      manifest.page = 1;
    } else {
      manifest.status = "complete";
      manifest.completed_at = now().toISOString();
      manifest.updated_at = manifest.completed_at;
    }
    manifest.updated_at = now().toISOString();
    await retryWrite(() => target.writeSyncManifest({ ...manifest! }, options.signal), options.signal);
  }

  return {
    repository,
    issues_updated: manifest.issues_updated,
    prs_updated: manifest.prs_updated,
    pr_snapshots_updated: prSnapshotsUpdated,
    synced_through: manifest.started_at,
    completed_at: manifest.completed_at!
  };
}

async function hydrateUpdatedPullRequestSnapshots(
  fetchImpl: typeof fetch,
  repository: string,
  raw: unknown[],
  token: string | undefined,
  signal: AbortSignal | undefined,
  onProgress: (message: string) => void
): Promise<Array<Record<string, unknown>>> {
  const snapshots: Array<Record<string, unknown>> = [];
  for (const value of raw) {
    const record = requireRecord(value);
    if (typeof record.number !== "number") continue;
    const updatedAt = record.updated_at;
    if (typeof updatedAt !== "string" || !Number.isFinite(Date.parse(updatedAt))) {
      throw new DevDbError("GitHub PR snapshot metadata is invalid.", undefined, "invalid");
    }
    onProgress(`Refreshing PR #${record.number} file and commit snapshots`);
    snapshots.push(...await hydratePullRequestSnapshot(
      fetchImpl, repository, record, token, signal
    ));
  }
  return snapshots;
}

async function hydratePullRequestSnapshot(
  fetchImpl: typeof fetch,
  repository: string,
  listed: Record<string, unknown>,
  token: string | undefined,
  signal: AbortSignal | undefined
): Promise<[Record<string, unknown>, Record<string, unknown>]> {
  if (!Number.isSafeInteger(listed.number) || (listed.number as number) < 1) {
    throw new DevDbError("GitHub PR list number is invalid.", undefined, "invalid");
  }
  const number = listed.number as number;
  const initial = requireRecord(await fetchGitHubJson(
    fetchImpl,
    `${repository}/pulls/${number}`,
    token,
    signal
  ));
  const before = pullRequestSnapshotIdentity(initial);
  let fileSet: Record<string, unknown>;
  if (before.changed_files >= 3_000) {
    fileSet = {
      id: `pr_file_set:${before.number}`,
      repository,
      pr: `pr:${before.number}`,
      number: before.number,
      head_sha: before.head_sha,
      base_sha: before.base_sha,
      file_count: 0,
      changed_path_count: 0,
      files: [],
      files_complete: false
    };
  } else {
    const rows = await fetchAllGitHubRows(
      fetchImpl,
      repository,
      `pulls/${before.number}/files`,
      token,
      signal
    );
    const files: Array<Record<string, string>> = [];
    const paths = new Map<string, Set<string>>();
    for (const value of rows) {
      const row = requireRecord(value);
      if (typeof row.filename !== "string" || row.filename.length === 0 ||
          typeof row.status !== "string" || row.status.length === 0 ||
          (row.previous_filename !== undefined &&
           (typeof row.previous_filename !== "string" || row.previous_filename.length === 0))) {
        throw new DevDbError(`PR #${before.number} file snapshot is invalid.`, undefined, "invalid");
      }
      const item: Record<string, string> = {
        path: row.filename,
        status: row.status
      };
      if (typeof row.previous_filename === "string") {
        item.previous_path = row.previous_filename;
      }
      const statuses = paths.get(row.filename) ?? new Set<string>();
      const combined = new Set([...statuses, row.status]);
      if ((statuses.size > 0 &&
           (statuses.has(row.status) ||
            combined.size !== 2 ||
            !combined.has("added") ||
            !combined.has("removed"))) ||
          (row.status === "renamed" && typeof row.previous_filename !== "string")) {
        throw new DevDbError(
          `PR #${before.number} file snapshot contains duplicate or invalid paths.`,
          undefined,
          "invalid"
        );
      }
      statuses.add(row.status);
      paths.set(row.filename, statuses);
      files.push(item);
    }
    if (paths.size !== before.changed_files) {
      throw new DevDbError(
        `PR #${before.number} file snapshot is incomplete or changing.`,
        undefined,
        "invalid"
      );
    }
    fileSet = {
      id: `pr_file_set:${before.number}`,
      repository,
      pr: `pr:${before.number}`,
      number: before.number,
      head_sha: before.head_sha,
      base_sha: before.base_sha,
      file_count: files.length,
      changed_path_count: paths.size,
      files,
      files_complete: true
    };
  }

  let commitSet: Record<string, unknown>;
  if (before.commit_count > 250) {
    commitSet = {
      id: `pr_commit_set:${before.number}`,
      repository,
      pr: `pr:${before.number}`,
      number: before.number,
      head_sha: before.head_sha,
      base_sha: before.base_sha,
      commit_count: 0,
      commits: [],
      commits_complete: false
    };
  } else {
    const rows = await fetchAllGitHubRows(
      fetchImpl,
      repository,
      `pulls/${before.number}/commits`,
      token,
      signal
    );
    const commits = rows.map(value => {
      const sha = requireRecord(value).sha;
      if (typeof sha !== "string" || !/^[0-9a-f]{40}$/.test(sha)) {
        throw new DevDbError(`PR #${before.number} commit snapshot is invalid.`, undefined, "invalid");
      }
      return sha;
    });
    if (new Set(commits).size !== commits.length || commits.length !== before.commit_count) {
      throw new DevDbError(
        `PR #${before.number} commit snapshot is incomplete or changing.`,
        undefined,
        "invalid"
      );
    }
    commitSet = {
      id: `pr_commit_set:${before.number}`,
      repository,
      pr: `pr:${before.number}`,
      number: before.number,
      head_sha: before.head_sha,
      base_sha: before.base_sha,
      commit_count: commits.length,
      commits,
      commits_complete: true
    };
  }

  const afterRows = requireRecord(await fetchGitHubJson(
    fetchImpl,
    `${repository}/pulls/${before.number}`,
    token,
    signal
  ));
  const after = pullRequestSnapshotIdentity(afterRows);
  if (JSON.stringify(before) !== JSON.stringify(after)) {
    throw new DevDbError(
      `PR #${before.number} changed while snapshots were being read; retry the sync.`,
      undefined,
      "invalid"
    );
  }
  return [fileSet, commitSet];
}

function pullRequestSnapshotIdentity(value: Record<string, unknown>): {
  number: number;
  head_sha: string;
  base_sha: string;
  changed_files: number;
  commit_count: number;
} {
  const head = requireRecord(value.head);
  const base = requireRecord(value.base);
  if (!Number.isSafeInteger(value.number) || (value.number as number) < 1 ||
      typeof head.sha !== "string" || !/^[0-9a-f]{40}$/.test(head.sha) ||
      typeof base.sha !== "string" || !/^[0-9a-f]{40}$/.test(base.sha) ||
      !Number.isSafeInteger(value.changed_files) || (value.changed_files as number) < 0 ||
      !Number.isSafeInteger(value.commits) || (value.commits as number) < 0) {
    throw new DevDbError("GitHub PR snapshot identity is invalid.", undefined, "invalid");
  }
  return {
    number: value.number as number,
    head_sha: head.sha,
    base_sha: base.sha,
    changed_files: value.changed_files as number,
    commit_count: value.commits as number
  };
}

async function fetchAllGitHubRows(
  fetchImpl: typeof fetch,
  repository: string,
  resource: string,
  token: string | undefined,
  signal: AbortSignal | undefined
): Promise<unknown[]> {
  const rows: unknown[] = [];
  let page = 1;
  while (page <= 31) {
    const path = `${repository}/${resource}?per_page=${PAGE_SIZE}&page=${page}`;
    const parsed = await fetchGitHubJson(fetchImpl, path, token, signal);
    if (!Array.isArray(parsed) || parsed.length > PAGE_SIZE) {
      throw new DevDbError("GitHub PR snapshot page is invalid.", undefined, "invalid");
    }
    rows.push(...parsed);
    if (parsed.length < PAGE_SIZE) return rows;
    page++;
  }
  throw new DevDbError("GitHub PR snapshot pagination exceeded the bounded limit.");
}

async function fetchGitHubJson(
  fetchImpl: typeof fetch,
  repositoryAndPath: string,
  token: string | undefined,
  signal: AbortSignal | undefined
): Promise<unknown> {
  const url = new URL(`${GITHUB_API}/repos/${repositoryAndPath}`);
  const headers: Record<string, string> = {
    Accept: "application/vnd.github+json",
    "User-Agent": "ThemisDB-DevDB-VSCode-Sync",
    "X-GitHub-Api-Version": "2022-11-28"
  };
  if (token) headers.Authorization = `Bearer ${token}`;
  for (let attempt = 0; attempt < MAX_ATTEMPTS; attempt++) {
    throwIfAborted(signal);
    let response: Response;
    try {
      response = await fetchImpl(url, {
        headers,
        credentials: "omit",
        redirect: "manual",
        signal: signal
          ? AbortSignal.any([signal, AbortSignal.timeout(30_000)])
          : AbortSignal.timeout(30_000)
      });
    } catch (error) {
      if (signal?.aborted) throw error;
      if (attempt === MAX_ATTEMPTS - 1) {
        throw new DevDbError("GitHub PR snapshot request failed or timed out.");
      }
      await delay(1_200 * 2 ** attempt, signal);
      continue;
    }
    if (response.status === 429 || response.status >= 500) {
      void response.body?.cancel().catch(() => undefined);
      if (attempt === MAX_ATTEMPTS - 1) {
        throw new DevDbError(
          `GitHub PR snapshot refresh failed with HTTP ${response.status}.`,
          response.status
        );
      }
      await delay(1_200 * 2 ** attempt, signal);
      continue;
    }
    if (!response.ok || (response.status >= 300 && response.status < 400)) {
      void response.body?.cancel().catch(() => undefined);
      throw new DevDbError(
        `GitHub PR snapshot refresh failed with HTTP ${response.status}.`,
        response.status
      );
    }
    try {
      return JSON.parse(await boundedBody(response)) as unknown;
    } catch (error) {
      if (error instanceof DevDbError) throw error;
      throw new DevDbError("GitHub PR snapshot returned invalid JSON.", undefined, "invalid");
    }
  }
  throw new DevDbError("GitHub PR snapshot retries exhausted.");
}

function latestCompletedWatermark(
  bootstrap: Record<string, unknown>
): string {
  const syncCompleted = bootstrap.sync_completed_at;
  const bootstrapStarted = bootstrap.started_at;
  const candidate = typeof syncCompleted === "string" ? syncCompleted
    : bootstrapStarted;
  if (typeof candidate !== "string" || !Number.isFinite(Date.parse(candidate))) {
    throw new DevDbError("DevDB bootstrap watermark is invalid.", undefined, "invalid");
  }
  return candidate;
}

function parseSyncManifest(
  value: Record<string, unknown> | null,
  repository: string
): SyncManifest | null {
  if (value === null) return null;
  if (value.format !== "themisdb-github-sync-v1" ||
      value.schema_version !== 1 ||
      (value.status !== "in_progress" && value.status !== "complete") ||
      value.repository !== repository ||
      (value.phase !== "issues" && value.phase !== "prs") ||
      !Number.isSafeInteger(value.page) || (value.page as number) < 1 ||
      (value.page as number) > MAX_PAGE ||
      typeof value.watermark !== "string" || !Number.isFinite(Date.parse(value.watermark)) ||
      typeof value.started_at !== "string" || !Number.isFinite(Date.parse(value.started_at)) ||
      typeof value.updated_at !== "string" || !Number.isFinite(Date.parse(value.updated_at)) ||
      !Number.isSafeInteger(value.issues_updated) || (value.issues_updated as number) < 0 ||
      !Number.isSafeInteger(value.prs_updated) || (value.prs_updated as number) < 0) {
    throw new DevDbError("DevDB sync manifest is invalid or from an unsupported version.", undefined, "invalid");
  }
  if (value.status === "complete") {
    if (typeof value.completed_at !== "string" ||
        !Number.isFinite(Date.parse(value.completed_at))) {
      throw new DevDbError("Completed DevDB sync manifest is invalid.", undefined, "invalid");
    }
    return value as unknown as SyncManifest;
  }
  return value as unknown as SyncManifest;
}

async function fetchUpdatedPage(
  fetchImpl: typeof fetch,
  repository: string,
  phase: "issues" | "prs",
  page: number,
  token: string | undefined,
  signal: AbortSignal | undefined
): Promise<unknown[]> {
  const [owner, name] = repository.split("/", 2);
  const resource = phase === "issues" ? "issues" : "pulls";
  const url = new URL(`${GITHUB_API}/repos/${owner}/${name}/${resource}`);
  url.search = new URLSearchParams({
    state: "all",
    sort: "updated",
    direction: "desc",
    per_page: String(PAGE_SIZE),
    page: String(page)
  }).toString();
  const headers: Record<string, string> = {
    Accept: "application/vnd.github+json",
    "User-Agent": "ThemisDB-DevDB-VSCode-Sync",
    "X-GitHub-Api-Version": "2022-11-28"
  };
  if (token) headers.Authorization = `Bearer ${token}`;

  for (let attempt = 0; attempt < MAX_ATTEMPTS; attempt++) {
    throwIfAborted(signal);
    let response: Response;
    try {
      response = await fetchImpl(url, {
        headers,
        credentials: "omit",
        redirect: "manual",
        signal: signal
          ? AbortSignal.any([signal, AbortSignal.timeout(30_000)])
          : AbortSignal.timeout(30_000)
      });
    } catch (error) {
      if (signal?.aborted) throw error;
      if (attempt === MAX_ATTEMPTS - 1) {
        throw new DevDbError("GitHub incremental sync request failed or timed out.");
      }
      await delay(1_200 * 2 ** attempt, signal);
      continue;
    }
    if (response.status >= 300 && response.status < 400) {
      void response.body?.cancel().catch(() => undefined);
      throw new DevDbError("GitHub incremental sync unexpectedly redirected.", response.status);
    }
    if (response.status === 429 || response.status >= 500) {
      void response.body?.cancel().catch(() => undefined);
      if (attempt === MAX_ATTEMPTS - 1) {
        throw new DevDbError(`GitHub incremental sync failed with HTTP ${response.status}.`, response.status);
      }
      await delay(1_200 * 2 ** attempt, signal);
      continue;
    }
    if (!response.ok) {
      void response.body?.cancel().catch(() => undefined);
      throw new DevDbError(`GitHub incremental sync failed with HTTP ${response.status}.`, response.status);
    }
    const text = await boundedBody(response);
    let parsed: unknown;
    try {
      parsed = JSON.parse(text);
    } catch {
      throw new DevDbError("GitHub incremental sync returned invalid JSON.", undefined, "invalid");
    }
    if (!Array.isArray(parsed)) {
      throw new DevDbError("GitHub incremental sync page is not an array.", undefined, "invalid");
    }
    return parsed;
  }
  throw new DevDbError("GitHub incremental sync exhausted retries.");
}

async function retryWrite(action: () => Promise<void>, signal: AbortSignal | undefined): Promise<void> {
  for (let attempt = 0; attempt < MAX_ATTEMPTS; attempt++) {
    throwIfAborted(signal);
    try {
      await action();
      return;
    } catch (error) {
      if (signal?.aborted) throw error;
      const retryable = error instanceof DevDbError &&
        (error.statusCode === undefined || error.statusCode === 429 || error.statusCode >= 500);
      if (!retryable || attempt === MAX_ATTEMPTS - 1) throw error;
      await delay(500 * 2 ** attempt, signal);
    }
  }
}

async function boundedBody(response: Response): Promise<string> {
  if (!response.body) return "";
  const reader = response.body.getReader();
  const chunks: Uint8Array[] = [];
  let total = 0;
  while (true) {
    const { done, value } = await reader.read();
    if (done) break;
    total += value.byteLength;
    if (total > MAX_RESPONSE_BYTES) {
      await reader.cancel();
      throw new DevDbError("GitHub incremental sync page exceeded 10 MiB.", undefined, "invalid");
    }
    chunks.push(value);
  }
  const joined = new Uint8Array(total);
  let offset = 0;
  for (const chunk of chunks) {
    joined.set(chunk, offset);
    offset += chunk.byteLength;
  }
  return new TextDecoder("utf-8", { fatal: true }).decode(joined);
}

function chunks<T>(values: T[], size: number): T[][] {
  const result: T[][] = [];
  for (let offset = 0; offset < values.length; offset += size) {
    result.push(values.slice(offset, offset + size));
  }
  return result;
}

function requireRecord(value: unknown): Record<string, unknown> {
  if (value === null || typeof value !== "object" || Array.isArray(value)) {
    throw new DevDbError("GitHub incremental sync record is invalid.", undefined, "invalid");
  }
  return value as Record<string, unknown>;
}

function throwIfAborted(signal: AbortSignal | undefined): void {
  if (signal?.aborted) throw new DOMException("Sync cancelled.", "AbortError");
}

async function delay(ms: number, signal: AbortSignal | undefined): Promise<void> {
  throwIfAborted(signal);
  await new Promise<void>((resolve, reject) => {
    const timer = setTimeout(done, ms);
    const onAbort = () => {
      clearTimeout(timer);
      reject(new DOMException("Sync cancelled.", "AbortError"));
    };
    function done(): void {
      signal?.removeEventListener("abort", onAbort);
      resolve();
    }
    signal?.addEventListener("abort", onAbort, { once: true });
  });
}
