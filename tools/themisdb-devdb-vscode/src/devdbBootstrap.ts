import { DevDbError } from "./devdbClient";

const GITHUB_API = "https://api.github.com";
const PAGE_SIZE = 100;
const MAX_PAGE = 100_000;
const MAX_RESPONSE_BYTES = 10_000_000;
const MAX_WRITE_ATTEMPTS = 4;

export interface BootstrapEvidence {
  repository: string;
  database_schema_version: 1;
  issue_count: number;
  pr_count: number;
  completed_at: string;
}

export interface BootstrapTarget {
  ensureDevdbTraceabilityIndexes(signal?: AbortSignal): Promise<void>;
  verifyDevdbTraceabilityIndexes(signal?: AbortSignal): Promise<void>;
  writeBootstrapEntities(
    table: "issues" | "prs",
    records: Array<Record<string, unknown>>,
    signal?: AbortSignal
  ): Promise<void>;
  readBootstrapManifest(signal?: AbortSignal): Promise<Record<string, unknown> | null>;
  writeBootstrapManifest(manifest: Record<string, unknown>, signal?: AbortSignal): Promise<void>;
  countBootstrapEntities(table: "issues" | "prs", signal?: AbortSignal): Promise<number>;
}

export interface BootstrapOptions {
  target: BootstrapTarget;
  repository: string;
  githubToken?: string;
  signal?: AbortSignal;
  fetchImpl?: typeof fetch;
  now?: () => Date;
  onProgress?: (message: string) => void;
}

interface Repository {
  owner: string;
  name: string;
  slug: string;
}

interface BootstrapManifest {
  format: "themisdb-github-bootstrap-v1";
  schema_version: 1;
  status: "in_progress" | "complete";
  repository: string;
  indexes_ready: boolean;
  phase: "issues" | "prs" | "complete";
  next_page: number;
  started_at: string;
  updated_at: string;
  completed_at?: string;
  issue_count?: number;
  pr_count?: number;
}

export function validateRepository(raw: string): string {
  const match = /^([A-Za-z0-9_.-]+)\/([A-Za-z0-9_.-]+)$/.exec(raw.trim());
  if (!match) {
    throw new DevDbError("Repository must use OWNER/REPO format.", undefined, "invalid");
  }
  return `${match[1]}/${match[2]}`.toLowerCase();
}

export function validateGitHubToken(token: string): string | undefined {
  const trimmed = token.trim();
  if (!trimmed) return undefined;
  if (!/^[A-Za-z0-9_.-]{8,256}$/.test(trimmed)) {
    throw new DevDbError("GitHub token contains unsupported characters.", undefined, "invalid");
  }
  return trimmed;
}

export async function bootstrapDevDb(options: BootstrapOptions): Promise<BootstrapEvidence> {
  const repository = parseRepository(options.repository);
  const token = validateGitHubToken(options.githubToken ?? "");
  const fetchImpl = options.fetchImpl ?? fetch;
  const now = options.now ?? (() => new Date());
  const target = options.target;
  throwIfAborted(options.signal);

  const existing = parseManifest(await target.readBootstrapManifest(options.signal));
  if (existing?.status === "complete") {
    if (existing.repository !== repository.slug) {
      throw new DevDbError(
        `This DevDB is already initialized from ${existing.repository}. Use a separate instance for ${repository.slug}.`,
        undefined,
        "invalid"
      );
    }
    return verifyCompleted(target, existing, options.signal);
  }
  if (existing && existing.repository !== repository.slug) {
    throw new DevDbError(
      `This DevDB has an unfinished import for ${existing.repository}. Resume that repository or use a separate instance.`,
      undefined,
      "invalid"
    );
  }

  let manifest: BootstrapManifest = existing ?? {
    format: "themisdb-github-bootstrap-v1",
    schema_version: 1,
    status: "in_progress",
    repository: repository.slug,
    indexes_ready: false,
    phase: "issues",
    next_page: 1,
    started_at: now().toISOString(),
    updated_at: now().toISOString()
  };

  if (!manifest.indexes_ready) {
    options.onProgress?.("Creating required issue and pull-request indexes");
    await target.writeBootstrapManifest({ ...manifest }, options.signal);
    await target.ensureDevdbTraceabilityIndexes(options.signal);
    manifest = touchManifest({ ...manifest, indexes_ready: true }, now);
    await writeManifestWithRetry(target, manifest, options.signal);
  }
  await target.verifyDevdbTraceabilityIndexes(options.signal);

  while (manifest.status === "in_progress") {
    if (manifest.phase === "complete") break;
    const phase = manifest.phase;
    const page = manifest.next_page;
    options.onProgress?.(`Importing ${phase} page ${page}`);
    const raw = await fetchGitHubPage(fetchImpl, repository, phase, page, token, options.signal);
    const records = phase === "issues"
      ? raw.flatMap(record => {
          const issue = issueDocument(record);
          return issue ? [issue] : [];
        })
      : raw.map(record => pullRequestDocument(record, repository.slug));

    if (records.length > 0) {
      await writeBatchWithRetry(target, phase, records, options.signal);
    }

    if (raw.length === PAGE_SIZE) {
      manifest = touchManifest({ ...manifest, next_page: page + 1 }, now);
    } else if (phase === "issues") {
      manifest = touchManifest({ ...manifest, phase: "prs", next_page: 1 }, now);
    } else {
      manifest = touchManifest({ ...manifest, phase: "complete", next_page: 1 }, now);
    }
    await writeManifestWithRetry(target, manifest, options.signal);
  }

  const [issueCount, prCount] = await Promise.all([
    target.countBootstrapEntities("issues", options.signal),
    target.countBootstrapEntities("prs", options.signal)
  ]);
  await target.verifyDevdbTraceabilityIndexes(options.signal);
  const completedAt = now().toISOString();
  const complete: BootstrapManifest = {
    ...manifest,
    status: "complete",
    phase: "complete",
    next_page: 1,
    completed_at: completedAt,
    updated_at: completedAt,
    issue_count: issueCount,
    pr_count: prCount
  };
  await writeManifestWithRetry(target, complete, options.signal);
  return evidenceFromManifest(complete);
}

export function issueDocument(value: unknown): Record<string, unknown> | null {
  const record = requireRecord(value, "GitHub issue");
  if (record.pull_request !== undefined) return null;
  const number = positiveNumber(record.number, "issue number");
  return {
    id: `issue:${number}`,
    number,
    title: boundedString(record.title, "issue title", 4_096),
    state: githubState(record.state, "issue state"),
    labels: labelNames(record.labels),
    url: boundedString(record.html_url, "issue URL", 4_096),
    updated_at: boundedString(record.updated_at, "issue updated_at", 64),
    created_at: boundedString(record.created_at, "issue created_at", 64)
  };
}

export function pullRequestDocument(
  value: unknown,
  repositoryValue: string
): Record<string, unknown> {
  const repository = parseRepository(repositoryValue);
  const record = requireRecord(value, "GitHub pull request");
  const number = positiveNumber(record.number, "pull request number");
  const base = requireRecord(record.base, "pull request base");
  const body = typeof record.body === "string" ? record.body : "";
  if (record.merged_at !== null && typeof record.merged_at !== "string") {
    throw new DevDbError("GitHub returned an invalid pull request merged_at value.", undefined, "invalid");
  }
  return {
    id: `pr:${number}`,
    number,
    title: boundedString(record.title, "pull request title", 4_096),
    state: githubState(record.state, "pull request state"),
    merged: record.merged_at !== null,
    base: boundedString(base.ref, "pull request base branch", 512),
    url: boundedString(record.html_url, "pull request URL", 4_096),
    updated_at: boundedString(record.updated_at, "pull request updated_at", 64),
    created_at: boundedString(record.created_at, "pull request created_at", 64),
    merge_commit_sha: record.merge_commit_sha === null
      ? null
      : boundedString(record.merge_commit_sha, "pull request merge commit", 128),
    fixes: closingIssueNumbers(body, repository).map(issue => `issue:${issue}`),
    files: [],
    files_complete: false,
    repository: repository.slug
  };
}

function parseRepository(raw: string): Repository {
  const slug = validateRepository(raw);
  const [owner, name] = slug.split("/", 2);
  return { owner, name, slug };
}

async function fetchGitHubPage(
  fetchImpl: typeof fetch,
  repository: Repository,
  phase: "issues" | "prs",
  page: number,
  token: string | undefined,
  signal: AbortSignal | undefined
): Promise<unknown[]> {
  if (!Number.isSafeInteger(page) || page < 1 || page > MAX_PAGE) {
    throw new DevDbError("GitHub page checkpoint is invalid.", undefined, "invalid");
  }
  const resource = phase === "issues" ? "issues" : "pulls";
  const url = new URL(`${GITHUB_API}/repos/${repository.owner}/${repository.name}/${resource}`);
  url.search = new URLSearchParams({
    state: "all",
    sort: "created",
    direction: "asc",
    per_page: String(PAGE_SIZE),
    page: String(page)
  }).toString();
  for (let attempt = 0; attempt < MAX_WRITE_ATTEMPTS; attempt++) {
    throwIfAborted(signal);
    const headers: Record<string, string> = {
      Accept: "application/vnd.github+json",
      "User-Agent": "ThemisDB-DevDB-VSCode-Bootstrap",
      "X-GitHub-Api-Version": "2022-11-28"
    };
    if (token) headers.Authorization = `Bearer ${token}`;
    let response: Response;
    try {
      response = await fetchImpl(url, {
        headers,
        credentials: "omit",
        redirect: "manual",
        signal: signal ? AbortSignal.any([signal, AbortSignal.timeout(30_000)]) : AbortSignal.timeout(30_000)
      });
    } catch (error) {
      if (signal?.aborted) throw error;
      if (attempt === MAX_WRITE_ATTEMPTS - 1) {
        throw new DevDbError("GitHub metadata request failed or timed out.");
      }
      await abortableDelay(1_200 * 2 ** attempt, signal);
      continue;
    }
    if (response.status >= 300 && response.status < 400) {
      void response.body?.cancel().catch(() => undefined);
      throw new DevDbError("GitHub metadata request unexpectedly redirected.", response.status);
    }
    if (response.status === 429 || response.status >= 500) {
      void response.body?.cancel().catch(() => undefined);
      if (attempt === MAX_WRITE_ATTEMPTS - 1) {
        throw new DevDbError(`GitHub metadata request failed with HTTP ${response.status}.`, response.status);
      }
      await abortableDelay(retryDelay(response, attempt), signal);
      continue;
    }
    if (response.status === 403 && response.headers.get("x-ratelimit-remaining") === "0") {
      void response.body?.cancel().catch(() => undefined);
      throw new DevDbError(
        "GitHub API rate limit is exhausted. Retry after reset or provide a fine-grained read-only token."
      );
    }
    if (!response.ok) {
      void response.body?.cancel().catch(() => undefined);
      throw new DevDbError(`GitHub metadata request failed with HTTP ${response.status}.`, response.status);
    }
    const text = await readBoundedGitHubBody(response);
    let parsed: unknown;
    try {
      parsed = JSON.parse(text);
    } catch {
      throw new DevDbError("GitHub returned invalid JSON.", undefined, "invalid");
    }
    if (!Array.isArray(parsed)) {
      throw new DevDbError("GitHub page response is not an array.", undefined, "invalid");
    }
    return parsed;
  }
  throw new DevDbError("GitHub metadata request exhausted retries.");
}

async function readBoundedGitHubBody(response: Response): Promise<string> {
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
      throw new DevDbError("GitHub metadata page exceeded 10 MiB.", undefined, "invalid");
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

async function writeBatchWithRetry(
  target: BootstrapTarget,
  table: "issues" | "prs",
  records: Array<Record<string, unknown>>,
  signal: AbortSignal | undefined
): Promise<void> {
  for (const start of Array.from({ length: Math.ceil(records.length / 100) }, (_, index) => index * 100)) {
    const batch = records.slice(start, start + 100);
    await retryDevdbWrite(() => target.writeBootstrapEntities(table, batch, signal), signal);
  }
}

async function writeManifestWithRetry(
  target: BootstrapTarget,
  manifest: BootstrapManifest,
  signal: AbortSignal | undefined
): Promise<void> {
  await retryDevdbWrite(() => target.writeBootstrapManifest({ ...manifest }, signal), signal);
}

async function retryDevdbWrite(action: () => Promise<void>, signal: AbortSignal | undefined): Promise<void> {
  for (let attempt = 0; attempt < MAX_WRITE_ATTEMPTS; attempt++) {
    throwIfAborted(signal);
    try {
      await action();
      return;
    } catch (error) {
      if (signal?.aborted) throw error;
      const retryable = error instanceof DevDbError &&
        (error.statusCode === undefined || error.statusCode === 429 || error.statusCode >= 500);
      if (!retryable || attempt === MAX_WRITE_ATTEMPTS - 1) throw error;
      await abortableDelay(500 * 2 ** attempt, signal);
    }
  }
}

function parseManifest(value: Record<string, unknown> | null): BootstrapManifest | null {
  if (value === null) return null;
  if (value.format !== "themisdb-github-bootstrap-v1" ||
      value.schema_version !== 1 ||
      (value.status !== "in_progress" && value.status !== "complete") ||
      typeof value.repository !== "string" ||
      value.repository !== validateRepository(value.repository) ||
      typeof value.indexes_ready !== "boolean" ||
      (value.phase !== "issues" && value.phase !== "prs" && value.phase !== "complete") ||
      !Number.isSafeInteger(value.next_page) || (value.next_page as number) < 1 ||
      (value.next_page as number) > MAX_PAGE ||
      !validDateString(value.started_at) || !validDateString(value.updated_at)) {
    throw new DevDbError("DevDB bootstrap manifest is invalid or from an unsupported version.", undefined, "invalid");
  }
  const manifest = value as unknown as BootstrapManifest;
  if (manifest.status === "complete" &&
      (!manifest.indexes_ready || manifest.phase !== "complete" || !validDateString(manifest.completed_at) ||
       !Number.isSafeInteger(manifest.issue_count) || manifest.issue_count! < 0 ||
       !Number.isSafeInteger(manifest.pr_count) || manifest.pr_count! < 0)) {
    throw new DevDbError("Completed DevDB bootstrap manifest is incomplete.", undefined, "invalid");
  }
  return manifest;
}

async function verifyCompleted(
  target: BootstrapTarget,
  manifest: BootstrapManifest,
  signal: AbortSignal | undefined
): Promise<BootstrapEvidence> {
  await target.verifyDevdbTraceabilityIndexes(signal);
  const [issues, prs] = await Promise.all([
    target.countBootstrapEntities("issues", signal),
    target.countBootstrapEntities("prs", signal)
  ]);
  if (issues !== manifest.issue_count || prs !== manifest.pr_count) {
    throw new DevDbError(
      "DevDB bootstrap manifest no longer matches the stored issue/PR counts; rerun bootstrap after restoring the database."
    );
  }
  return evidenceFromManifest(manifest);
}

function evidenceFromManifest(manifest: BootstrapManifest): BootstrapEvidence {
  if (manifest.status !== "complete" || !manifest.completed_at ||
      manifest.issue_count === undefined || manifest.pr_count === undefined) {
    throw new DevDbError("Cannot produce evidence for an incomplete bootstrap.");
  }
  return {
    repository: manifest.repository,
    database_schema_version: 1,
    issue_count: manifest.issue_count,
    pr_count: manifest.pr_count,
    completed_at: manifest.completed_at
  };
}

function touchManifest(manifest: BootstrapManifest, now: () => Date): BootstrapManifest {
  return { ...manifest, updated_at: now().toISOString() };
}

function closingIssueNumbers(body: string, repository: Repository): number[] {
  const result = new Set<number>();
  const closingLine = /^\s*(?:[-*]\s*)?(?:close[sd]?|fix(?:e[sd])?|resolve[sd]?)\s*:?\s*(.*)$/im;
  for (const line of body.split(/\r?\n/)) {
    const matched = closingLine.exec(line);
    if (!matched) continue;
    const references = matched[1].matchAll(
      /(?:(?<owner>[A-Za-z0-9_.-]+)\/(?<repo>[A-Za-z0-9_.-]+))?#(?<number>\d+)|https?:\/\/github\.com\/(?<urlOwner>[A-Za-z0-9_.-]+)\/(?<urlRepo>[A-Za-z0-9_.-]+)\/issues\/(?<urlNumber>\d+)/gi
    );
    for (const reference of references) {
      const owner = reference.groups?.owner ?? reference.groups?.urlOwner;
      const repo = reference.groups?.repo ?? reference.groups?.urlRepo;
      if (owner && repo &&
          (owner.toLowerCase() !== repository.owner || repo.toLowerCase() !== repository.name)) {
        continue;
      }
      const number = Number(reference.groups?.number ?? reference.groups?.urlNumber);
      if (Number.isSafeInteger(number) && number > 0) result.add(number);
    }
  }
  return [...result].sort((left, right) => left - right);
}

function requireRecord(value: unknown, name: string): Record<string, unknown> {
  if (value === null || typeof value !== "object" || Array.isArray(value)) {
    throw new DevDbError(`${name} response is not an object.`, undefined, "invalid");
  }
  return value as Record<string, unknown>;
}

function positiveNumber(value: unknown, name: string): number {
  if (!Number.isSafeInteger(value) || (value as number) < 1) {
    throw new DevDbError(`GitHub returned an invalid ${name}.`, undefined, "invalid");
  }
  return value as number;
}

function boundedString(value: unknown, name: string, maximum: number): string {
  if (typeof value !== "string" || value.length < 1 || value.length > maximum) {
    throw new DevDbError(`GitHub returned an invalid ${name}.`, undefined, "invalid");
  }
  return value;
}

function githubState(value: unknown, name: string): "open" | "closed" {
  if (value !== "open" && value !== "closed") {
    throw new DevDbError(`GitHub returned an invalid ${name}.`, undefined, "invalid");
  }
  return value;
}

function labelNames(value: unknown): string[] {
  if (!Array.isArray(value) || value.length > 1_000) {
    throw new DevDbError("GitHub returned invalid issue labels.", undefined, "invalid");
  }
  return value.map(item => {
    const record = requireRecord(item, "GitHub label");
    return boundedString(record.name, "GitHub label name", 512);
  });
}

function validDateString(value: unknown): value is string {
  return typeof value === "string" && Number.isFinite(Date.parse(value));
}

function retryDelay(response: Response, attempt: number): number {
  const raw = response.headers.get("retry-after");
  if (raw && /^\d+$/.test(raw)) {
    return Math.min(30_000, Math.max(1_000, Number(raw) * 1_000));
  }
  return 1_200 * 2 ** attempt;
}

function throwIfAborted(signal: AbortSignal | undefined): void {
  if (signal?.aborted) throw new DOMException("Bootstrap cancelled.", "AbortError");
}

async function abortableDelay(milliseconds: number, signal: AbortSignal | undefined): Promise<void> {
  throwIfAborted(signal);
  await new Promise<void>((resolve, reject) => {
    const timer = setTimeout(done, milliseconds);
    const onAbort = () => {
      clearTimeout(timer);
      reject(new DOMException("Bootstrap cancelled.", "AbortError"));
    };
    function done(): void {
      signal?.removeEventListener("abort", onAbort);
      resolve();
    }
    signal?.addEventListener("abort", onAbort, { once: true });
  });
}
