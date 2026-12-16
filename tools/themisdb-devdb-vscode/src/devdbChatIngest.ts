import { createHash } from "node:crypto";
import { promises as fs } from "node:fs";
import { DevDbError } from "./devdbClient";

const MAX_EXPORT_BYTES = 10_000_000;
const MAX_REQUESTS = 10_000;
const MAX_SUGGESTIONS = 32;
const MAX_SUMMARY_BYTES = 8_192;
const MAX_REFS = 32;
const MAX_REVIEWED_BYTES = 65_536;

export interface ChatIngestTarget {
  writeReviewedChat(
    document: Record<string, unknown>,
    signal?: AbortSignal
  ): Promise<void>;
}

export interface ReviewedChat {
  reviewed_id: string;
  summary: string;
  created_at: string;
  refs: string[];
}

export interface ChatExportInspection {
  request_count: number;
  suggested_refs: string[];
  suggestions_truncated: boolean;
}

export async function inspectChatExport(
  path: string,
  repository: string
): Promise<ChatExportInspection> {
  const normalizedRepository = validateRepository(repository);
  const stat = await fs.lstat(path);
  if (!stat.isFile() || stat.isSymbolicLink() || stat.size > MAX_EXPORT_BYTES) {
    throw new DevDbError("Chat export must be a regular file up to 10 MiB.", undefined, "invalid");
  }

  const raw = await fs.readFile(path);
  let value: unknown;
  try {
    value = JSON.parse(new TextDecoder("utf-8", { fatal: true }).decode(raw));
  } catch {
    throw new DevDbError("Chat export is not valid UTF-8 JSON.", undefined, "invalid");
  }
  if (!isRecord(value) || typeof value.responderUsername !== "string" ||
      !Array.isArray(value.requests) || value.requests.length > MAX_REQUESTS) {
    throw new DevDbError("Unsupported VS Code chat export structure.", undefined, "invalid");
  }

  const refs = new Set<string>();
  let truncated = false;
  const collect = (text: string) => {
    for (const ref of explicitReferences(text, normalizedRepository)) {
      if (refs.has(ref)) continue;
      if (refs.size >= MAX_SUGGESTIONS) {
        truncated = true;
      } else {
        refs.add(ref);
      }
    }
  };
  for (const request of value.requests) {
    if (!isRecord(request)) {
      throw new DevDbError("Chat export contains an invalid request.", undefined, "invalid");
    }
    const message = request.message;
    const text = isRecord(message) ? message.text : message;
    if (typeof text !== "string") {
      throw new DevDbError("Chat export request text is invalid.", undefined, "invalid");
    }
    collect(text);
    const response = request.response;
    if (response !== undefined && !Array.isArray(response)) {
      throw new DevDbError("Chat export response is invalid.", undefined, "invalid");
    }
    for (const item of response ?? []) {
      if (isRecord(item) && typeof item.value === "string") collect(item.value);
    }
  }
  return {
    request_count: value.requests.length,
    suggested_refs: [...refs].sort(),
    suggestions_truncated: truncated
  };
}

export async function loadReviewedChat(path: string): Promise<ReviewedChat> {
  const stat = await fs.lstat(path);
  if (!stat.isFile() || stat.isSymbolicLink() || stat.size > MAX_REVIEWED_BYTES) {
    throw new DevDbError(
      "Reviewed cloud chat file must be a regular file up to 64 KiB.",
      undefined,
      "invalid"
    );
  }
  const raw = await fs.readFile(path);
  let value: unknown;
  try {
    value = JSON.parse(new TextDecoder("utf-8", { fatal: true }).decode(raw));
  } catch {
    throw new DevDbError(
      "Reviewed cloud chat file is not valid UTF-8 JSON.",
      undefined,
      "invalid"
    );
  }
  return validateReviewedChat(value);
}

export function validateReviewedChat(value: unknown): ReviewedChat {
  if (!isRecord(value) || Object.keys(value).length !== 4 ||
      !["reviewed_id", "summary", "created_at", "refs"].every(key => Object.hasOwn(value, key))) {
    throw new DevDbError(
      "Reviewed chat must contain exactly reviewed_id, summary, created_at and refs.",
      undefined,
      "invalid"
    );
  }
  if (typeof value.reviewed_id !== "string" ||
      !/^[A-Za-z0-9][A-Za-z0-9_.-]{0,127}$/.test(value.reviewed_id)) {
    throw new DevDbError("Reviewed chat ID is invalid.", undefined, "invalid");
  }
  if (typeof value.summary !== "string" || value.summary.trim().length === 0 ||
      Buffer.byteLength(value.summary, "utf8") > MAX_SUMMARY_BYTES) {
    throw new DevDbError("Reviewed summary must contain 1-8192 UTF-8 bytes.", undefined, "invalid");
  }
  if (typeof value.created_at !== "string" ||
      !/^\d{4}-\d{2}-\d{2}T/.test(value.created_at) ||
      !/(?:Z|[+-]\d{2}:\d{2})$/.test(value.created_at) ||
      !Number.isFinite(Date.parse(value.created_at))) {
    throw new DevDbError(
      "Reviewed created_at must be an ISO-8601 timestamp with timezone.",
      undefined,
      "invalid"
    );
  }
  if (!Array.isArray(value.refs) || value.refs.length > MAX_REFS ||
      value.refs.some(ref => !validReference(ref)) ||
      new Set(value.refs).size !== value.refs.length) {
    throw new DevDbError("Reviewed references are invalid or duplicated.", undefined, "invalid");
  }
  return {
    reviewed_id: value.reviewed_id,
    summary: value.summary,
    created_at: value.created_at,
    refs: [...value.refs] as string[]
  };
}

export async function importReviewedChat(
  target: ChatIngestTarget,
  reviewed: ReviewedChat,
  signal?: AbortSignal
): Promise<string> {
  const valid = validateReviewedChat(reviewed);
  const digest = createHash("sha256").update(valid.reviewed_id, "utf8").digest("hex");
  const id = `chat:${digest}`;
  await target.writeReviewedChat({
    id,
    summary: valid.summary,
    created_at: valid.created_at,
    refs: valid.refs
  }, signal);
  return id;
}

function explicitReferences(text: string, repository: string): string[] {
  const escaped = repository.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
  const pattern = new RegExp(
    `https:\\/\\/github\\.com\\/${escaped}\\/(issues|pull)\\/([1-9][0-9]{0,15})(?![0-9])`,
    "gi"
  );
  const refs = new Set<string>();
  for (const match of text.matchAll(pattern)) {
    refs.add(`${match[1].toLowerCase() === "issues" ? "issue" : "pr"}:${match[2]}`);
  }
  return [...refs];
}

function validReference(value: unknown): value is string {
  if (typeof value !== "string" || value.length > 512) return false;
  if (/^(?:issue|pr):[1-9][0-9]{0,18}$/.test(value)) return true;
  if (/^commit:[0-9a-f]{40}$/.test(value)) return true;
  if (!value.startsWith("file:")) return false;
  const path = value.slice(5);
  return /^[A-Za-z0-9_.@+/-]+$/.test(path) &&
    path.split("/").every(part => part !== "" && part !== "." && part !== "..");
}

function validateRepository(repository: string): string {
  const match = /^([A-Za-z0-9_.-]+)\/([A-Za-z0-9_.-]+)$/.exec(repository);
  if (!match) throw new DevDbError("Repository must use OWNER/REPO.", undefined, "invalid");
  return `${match[1]}/${match[2]}`.toLowerCase();
}

function isRecord(value: unknown): value is Record<string, unknown> {
  return value !== null && typeof value === "object" && !Array.isArray(value);
}

export function splitReviewedRefs(value: string): string[] {
  return value.split(",").map(ref => ref.trim()).filter(Boolean);
}
