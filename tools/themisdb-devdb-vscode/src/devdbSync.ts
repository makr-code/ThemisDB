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
  if (!manifest || manifest.status === "complete") {
    manifest = {
      format: "themisdb-github-sync-v1",
      schema_version: 1,
      status: "in_progress",
      repository,
      phase: "issues",
      page: 1,
      watermark: manifest?.completed_at ?? latestCompletedWatermark(bootstrap),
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
      if (document) updated.push(document);
    }

    if (updated.length > 0) {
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
    synced_through: manifest.started_at,
    completed_at: manifest.completed_at!
  };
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
