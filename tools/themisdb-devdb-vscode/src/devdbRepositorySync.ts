import { createHash } from "node:crypto";
import { promises as fs } from "node:fs";
import { relative, resolve, sep } from "node:path";
import { DevDbError } from "./devdbClient";

const MAX_FILES = 10_000;
const MAX_FILE_BYTES = 256 * 1024;
const MAX_TOTAL_BYTES = 50 * 1024 * 1024;
const BATCH_SIZE = 100;
const MAX_ATTEMPTS = 4;
const IGNORED_DIRECTORIES = new Set([
  ".git", ".hg", ".svn", "node_modules", "dist", "out", "build", "builds",
  "target", "coverage", ".cache", ".vscode-test", "__pycache__"
]);
const SENSITIVE_BASENAMES = new Set([
  ".npmrc", ".netrc", "credentials", "credentials.json", "id_rsa",
  "id_ed25519", "id_ecdsa"
]);
const SECRET_PATTERNS = [
  /-----BEGIN (?:RSA |EC |OPENSSH )?PRIVATE KEY-----/,
  /\bghp_[A-Za-z0-9]{20,}\b/,
  /\bgithub_pat_[A-Za-z0-9_]{20,}\b/,
  /\bAKIA[0-9A-Z]{16}\b/
];

export interface RepositorySyncTarget {
  readRepositoryManifest(signal?: AbortSignal): Promise<Record<string, unknown> | null>;
  writeRepositoryManifest(manifest: Record<string, unknown>, signal?: AbortSignal): Promise<void>;
  writeRepositoryFiles(
    records: Array<Record<string, unknown>>,
    signal?: AbortSignal
  ): Promise<void>;
}

export interface RepositorySyncOptions {
  target: RepositorySyncTarget;
  root: string;
  signal?: AbortSignal;
  now?: () => Date;
  onProgress?: (message: string) => void;
}

export interface RepositorySyncResult {
  root_id: string;
  scan_id: string;
  files_added: number;
  files_updated: number;
  files_unchanged: number;
  files_deleted: number;
  files_skipped: number;
  bytes_written: number;
  completed_at: string;
}

interface RepositoryManifest {
  format: "themisdb-repository-sync-v1";
  schema_version: 1;
  status: "in_progress" | "complete";
  root_id: string;
  scan_id: string;
  started_at: string;
  updated_at: string;
  completed_at?: string;
  next_batch: number;
  files: Record<string, string>;
}

interface ScannedFile {
  path: string;
  path_hash: string;
  content_hash: string;
  content: string;
  bytes: number;
}

interface ScanResult {
  files: ScannedFile[];
  skipped: number;
  rootId: string;
}

export async function syncRepositorySnapshot(
  options: RepositorySyncOptions
): Promise<RepositorySyncResult> {
  throwIfAborted(options.signal);
  const root = resolve(options.root);
  const rootStat = await fs.lstat(root);
  if (!rootStat.isDirectory() || rootStat.isSymbolicLink()) {
    throw new DevDbError("Repository root must be a real directory.", undefined, "invalid");
  }

  options.onProgress?.("Scanning trusted workspace files");
  const scan = await scanRepository(root, options.signal);
  const previous = parseManifest(
    await options.target.readRepositoryManifest(options.signal),
    scan.rootId
  );
  const priorFiles = previous?.files ?? {};
  const active = new Map(scan.files.map(file => [file.path_hash, file]));
  const added = scan.files.filter(file => !priorFiles[file.path_hash]);
  const updated = scan.files.filter(file =>
    priorFiles[file.path_hash] !== undefined &&
    priorFiles[file.path_hash] !== file.content_hash
  );
  const unchanged = scan.files.length - added.length - updated.length;
  const removed = Object.entries(priorFiles)
    .filter(([pathHash]) => !active.has(pathHash))
    .map(([pathHash, contentHash]) => ({
      id: `file:${pathHash}`,
      path_hash: pathHash,
      content_hash: contentHash,
      content: null,
      bytes: 0,
      deleted: true
    }));

  const records = [...added.map(file => toDocument(file, scan.rootId, false)),
    ...updated.map(file => toDocument(file, scan.rootId, false)),
    ...removed];
  const now = options.now ?? (() => new Date());
  const startedAt = now().toISOString();
  const scanId = sha256(
    scan.files.map(file => `${file.path_hash}:${file.content_hash}`).join("\n")
  );
  let manifest: RepositoryManifest =
    previous?.status === "in_progress" && previous.scan_id === scanId ? previous : {
    format: "themisdb-repository-sync-v1",
    schema_version: 1,
    status: "in_progress",
    root_id: scan.rootId,
    scan_id: scanId,
    started_at: startedAt,
    updated_at: startedAt,
    next_batch: 0,
    files: { ...priorFiles }
  };

  const batches = chunks(records, BATCH_SIZE);
  for (let index = manifest.next_batch; index < batches.length; index++) {
    throwIfAborted(options.signal);
    options.onProgress?.(`Writing repository snapshot batch ${index + 1}/${batches.length}`);
    await retryWrite(
      () => options.target.writeRepositoryFiles(batches[index], options.signal),
      options.signal
    );
    manifest = {
      ...manifest,
      next_batch: index + 1,
      updated_at: now().toISOString()
    };
    await retryWrite(
      () => options.target.writeRepositoryManifest({ ...manifest }, options.signal),
      options.signal
    );
  }

  const completedAt = now().toISOString();
  const files = Object.fromEntries(
    scan.files.map(file => [file.path_hash, file.content_hash])
  );
  manifest = {
    ...manifest,
    status: "complete",
    next_batch: 0,
    files,
    completed_at: completedAt,
    updated_at: completedAt
  };
  await retryWrite(
    () => options.target.writeRepositoryManifest({ ...manifest }, options.signal),
    options.signal
  );

  return {
    root_id: scan.rootId,
    scan_id: scanId,
    files_added: added.length,
    files_updated: updated.length,
    files_unchanged: unchanged,
    files_deleted: removed.length,
    files_skipped: scan.skipped,
    bytes_written: records.reduce(
      (total, record) => total + (
        typeof record.bytes === "number" ? record.bytes : 0
      ),
      0
    ),
    completed_at: completedAt
  };
}

async function scanRepository(root: string, signal?: AbortSignal): Promise<ScanResult> {
  const files: ScannedFile[] = [];
  let skipped = 0;
  let totalBytes = 0;
  const queue = [root];

  while (queue.length > 0) {
    throwIfAborted(signal);
    const directory = queue.pop()!;
    const entries = await fs.readdir(directory, { withFileTypes: true });
    for (const entry of entries) {
      throwIfAborted(signal);
      const fullPath = resolve(directory, entry.name);
      if (entry.isSymbolicLink()) {
        skipped++;
        continue;
      }
      if (entry.isDirectory()) {
        if (!IGNORED_DIRECTORIES.has(entry.name)) queue.push(fullPath);
        else skipped++;
        continue;
      }
      if (!entry.isFile() || isSensitiveName(entry.name)) {
        skipped++;
        continue;
      }
      const stat = await fs.lstat(fullPath);
      if (!stat.isFile() || stat.size > MAX_FILE_BYTES || stat.size === 0) {
        skipped++;
        continue;
      }
      const bytes = await fs.readFile(fullPath);
      if (bytes.includes(0) || containsSecret(bytes.toString("latin1"))) {
        skipped++;
        continue;
      }
      let content: string;
      try {
        content = new TextDecoder("utf-8", { fatal: true }).decode(bytes);
      } catch {
        skipped++;
        continue;
      }
      totalBytes += bytes.byteLength;
      if (totalBytes > MAX_TOTAL_BYTES || files.length >= MAX_FILES) {
        throw new DevDbError(
          `Repository snapshot exceeded the ${MAX_TOTAL_BYTES / 1048576} MiB / ${MAX_FILES} file budget.`,
          undefined,
          "invalid"
        );
      }
      const relativePath = relative(root, fullPath).split(sep).join("/");
      if (relativePath === "" || relativePath.startsWith("../")) {
        throw new DevDbError("Repository file escaped the selected root.", undefined, "invalid");
      }
      files.push({
        path: relativePath,
        path_hash: sha256(relativePath),
        content_hash: sha256(bytes),
        content,
        bytes: bytes.byteLength
      });
    }
  }
  files.sort((left, right) => left.path.localeCompare(right.path));
  return {
    files,
    skipped,
    rootId: sha256(root.replaceAll("\\", "/").toLowerCase())
  };
}

function parseManifest(
  value: Record<string, unknown> | null,
  rootId: string
): RepositoryManifest | null {
  if (value === null) return null;
  if (value.format !== "themisdb-repository-sync-v1" ||
      value.schema_version !== 1 ||
      (value.status !== "in_progress" && value.status !== "complete") ||
      value.root_id !== rootId ||
      typeof value.scan_id !== "string" ||
      !/^[0-9a-f]{64}$/.test(value.scan_id) ||
      typeof value.started_at !== "string" ||
      !Number.isFinite(Date.parse(value.started_at)) ||
      typeof value.updated_at !== "string" ||
      !Number.isFinite(Date.parse(value.updated_at)) ||
      !Number.isSafeInteger(value.next_batch) || (value.next_batch as number) < 0 ||
      !isFileMap(value.files)) {
    throw new DevDbError(
      "Repository sync manifest is invalid or belongs to a different root.",
      undefined,
      "invalid"
    );
  }
  return value as unknown as RepositoryManifest;
}

function toDocument(file: ScannedFile, rootId: string, deleted: boolean): Record<string, unknown> {
  return {
    id: `file:${file.path_hash}`,
    root_id: rootId,
    path_hash: file.path_hash,
    path: file.path,
    content_hash: file.content_hash,
    content: deleted ? null : file.content,
    bytes: file.bytes,
    deleted
  };
}

function isSensitiveName(name: string): boolean {
  const lower = name.toLowerCase();
  return SENSITIVE_BASENAMES.has(lower) ||
    lower === ".env" || lower.startsWith(".env.") ||
    lower.endsWith(".pem") || lower.endsWith(".pfx") || lower.endsWith(".p12") ||
    lower.endsWith(".key") || lower.endsWith(".keystore");
}

function containsSecret(text: string): boolean {
  return SECRET_PATTERNS.some(pattern => pattern.test(text));
}

function isFileMap(value: unknown): value is Record<string, string> {
  return value !== null && typeof value === "object" && !Array.isArray(value) &&
    Object.entries(value).every(([key, hash]) =>
      /^[0-9a-f]{64}$/.test(key) &&
      typeof hash === "string" && /^[0-9a-f]{64}$/.test(hash)
    );
}

function sha256(value: string | Buffer | Uint8Array): string {
  return createHash("sha256").update(value).digest("hex");
}

function chunks<T>(values: T[], size: number): T[][] {
  const result: T[][] = [];
  for (let index = 0; index < values.length; index += size) {
    result.push(values.slice(index, index + size));
  }
  return result;
}

async function retryWrite(action: () => Promise<void>, signal?: AbortSignal): Promise<void> {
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

function throwIfAborted(signal?: AbortSignal): void {
  if (signal?.aborted) throw new DOMException("Repository sync cancelled.", "AbortError");
}

async function delay(ms: number, signal?: AbortSignal): Promise<void> {
  throwIfAborted(signal);
  await new Promise<void>((resolvePromise, reject) => {
    const timer = setTimeout(done, ms);
    const abort = () => {
      clearTimeout(timer);
      reject(new DOMException("Repository sync cancelled.", "AbortError"));
    };
    function done(): void {
      signal?.removeEventListener("abort", abort);
      resolvePromise();
    }
    signal?.addEventListener("abort", abort, { once: true });
  });
}
