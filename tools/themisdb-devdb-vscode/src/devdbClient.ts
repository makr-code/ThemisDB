import { createHash } from "node:crypto";
import { isIP } from "node:net";
import { performance } from "node:perf_hooks";
import { isDeepStrictEqual } from "node:util";

const TOKEN_PATTERN = /^[A-Za-z0-9._~+/-]+=*$/;
const MAX_RESPONSE_BYTES = 2_000_000;
const ISSUE_RESPONSE_BYTES = 262_144;
const ENTITY_TOOL_RESPONSE_BYTES = 60_000;
const ENTITY_BATCH_MAX_ITEMS = 8;
const ENTITY_TABLES = new Set(["issues", "prs", "pr_file_sets", "pr_commit_sets"]);
const BOOTSTRAP_TABLES = new Set(["issues", "prs"] as const);
const SCAN_MAX_OFFSET = 10_000;
const SCAN_MAX_LIMIT = 50;
const GRAPH_MAX_DEPTH = 4;
const REPOSITORY_PATH_MAX_BYTES = 4_096;
const QUERY_MAX_OFFSET = 10_000;
const QUERY_MAX_LIMIT = 100;
const READ_QUERY_COLLECTIONS = new Set([
  "issues", "prs", "pr_file_sets", "pr_commit_sets", "repo_files"
]);
const READ_QUERY_NUMERIC_COLLECTIONS = new Set([
  "issues", "prs", "pr_file_sets", "pr_commit_sets"
]);
const PR_PATH_SCOPE_MAX_FILES = 2_999;
const PR_PATH_SCOPE_MAX_PATH_BYTES = 4_096;
const PR_PATH_SCOPE_RULES = {
  src_paths: "distinct repository-relative POSIX paths starting exactly with 'src/' (case-sensitive)",
  tests_paths: "distinct repository-relative POSIX paths starting exactly with 'tests/' (case-sensitive)",
  docs_markdown_paths: "distinct repository-relative POSIX paths starting exactly with 'docs/' and ending in '.md' or '.markdown' (case-sensitive)"
} as const;

interface TraceMetadata {
  id: string;
  number: number;
  title: string;
  state: "open" | "closed";
  url: string;
}

export interface IssueTrace {
  issue: { status: "not_imported" } | { status: "stored_metadata"; metadata: TraceMetadata };
  coverage: "caller_selected_only";
  selected_scan_complete: boolean;
  evidence: "parsed_closing_references_only";
  freshness: "not_checked_against_github";
  candidates: Array<{ number: number; status: "matched" | "not_matched" | "not_imported" | "invalid" | "read_error" | "not_checked"; pr?: TraceMetadata }>;
}

export interface IssueCandidateSearch {
  status: "partial" | "unverifiable" | "no_title_candidates" | "issue_not_imported" | "unsearchable_issue_title";
  candidate_generation: "bm25_pr_title_index_using_stored_issue_title";
  coverage: "indexed_pr_title_top_n_only";
  global_completeness: "not_established";
  freshness: "not_checked_against_github";
  snapshot: "not_atomic_issue_search_and_entity_reads";
  issue_number: number;
  limit?: number;
  returned_candidates?: number;
  issue_status?: "stored_metadata" | "not_imported";
  selected_scan_complete: boolean;
  reference_evidence?: "parsed_closing_references_only";
  interpretation?: string;
  candidates: Array<IssueTrace["candidates"][number] & { title_score: number }>;
}

export interface IssueScan {
  status: "partial" | "unverifiable";
  coverage: "single_unordered_page_only";
  global_completeness: "not_established";
  user_notice: string;
  issue_existence: "not_checked";
  evidence: "parsed_closing_references_only";
  freshness: "not_checked_against_github";
  snapshot: "not_atomic_page_order_not_stable";
  server_scan_bound: "limit_applied_after_fetch";
  interpretation: string;
  issue_number: number;
  diagnostic: string | null;
  offset: number;
  limit: number;
  returned_rows: number;
  suggested_next_offset: number | null;
  empty_page_projection: "not_observed" | null;
  candidates: Array<{
    position_in_page: number;
    number?: number;
    status: "matched" | "not_matched" | "unverifiable";
    reason?: "invalid_pr_number" | "missing_or_null_fixes" | "invalid_fixes" | "duplicate_pr_number";
  }>;
}

export interface PRPathScope {
  status: "observed" | "unverifiable";
  pr_number: number;
  scope: "one caller-selected PR's stored pr_file_sets snapshot only";
  path_unit: "distinct file.path values plus previous_path values on rename records; both rename endpoints count and duplicate paths count once";
  path_rules: typeof PR_PATH_SCOPE_RULES;
  reason?: string;
  unique_paths_examined?: number;
  path_counts?: { src_paths: number; tests_paths: number; docs_markdown_paths: number };
  snapshot?: { status: "declared_complete_and_metadata_consistent"; head_sha: string; base_sha: string };
  global_completeness: "not_established";
  freshness: "not_checked_against_github";
}

export interface Snapshot<T> {
  status: "stored_snapshot" | "not_imported";
  head_sha?: string;
  base_sha?: string;
  total?: number;
  offset?: number;
  limit?: number;
  items?: T[];
}

export interface PRTrace {
  status: "available";
  pr: { id: string; number: number; title: string; url: string };
  issue_links: string[];
  issue_links_source: "parsed_closing_references_only";
  files: Snapshot<{ path: string; status: string; previous_path?: string }>;
  commits: Snapshot<string>;
  snapshots_match: boolean | null;
  freshness: "not_checked_against_github";
}

interface FileSnapshotItem {
  path: string;
  status: string;
  previous_path?: string;
}

export interface MissingPRTrace {
  status: "not_imported";
  number: number;
  message: string;
}

export interface HealthCheck {
  status: "reachable" | "partial" | "unavailable";
  base_url: string;
  health?: unknown;
  version?: unknown;
  errors: string[];
}

export interface CompatibilityCheck {
  status: "compatible";
  contract_version: number;
  read_tools_version: 1;
  provider_name: string;
  database_schema_version: 1;
  embedding_generation: "not-used-for-read-only-snapshot-tools";
  server_version: unknown;
  capabilities: Record<string, unknown>;
}

export class DevDbError extends Error {
  constructor(message: string, readonly statusCode?: number, readonly kind: "invalid" | "read_error" = "read_error") {
    super(message);
    this.name = "DevDbError";
  }
}

export function normalizeBaseUrl(raw: string): string {
  let url: URL;
  try {
    url = new URL(raw);
  } catch {
    throw new DevDbError("Base URL must be a valid absolute URL.");
  }

  if (url.protocol !== "http:" && url.protocol !== "https:") {
    throw new DevDbError("Base URL must use HTTP or HTTPS.");
  }
  if (url.username || url.password || url.search || url.hash) {
    throw new DevDbError("Base URL must not contain credentials, query, or fragment.");
  }
  if (url.pathname !== "/" && url.pathname !== "") {
    throw new DevDbError("Base URL must not include a path.");
  }

  const hostname = url.hostname.replace(/^\[|\]$/g, "").toLowerCase();
  const isLoopback =
    hostname === "localhost" ||
    (isIP(hostname) === 4 && hostname.split(".")[0] === "127") ||
    (isIP(hostname) === 6 && hostname === "::1");
  if (!isLoopback) {
    throw new DevDbError("Only localhost, 127.0.0.0/8, or [::1] loopback URLs are allowed.");
  }
  return url.origin;
}

export function validateBearerToken(token: string): void {
  if (!token || !TOKEN_PATTERN.test(token)) {
    throw new DevDbError("Bearer token contains unsupported characters.");
  }
}

export class DevDbClient {
  readonly baseUrl: string;

  constructor(
    baseUrl: string,
    private readonly token: string | undefined,
    private readonly timeoutMs: number,
    private readonly fetchImpl: typeof fetch = fetch
  ) {
    this.baseUrl = normalizeBaseUrl(baseUrl);
    if (!Number.isInteger(timeoutMs) || timeoutMs < 1_000 || timeoutMs > 60_000) {
      throw new DevDbError("Request timeout must be between 1000 and 60000 milliseconds.");
    }
    if (token) {
      validateBearerToken(token);
    }
  }

  async checkHealth(): Promise<HealthCheck> {
    const [health, version] = await Promise.allSettled([
      this.get("/health"),
      this.get("/version")
    ]);
    const errors: string[] = [];
    const result: HealthCheck = {
      status: "unavailable",
      base_url: this.baseUrl,
      errors
    };

    if (health.status === "fulfilled") {
      result.health = health.value;
    } else {
      errors.push(`GET /health: ${errorMessage(health.reason)}`);
    }
    if (version.status === "fulfilled") {
      result.version = version.value;
    } else {
      errors.push(`GET /version: ${errorMessage(version.reason)}`);
    }

    result.status =
      health.status === "fulfilled" && version.status === "fulfilled"
        ? "reachable"
        : health.status === "rejected" && version.status === "rejected"
          ? "unavailable"
          : "partial";
    return result;
  }

  async checkMcpCompatibility(expectedContractVersion: number): Promise<CompatibilityCheck> {
    if (!Number.isInteger(expectedContractVersion) || expectedContractVersion < 1) {
      throw new DevDbError("MCP contract version is invalid.", undefined, "invalid");
    }
    const [health, capabilities] = await Promise.all([
      this.checkHealth(),
      this.get("/api/capabilities")
    ]);
    if (health.status !== "reachable") {
      throw new DevDbError(
        `DevDB is not fully reachable for MCP: ${health.errors.join("; ") || "health/version failed"}.`
      );
    }
    if (!isRecord(capabilities)) {
      throw new DevDbError("DevDB capabilities response is invalid.");
    }
    const devdbMcp = capabilities.devdb_mcp;
    if (!isRecord(devdbMcp) || devdbMcp.contract_version !== expectedContractVersion) {
      const actual = isRecord(devdbMcp) && typeof devdbMcp.contract_version === "number"
        ? devdbMcp.contract_version
        : "missing";
      throw new DevDbError(
        `DevDB MCP contract mismatch: extension requires ${expectedContractVersion}, backend reports ${actual}.`
      );
    }
    if (devdbMcp.read_tools_version !== 1) {
      throw new DevDbError("DevDB read-tool contract is incompatible with this adapter.");
    }
    if (typeof devdbMcp.provider_name !== "string" || devdbMcp.provider_name.length === 0) {
      throw new DevDbError("DevDB MCP provider_name is missing or invalid.");
    }
    if (devdbMcp.database_schema_version !== 1) {
      throw new DevDbError("DevDB database schema contract is incompatible with this adapter.");
    }
    if (devdbMcp.embedding_generation !== "not-used-for-read-only-snapshot-tools") {
      throw new DevDbError("DevDB embedding generation contract is incompatible with this adapter.");
    }
    return {
      status: "compatible",
      contract_version: expectedContractVersion,
      read_tools_version: 1,
      provider_name: devdbMcp.provider_name,
      database_schema_version: 1,
      embedding_generation: "not-used-for-read-only-snapshot-tools",
      server_version: health.version,
      capabilities
    };
  }

  async ensureDevdbTraceabilityIndexes(signal?: AbortSignal): Promise<void> {
    const indexes = [
      { table: "issues", field: "number", column: "number" },
      { table: "issues", field: "state", column: "state" },
      { table: "issues", field: "title", column: "title", type: "fulltext" },
      { table: "prs", field: "number", column: "number" },
      { table: "prs", field: "state", column: "state" },
      { table: "prs", field: "merged", column: "merged" },
      { table: "prs", field: "base", column: "base" },
      { table: "prs", field: "title", column: "title", type: "fulltext" }
    ];
    for (const index of indexes) {
      const result = await this.requestJson("POST", "/index/create", index, signal);
      if (!isRecord(result) || result.success !== true) {
        throw new DevDbError(
          `DevDB did not confirm the ${index.table}.${index.column} index.`,
          undefined,
          "invalid"
        );
      }
    }
  }

  async verifyDevdbTraceabilityIndexes(signal?: AbortSignal): Promise<void> {
    const expected = {
      issues: { number: "regular", state: "regular", title: "fulltext" },
      prs: {
        number: "regular",
        state: "regular",
        merged: "regular",
        base: "regular",
        title: "fulltext"
      }
    } as const;
    for (const [table, columns] of Object.entries(expected)) {
      const response = await this.get(
        `/index/stats?table=${encodeURIComponent(table)}`,
        false,
        MAX_RESPONSE_BYTES,
        this.timeoutMs,
        signal
      );
      if (!Array.isArray(response)) {
        throw new DevDbError(`DevDB returned invalid index metadata for ${table}.`, undefined, "invalid");
      }
      for (const [column, type] of Object.entries(columns)) {
        const match = response.some(index =>
          isRecord(index) && index.table === table &&
          index.column === column && index.type === type
        );
        if (!match) {
          throw new DevDbError(
            `Required DevDB ${table}.${column} ${type} index is unavailable.`,
            undefined,
            "invalid"
          );
        }
      }
    }
  }

  async writeBootstrapEntities(
    table: "issues" | "prs",
    records: Array<Record<string, unknown>>,
    signal?: AbortSignal
  ): Promise<void> {
    if (!BOOTSTRAP_TABLES.has(table) || records.length < 1 || records.length > 100) {
      throw new DevDbError("Bootstrap entity batch is invalid.", undefined, "invalid");
    }
    const operations = records.map(record => {
      const number = record.number;
      if (!Number.isSafeInteger(number) || (number as number) < 1) {
        throw new DevDbError(`${table}: bootstrap record has an invalid number.`, undefined, "invalid");
      }
      const stored = { ...record };
      const encodedFields = table === "issues" ? ["labels"] : ["fixes", "files"];
      for (const field of encodedFields) {
        if (!Array.isArray(stored[field])) {
          throw new DevDbError(`${table}.${field} must be an array.`, undefined, "invalid");
        }
        stored[field] = JSON.stringify(stored[field]);
      }
      return {
        op: "put",
        key: `${table}:${number}`,
        blob: JSON.stringify(stored)
      };
    });
    const result = await this.requestJson("POST", "/entities/batch", { operations }, signal);
    if (!isRecord(result) || result.success !== true ||
        result.total !== records.length || result.succeeded !== records.length ||
        result.failed !== 0) {
      throw new DevDbError(`DevDB did not atomically confirm the ${table} bootstrap batch.`, undefined, "invalid");
    }
  }

  async readBootstrapManifest(signal?: AbortSignal): Promise<Record<string, unknown> | null> {
    let result: unknown;
    try {
      result = await this.get("/entities/devdb_bootstrap:v1", false, MAX_RESPONSE_BYTES, this.timeoutMs, signal);
    } catch (error) {
      if (error instanceof DevDbError && error.statusCode === 404) return null;
      throw error;
    }
    if (!isRecord(result) || typeof result.blob !== "string") {
      throw new DevDbError("DevDB bootstrap manifest response is invalid.", undefined, "invalid");
    }
    try {
      const parsed = JSON.parse(result.blob);
      if (!isRecord(parsed)) {
        throw new Error("not an object");
      }
      return parsed;
    } catch {
      throw new DevDbError("DevDB bootstrap manifest contains invalid JSON.", undefined, "invalid");
    }
  }

  async writeBootstrapManifest(
    manifest: Record<string, unknown>,
    signal?: AbortSignal
  ): Promise<void> {
    const key = "devdb_bootstrap:v1";
    const result = await this.requestJson("PUT", `/entities/${key}`, {
      key,
      blob: JSON.stringify(manifest)
    }, signal);
    if (!isRecord(result) || result.success !== true || result.key !== key) {
      throw new DevDbError("DevDB did not confirm the bootstrap manifest write.", undefined, "invalid");
    }
  }

  async readSyncManifest(signal?: AbortSignal): Promise<Record<string, unknown> | null> {
    return this.readNamedManifest("devdb_sync:v1", signal);
  }

  async writeSyncManifest(
    manifest: Record<string, unknown>,
    signal?: AbortSignal
  ): Promise<void> {
    const key = "devdb_sync:v1";
    const result = await this.requestJson("PUT", `/entities/${key}`, {
      key,
      blob: JSON.stringify(manifest)
    }, signal);
    if (!isRecord(result) || result.success !== true || result.key !== key) {
      throw new DevDbError("DevDB did not confirm the sync manifest write.", undefined, "invalid");
    }
  }

  async readRepositoryManifest(signal?: AbortSignal): Promise<Record<string, unknown> | null> {
    return this.readNamedManifest("devdb_repo_sync:v1", signal);
  }

  async writeRepositoryManifest(
    manifest: Record<string, unknown>,
    signal?: AbortSignal
  ): Promise<void> {
    const key = "devdb_repo_sync:v1";
    const result = await this.requestJson("PUT", `/entities/${key}`, {
      key,
      blob: JSON.stringify(manifest)
    }, signal);
    if (!isRecord(result) || result.success !== true || result.key !== key) {
      throw new DevDbError("DevDB did not confirm the repository sync manifest write.", undefined, "invalid");
    }
  }

  async writeRepositoryFiles(
    records: Array<Record<string, unknown>>,
    signal?: AbortSignal
  ): Promise<void> {
    if (records.length < 1 || records.length > 100) {
      throw new DevDbError("Repository file batch is invalid.", undefined, "invalid");
    }
    const operations = records.map(record => {
      const pathHash = record.path_hash;
      if (typeof pathHash !== "string" || !/^[0-9a-f]{64}$/.test(pathHash)) {
        throw new DevDbError("Repository file path hash is invalid.", undefined, "invalid");
      }
      return {
        op: "put",
        key: `repo_files:${pathHash}`,
        blob: JSON.stringify(record)
      };
    });
    const result = await this.requestJson("POST", "/entities/batch", { operations }, signal);
    if (!isRecord(result) || result.success !== true ||
        result.total !== records.length || result.succeeded !== records.length ||
        result.failed !== 0) {
      throw new DevDbError(
        "DevDB did not atomically confirm the repository file batch.",
        undefined,
        "invalid"
      );
    }
  }

  async writeReviewedChat(
    document: Record<string, unknown>,
    signal?: AbortSignal
  ): Promise<void> {
    const id = document.id;
    if (typeof id !== "string" || !/^chat:[0-9a-f]{64}$/.test(id)) {
      throw new DevDbError("Reviewed chat ID is invalid.", undefined, "invalid");
    }
    const result = await this.requestJson("POST", "/entities/batch", {
      operations: [{
        op: "put",
        key: `chats:${id.slice(5)}`,
        blob: JSON.stringify(document)
      }]
    }, signal);
    if (!isRecord(result) || result.success !== true ||
        result.total !== 1 || result.succeeded !== 1 || result.failed !== 0) {
      throw new DevDbError(
        "DevDB did not atomically confirm the reviewed chat write.",
        undefined,
        "invalid"
      );
    }
  }

  async writePrSnapshots(
    records: Array<Record<string, unknown>>,
    signal?: AbortSignal
  ): Promise<void> {
    if (records.length < 1 || records.length > 100) {
      throw new DevDbError("PR snapshot batch is invalid.", undefined, "invalid");
    }
    const operations = records.map(record => {
      const id = record.id;
      if (typeof id !== "string" ||
          !/^pr_(?:file|commit)_set:[1-9][0-9]{0,18}$/.test(id)) {
        throw new DevDbError("PR snapshot ID is invalid.", undefined, "invalid");
      }
      const number = id.slice(id.indexOf(":") + 1);
      const collection = id.startsWith("pr_file_set:") ? "pr_file_sets" : "pr_commit_sets";
      return {
        op: "put",
        key: `${collection}:${number}`,
        blob: JSON.stringify(record)
      };
    });
    const result = await this.requestJson("POST", "/entities/batch", { operations }, signal);
    if (!isRecord(result) || result.success !== true ||
        result.total !== records.length || result.succeeded !== records.length ||
        result.failed !== 0) {
      throw new DevDbError(
        "DevDB did not atomically confirm the PR snapshot batch.",
        undefined,
        "invalid"
      );
    }
  }

  async countBootstrapEntities(
    table: "issues" | "prs",
    signal?: AbortSignal
  ): Promise<number> {
    if (!BOOTSTRAP_TABLES.has(table)) {
      throw new DevDbError("Bootstrap collection is invalid.", undefined, "invalid");
    }
    const result = await this.requestJson("POST", "/query/aql", {
      query: `FOR entity IN ${table} RETURN 1`,
      allow_full_scan: true
    }, signal);
    if (!isRecord(result) || !Array.isArray(result.result) ||
        !Number.isSafeInteger(result.count) || (result.count as number) < 0 ||
        result.result.length !== result.count ||
        !result.result.every(value => value === 1)) {
      throw new DevDbError(`DevDB did not return a valid ${table} collection count.`, undefined, "invalid");
    }
    return result.count as number;
  }

  async readEntity(table: string, number: number): Promise<Record<string, unknown>> {
    if (!ENTITY_TABLES.has(table)) {
      throw new DevDbError("Entity table is not allowed.", undefined, "invalid");
    }
    if (!Number.isSafeInteger(number) || number < 1) {
      throw new DevDbError("Entity number must be a positive safe integer.", undefined, "invalid");
    }
    return this.getEntity(table, number, table === "issues", ENTITY_TOOL_RESPONSE_BYTES);
  }

  async readEntities(
    table: string,
    numbers: number[]
  ): Promise<Array<{ number: number; entity: Record<string, unknown> }>> {
    if (!ENTITY_TABLES.has(table)) {
      throw new DevDbError("Entity table is not allowed.", undefined, "invalid");
    }
    if (!Array.isArray(numbers) || numbers.length < 1 || numbers.length > ENTITY_BATCH_MAX_ITEMS ||
        !numbers.every((number) => Number.isSafeInteger(number) && number > 0)) {
      throw new DevDbError(
        `Entity batch must contain 1-${ENTITY_BATCH_MAX_ITEMS} positive safe integer IDs.`,
        undefined,
        "invalid"
      );
    }
    if (new Set(numbers).size !== numbers.length) {
      throw new DevDbError("Entity batch IDs must be unique.", undefined, "invalid");
    }

    const deadline = performance.now() + this.timeoutMs;
    const entities: Array<{ number: number; entity: Record<string, unknown> }> = [];
    for (const number of numbers) {
      const requestTimeoutMs = Math.ceil(deadline - performance.now());
      if (requestTimeoutMs <= 0) {
        throw new DevDbError("DevDB entity batch exceeded the total request timeout.");
      }
      const entity = await this.getEntity(
        table,
        number,
        table === "issues",
        ENTITY_TOOL_RESPONSE_BYTES,
        requestTimeoutMs
      );
      entities.push({ number, entity });
    }
    return entities;
  }

  async tracePullRequest(
    number: number,
    offset = 0,
    limit = 20
  ): Promise<PRTrace | MissingPRTrace> {
    validateTraceInput(number, offset, limit);

    let pr: Record<string, unknown>;
    try {
      pr = await this.getEntity("prs", number);
    } catch (error) {
      if (isNotFound(error)) {
        return {
          status: "not_imported",
          number,
          message: "PR metadata is not imported; this does not mean the PR is empty or missing on GitHub."
        };
      }
      throw error;
    }
    validatePRDocument(pr, number);

    const [files, commits] = await Promise.all([
      this.getSnapshot("pr_file_sets", number, "file", offset, limit),
      this.getSnapshot("pr_commit_sets", number, "commit", offset, limit)
    ]);
    const snapshotsMatch =
      files.status === "stored_snapshot" && commits.status === "stored_snapshot"
        ? files.head_sha === commits.head_sha && files.base_sha === commits.base_sha
        : null;

    return {
      status: "available",
      pr: {
        id: pr.id as string,
        number,
        title: pr.title as string,
        url: pr.url as string
      },
      issue_links: pr.fixes as string[],
      issue_links_source: "parsed_closing_references_only",
      files,
      commits,
      snapshots_match: snapshotsMatch,
      freshness: "not_checked_against_github"
    };
  }

  async analyzePrPathScope(number: number): Promise<PRPathScope> {
    if (!Number.isSafeInteger(number) || number < 1) {
      throw new DevDbError("number must be a positive safe integer.");
    }

    let snapshot: Record<string, unknown>;
    try {
      snapshot = await this.getEntity("pr_file_sets", number, true);
    } catch (error) {
      if (isNotFound(error)) {
        return unverifiablePRPathScope(number, "snapshot_not_imported");
      }
      if (error instanceof DevDbError && error.kind === "invalid") {
        return unverifiablePRPathScope(number, "snapshot_invalid_or_over_limit");
      }
      throw error;
    }
    return summarizePRFileSnapshot(snapshot, number);
  }

  async graphTraverse(startVertex: string, maxDepth = 1): Promise<Record<string, unknown>> {
    const capabilities = await this.get("/api/capabilities");
    const devdbMcp = isRecord(capabilities) && isRecord(capabilities.devdb_mcp)
      ? capabilities.devdb_mcp
      : undefined;
    if (!devdbMcp ||
        devdbMcp.graph_traversal_contract_version !== 1) {
      throw new DevDbError(
        "DevDB graph traversal is unavailable for this backend; required traversal contract version 1 was not advertised."
      );
    }
    validateGraphVertex(startVertex);
    if (!Number.isSafeInteger(maxDepth) || maxDepth < 0 || maxDepth > GRAPH_MAX_DEPTH) {
      throw new DevDbError(`max_depth must be an integer from 0 to ${GRAPH_MAX_DEPTH}.`);
    }
    const result = await this.requestJson("POST", "/graph/traverse", {
      start_vertex: startVertex,
      max_depth: maxDepth
    });
    if (!isRecord(result) || result.start_vertex !== startVertex ||
        result.max_depth !== maxDepth || !Array.isArray(result.visited) ||
        !result.visited.every((value: unknown) =>
          typeof value === "string" && isValidGraphVertex(value)) ||
        result.visited_count !== result.visited.length) {
      throw new DevDbError("Graph traversal response is invalid.", undefined, "invalid");
    }
    return result;
  }

  async readRepositoryFile(path: string): Promise<Record<string, unknown>> {
    validateRepositoryPath(path);
    const hash = createHash("sha256").update(path, "utf8").digest("hex");
    const result = await this.get(
      `/entities/repo_files:${hash}`, false, MAX_RESPONSE_BYTES,
      this.timeoutMs
    );
    if (!isRecord(result) || typeof result.blob !== "string") {
      throw new DevDbError(`${path}: invalid repository snapshot response.`, undefined, "invalid");
    }
    let document: unknown;
    try {
      document = JSON.parse(result.blob);
    } catch {
      throw new DevDbError(`${path}: invalid repository snapshot JSON.`, undefined, "invalid");
    }
    if (!isRecord(document) || document.id !== `file:${hash}` ||
        document.root_id !== undefined && typeof document.root_id !== "string" ||
        document.path_hash !== hash || document.path !== path ||
        typeof document.content_hash !== "string" ||
        !/^[0-9a-f]{64}$/.test(document.content_hash) ||
        typeof document.content !== "string" ||
        document.deleted !== false) {
      throw new DevDbError(`${path}: invalid or deleted repository snapshot.`, undefined, "invalid");
    }
    const actual = createHash("sha256")
      .update(document.content, "utf8").digest("hex");
    if (actual !== document.content_hash) {
      const bomActual = createHash("sha256")
        .update(Buffer.concat([
          Buffer.from([0xef, 0xbb, 0xbf]),
          Buffer.from(document.content, "utf8")
        ])).digest("hex");
      if (bomActual !== document.content_hash) {
        throw new DevDbError(`${path}: repository snapshot content hash mismatch.`, undefined, "invalid");
      }
    }
    const contentBytes = Buffer.byteLength(document.content, "utf8");
    const outputCandidate = JSON.stringify(document);
    if (Buffer.byteLength(outputCandidate, "utf8") <= ENTITY_TOOL_RESPONSE_BYTES) {
      return {
        ...document,
        content_bytes: contentBytes,
        content_omitted: false
      };
    }
    const { content: _content, ...metadata } = document;
    return {
      ...metadata,
      content: null,
      content_bytes: contentBytes,
      content_omitted: true,
      content_omission_reason: "content_exceeds_mcp_output_limit"
    };
  }

  async readBoundedQuery(
    operation: "count" | "page_numbers",
    collection: string,
    offset = 0,
    limit = 100
  ): Promise<Record<string, unknown>> {
    if (!READ_QUERY_COLLECTIONS.has(collection)) {
      throw new DevDbError("collection is not allowlisted for bounded reads.");
    }
    if (operation !== "count" && operation !== "page_numbers") {
      throw new DevDbError("operation is not allowlisted for bounded reads.");
    }
    if (!Number.isSafeInteger(offset) || offset < 0 || offset > QUERY_MAX_OFFSET) {
      throw new DevDbError(`offset must be an integer from 0 to ${QUERY_MAX_OFFSET}.`);
    }
    if (!Number.isSafeInteger(limit) || limit < 1 || limit > QUERY_MAX_LIMIT) {
      throw new DevDbError(`limit must be an integer from 1 to ${QUERY_MAX_LIMIT}.`);
    }
    if (operation === "page_numbers" && !READ_QUERY_NUMERIC_COLLECTIONS.has(collection)) {
      throw new DevDbError("page_numbers requires a numeric-key collection.");
    }
    const query = operation === "count"
      ? `FOR d IN ${collection} COLLECT AGGREGATE n = COUNT(1) RETURN n`
      : `FOR d IN ${collection} LIMIT ${offset}, ${limit} RETURN d.number`;
    const result = await this.requestJson("POST", "/query/aql", {
      query,
      // This client never accepts arbitrary AQL. The fixed allowlisted query
      // above may use a bounded server scan to produce a count or numeric page.
      allow_full_scan: true
    });
    if (!isRecord(result) || result.table !== collection) {
      throw new DevDbError("Bounded DevDB query response is invalid.", undefined, "invalid");
    }
    if (operation === "count") {
      if (!Array.isArray(result.groups)) {
        throw new DevDbError("Bounded aggregate count response is invalid.", undefined, "invalid");
      }
      if (result.groups.length === 0) {
        return {
          operation,
          collection,
          count: 0,
          query_contract: "fixed_allowlisted_aggregate"
        };
      }
      if (result.groups.length !== 1 || !isRecord(result.groups[0]) ||
          !Number.isSafeInteger(result.groups[0].n) ||
          (result.groups[0].n as number) < 0) {
        throw new DevDbError("Bounded aggregate count response is invalid.", undefined, "invalid");
      }
      return {
        operation,
        collection,
        count: result.groups[0].n,
        query_contract: "fixed_allowlisted_aggregate"
      };
    }
    if (!Number.isSafeInteger(result.count) || !Array.isArray(result.result) ||
        result.count !== result.result.length ||
        result.result.length > limit ||
        !result.result.every((value: unknown) =>
          Number.isSafeInteger(value) && (value as number) >= 1)) {
      throw new DevDbError("Bounded numeric page response is invalid.", undefined, "invalid");
    }
    return {
      operation,
      collection,
      offset,
      limit,
      count: result.count,
      numbers: result.result,
      ordering: "unordered"
    };
  }

  async hybridReadiness(): Promise<Record<string, unknown>> {
    const [capabilities, config] = await Promise.all([
      this.get("/api/capabilities"),
      this.get("/vector/index/config")
    ]);
    if (!isRecord(capabilities) || !isRecord(config)) {
      throw new DevDbError("Hybrid readiness response is invalid.", undefined, "invalid");
    }
    return {
      status: "diagnostic_only",
      search_enabled: false,
      reason: "Vector and hybrid execution remain disabled until server-side model identity, dimensions, chunking/index generation, and backend compatibility are verified.",
      capabilities,
      index_config: config
    };
  }

    async scanIssuePrs(number: number, offset = 0, limit = 20): Promise<IssueScan> {
      if (!Number.isSafeInteger(number) || number < 1) {
        throw new DevDbError("number must be a positive safe integer.");
      }
      if (!Number.isSafeInteger(offset) || offset < 0 || offset > SCAN_MAX_OFFSET) {
        throw new DevDbError("offset must be an integer from 0 to 10000.");
      }
      if (!Number.isSafeInteger(limit) || limit < 1 || limit > SCAN_MAX_LIMIT) {
        throw new DevDbError("limit must be an integer from 1 to 50.");
      }
      if (this.token || new URL(this.baseUrl).hostname.toLowerCase() === "localhost") {
        throw new DevDbError("Issue scanning requires credential-free numeric loopback.");
      }

      const body = JSON.stringify({
        query: `FOR p IN prs LIMIT ${offset}, ${limit} RETURN {number:p.number,fixes:p.fixes}`,
        allow_full_scan: true
      });
      let response: Response;
      try {
        response = await this.fetchImpl(`${this.baseUrl}/query/aql`, {
          method: "POST",
          headers: { Accept: "application/json", "Content-Type": "application/json" },
          body,
          credentials: "omit",
          redirect: "manual",
          signal: AbortSignal.timeout(this.timeoutMs)
        });
      } catch {
        throw new DevDbError("AQL scan request failed or timed out.");
      }
      if (response.status !== 200) {
        void response.body?.cancel().catch(() => undefined);
        throw new DevDbError(`AQL scan request failed (HTTP ${response.status}).`, response.status);
      }
      const text = await readBoundedBody(response, "/query/aql", ISSUE_RESPONSE_BYTES, true, "POST");
      let payload: unknown;
      try {
        payload = parseStrictJson(text, "count");
      } catch {
        throw new DevDbError("AQL scan response is invalid JSON.");
      }
      if (!isRecord(payload) || payload.table !== "prs" || !Array.isArray(payload.result) ||
          !Number.isSafeInteger(payload.count) || payload.count !== payload.result.length ||
          payload.result.length > limit ||
          (Object.hasOwn(payload, "entities") && !isDeepStrictEqual(payload.entities, payload.result))) {
        throw new DevDbError("AQL scan response has an invalid envelope.");
      }
      const counts = new Map<number, number>();
      const rows: IssueScan["candidates"] = payload.result.map((value: unknown, index: number) => {
        const prNumber = isRecord(value) ? value.number : undefined;
        if (!Number.isSafeInteger(prNumber) || (prNumber as number) < 1) {
          return { position_in_page: index, status: "unverifiable", reason: "invalid_pr_number" };
        }
        const validNumber = prNumber as number;
        counts.set(validNumber, (counts.get(validNumber) ?? 0) + 1);
        let fixes = (value as Record<string, unknown>).fixes;
        if (fixes === undefined || fixes === null) {
          return { position_in_page: index, number: validNumber, status: "unverifiable", reason: "missing_or_null_fixes" };
        }
        try {
          fixes = decodeStoredArray(fixes);
        } catch {
          return { position_in_page: index, number: validNumber, status: "unverifiable", reason: "invalid_fixes" };
        }
        if (!validFixes(fixes)) {
          return { position_in_page: index, number: validNumber, status: "unverifiable", reason: "invalid_fixes" };
        }
        return { position_in_page: index, number: validNumber,
          status: fixes.includes(`issue:${number}`) ? "matched" : "not_matched" };
      });
      for (const row of rows) {
        if (row.number !== undefined && (counts.get(row.number) ?? 0) > 1) {
          row.status = "unverifiable";
          row.reason = "duplicate_pr_number";
        }
      }
      return {
        status: rows.length > 0 && rows.every((row) => row.status !== "unverifiable") ? "partial" : "unverifiable",
        coverage: "single_unordered_page_only",
        global_completeness: "not_established",
        user_notice: "This is a partial, single-page scan. Overall completeness and GitHub freshness are not established; a missing match does not prove that no PR references this issue.",
        issue_existence: "not_checked",
        evidence: "parsed_closing_references_only",
        freshness: "not_checked_against_github",
        snapshot: "not_atomic_page_order_not_stable",
        server_scan_bound: "limit_applied_after_fetch",
        interpretation: "Never infer absence of links from this page or an unverifiable result.",
        issue_number: number,
        diagnostic: rows.some((row) => row.reason === "missing_or_null_fixes")
          ? "missing_or_null_fixes_may_indicate_old_runtime_or_invalid_record" : null,
        offset, limit, returned_rows: rows.length,
        suggested_next_offset: rows.length === limit && offset + limit <= SCAN_MAX_OFFSET ? offset + limit : null,
        empty_page_projection: rows.length === 0 ? "not_observed" : null,
        candidates: rows
      };
    }

  async suggestIssuePrs(number: number, limit = 10): Promise<IssueCandidateSearch> {
    if (!Number.isSafeInteger(number) || number < 1) {
      throw new DevDbError("number must be a positive safe integer.");
    }
    if (!Number.isSafeInteger(limit) || limit < 1 || limit > 20) {
      throw new DevDbError("limit must be an integer from 1 to 20.");
    }
    if (this.token || new URL(this.baseUrl).hostname.toLowerCase() === "localhost") {
      throw new DevDbError("Issue candidate search requires credential-free numeric loopback.");
    }

    let issue: Record<string, unknown>;
    try {
      issue = await this.getEntity("issues", number, true);
    } catch (error) {
      if (!isNotFound(error)) {
        throw new DevDbError("issue entity could not be read or is invalid.");
      }
      return {
        status: "issue_not_imported",
        candidate_generation: "bm25_pr_title_index_using_stored_issue_title",
        coverage: "indexed_pr_title_top_n_only",
        global_completeness: "not_established",
        freshness: "not_checked_against_github",
        snapshot: "not_atomic_issue_search_and_entity_reads",
        issue_number: number,
        selected_scan_complete: false,
        candidates: []
      };
    }
    const metadata = traceMetadata(issue, "issues", number);
    if (!metadata) {
      throw new DevDbError("issue entity has invalid metadata.");
    }
    if (metadata.title.trim().length === 0) {
      return {
        status: "unsearchable_issue_title",
        candidate_generation: "bm25_pr_title_index_using_stored_issue_title",
        coverage: "indexed_pr_title_top_n_only",
        global_completeness: "not_established",
        freshness: "not_checked_against_github",
        snapshot: "not_atomic_issue_search_and_entity_reads",
        issue_number: number,
        selected_scan_complete: false,
        candidates: []
      };
    }

    let response: Response;
    try {
      response = await this.fetchImpl(`${this.baseUrl}/search/fulltext`, {
        method: "POST",
        headers: { Accept: "application/json", "Content-Type": "application/json" },
        body: JSON.stringify({ table: "prs", column: "title", query: metadata.title, limit }),
        credentials: "omit",
        redirect: "manual",
        signal: AbortSignal.timeout(this.timeoutMs)
      });
    } catch {
      throw new DevDbError("Indexed PR-title search failed or timed out; no AQL fallback was attempted.");
    }
    if (response.status !== 200) {
      void response.body?.cancel().catch(() => undefined);
      throw new DevDbError(
        `Indexed PR-title search failed (HTTP ${response.status}); no AQL fallback was attempted.`,
        response.status
      );
    }
    const text = await readBoundedBody(response, "/search/fulltext", ISSUE_RESPONSE_BYTES, true, "POST");
    let payload: unknown;
    try {
      payload = parseStrictJson(text, "count");
    } catch {
      throw new DevDbError("Indexed PR-title search response is invalid JSON.");
    }
    if (!isRecord(payload) || payload.table !== "prs" || payload.column !== "title" ||
        payload.query !== metadata.title || !Array.isArray(payload.results) ||
        !Number.isSafeInteger(payload.count) || payload.count !== payload.results.length ||
        payload.results.length > limit) {
      throw new DevDbError("Indexed PR-title search response has an invalid envelope.");
    }

    const candidateNumbers: number[] = [];
    const scores: number[] = [];
    const seen = new Set<number>();
    for (const hit of payload.results) {
      if (!isRecord(hit) || typeof hit.pk !== "string" ||
          !/^[1-9][0-9]{0,15}$/.test(hit.pk) || !Number.isFinite(hit.score)) {
        throw new DevDbError("Indexed PR-title search returned an invalid candidate.");
      }
      const candidate = Number(hit.pk);
      if (!Number.isSafeInteger(candidate) || seen.has(candidate)) {
        throw new DevDbError("Indexed PR-title search returned an invalid or duplicate PR candidate.");
      }
      seen.add(candidate);
      candidateNumbers.push(candidate);
      scores.push(hit.score as number);
    }

    const common = {
      candidate_generation: "bm25_pr_title_index_using_stored_issue_title" as const,
      coverage: "indexed_pr_title_top_n_only" as const,
      global_completeness: "not_established" as const,
      freshness: "not_checked_against_github" as const,
      snapshot: "not_atomic_issue_search_and_entity_reads" as const,
      issue_number: number,
      limit,
      returned_candidates: candidateNumbers.length,
      interpretation: "Title matches are suggestions only. Exact stored closing references are checked only for candidates whose reads validate; no result proves that no PR references this issue."
    };
    if (candidateNumbers.length === 0) {
      return {
        ...common,
        status: "no_title_candidates",
        selected_scan_complete: false,
        reference_evidence: "parsed_closing_references_only",
        candidates: []
      };
    }

    const checked = await this.traceIssue(number, candidateNumbers);
    const candidates = checked.candidates.map((candidate, index) => ({
      ...candidate,
      title_score: scores[index]
    }));
    return {
      ...common,
      status: checked.selected_scan_complete ? "partial" : "unverifiable",
      issue_status: checked.issue.status,
      selected_scan_complete: checked.selected_scan_complete,
      reference_evidence: checked.evidence,
      candidates
    };
  }

  async traceIssue(number: number, candidates: number[]): Promise<IssueTrace> {
    if (!Number.isSafeInteger(number) || number <= 0) {
      throw new DevDbError("number must be a positive safe integer.");
    }
    if (!Array.isArray(candidates) || candidates.length < 1 || candidates.length > 20 ||
        !Array.from(candidates).every((candidate) => Number.isSafeInteger(candidate) && candidate > 0) ||
        new Set(candidates).size !== candidates.length) {
      throw new DevDbError("pr_numbers must contain 1 to 20 distinct positive safe integers.");
    }
    let issue: Record<string, unknown> | undefined;
    try {
      issue = await this.getEntity("issues", number, true);
    } catch (error) {
      if (!isNotFound(error)) {
        throw new DevDbError("issue entity could not be read or is invalid.");
      }
    }
    const metadata = issue && traceMetadata(issue, "issues", number);
    if (issue && !metadata) {
      throw new DevDbError("issue entity has invalid metadata.");
    }

    const results: IssueTrace["candidates"] = [];
    let stopped = false;
    for (const candidate of candidates) {
      if (stopped) {
        results.push({ number: candidate, status: "not_checked" });
        continue;
      }
      let pr: Record<string, unknown>;
      try {
        pr = await this.getEntity("prs", candidate, true);
      } catch (error) {
        const status = isNotFound(error) ? "not_imported"
          : error instanceof DevDbError && error.kind === "invalid" ? "invalid" : "read_error";
        results.push({ number: candidate, status });
        stopped = status === "read_error";
        continue;
      }
      const prMetadata = traceMetadata(pr, "prs", candidate);
      const fixes = pr.fixes;
      if (!prMetadata || !validFixes(fixes)) {
        results.push({ number: candidate, status: "invalid" });
      } else if (fixes.includes(`issue:${number}`)) {
        results.push({ number: candidate, status: "matched", pr: prMetadata });
      } else {
        results.push({ number: candidate, status: "not_matched" });
      }
    }
    return {
      issue: metadata ? { status: "stored_metadata", metadata } : { status: "not_imported" },
      coverage: "caller_selected_only",
      selected_scan_complete: results.every((row) => row.status === "matched" || row.status === "not_matched"),
      evidence: "parsed_closing_references_only",
      freshness: "not_checked_against_github",
      candidates: results
    };
  }

  private async getSnapshot(
    table: "pr_file_sets",
    number: number,
    kind: "file",
    offset: number,
    limit: number
  ): Promise<Snapshot<FileSnapshotItem>>;
  private async getSnapshot(
    table: "pr_commit_sets",
    number: number,
    kind: "commit",
    offset: number,
    limit: number
  ): Promise<Snapshot<string>>;
  private async getSnapshot(
    table: "pr_file_sets" | "pr_commit_sets",
    number: number,
    kind: "file" | "commit",
    offset: number,
    limit: number
  ): Promise<Snapshot<FileSnapshotItem> | Snapshot<string>> {
    let document: Record<string, unknown>;
    try {
      document = await this.getEntity(table, number);
    } catch (error) {
      if (isNotFound(error)) {
        return { status: "not_imported" };
      }
      throw error;
    }

    const isFileSet = kind === "file";
    const field = isFileSet ? "files" : "commits";
    const countField = isFileSet ? "file_count" : "commit_count";
    const completeField = `${field}_complete`;
    const items = document[field];
    if (
      document.id !== `pr_${kind}_set:${number}` ||
      document.number !== number ||
      document.repository !== "makr-code/ThemisDB" ||
      document.pr !== `pr:${number}` ||
      document[completeField] !== true ||
      !Array.isArray(items) ||
      !Number.isInteger(document[countField]) ||
      document[countField] !== items.length ||
      !isSha(document.head_sha) ||
      !isSha(document.base_sha)
    ) {
      throw new DevDbError(`${table}:${number}: invalid or incomplete stored snapshot.`);
    }

    if (isFileSet) {
      for (const item of items) {
        if (
          !isRecord(item) ||
          typeof item.path !== "string" ||
          item.path.length === 0 ||
          typeof item.status !== "string" ||
          item.status.length === 0 ||
          ("previous_path" in item &&
            (typeof item.previous_path !== "string" || item.previous_path.length === 0)) ||
          (item.status === "renamed" && !("previous_path" in item))
        ) {
          throw new DevDbError(`${table}:${number}: invalid snapshot items.`);
        }
      }
    } else if (!items.every(isSha) || new Set(items).size !== items.length) {
      throw new DevDbError(`${table}:${number}: invalid snapshot items.`);
    }

    return {
      status: "stored_snapshot",
      head_sha: document.head_sha,
      base_sha: document.base_sha,
      total: items.length,
      offset,
      limit,
      items: items.slice(offset, offset + limit)
    } as Snapshot<FileSnapshotItem> | Snapshot<string>;
  }

  private async getEntity(
    table: string,
    number: number,
    issueMode = false,
    maxResponseBytes?: number,
    requestTimeoutMs?: number
  ): Promise<Record<string, unknown>> {
    const result = await this.get(
      `/entities/${table}:${number}`,
      issueMode,
      maxResponseBytes,
      requestTimeoutMs
    );
    if (!isRecord(result) || typeof result.blob !== "string") {
      throw new DevDbError(`${table}:${number}: invalid entity response.`, undefined, "invalid");
    }
    let document: unknown;
    try {
      document = issueMode ? parseStrictJson(result.blob, true) : JSON.parse(result.blob);
    } catch {
      throw new DevDbError(`${table}:${number}: invalid entity JSON.`, undefined, "invalid");
    }
    if (!isRecord(document)) {
      throw new DevDbError(`${table}:${number}: entity document is not an object.`, undefined, "invalid");
    }
    const arrayField = table === "prs" ? "fixes"
      : table === "pr_file_sets" ? "files"
      : table === "pr_commit_sets" ? "commits" : undefined;
    if (arrayField && typeof document[arrayField] === "string") {
      try {
        document[arrayField] = decodeStoredArray(document[arrayField]);
      } catch {
        throw new DevDbError(`${table}:${number}: invalid encoded ${arrayField} array.`, undefined, "invalid");
      }
    }
    return document;
  }

  private async get(
    path: string,
    issueMode = false,
    maxResponseBytes = issueMode ? ISSUE_RESPONSE_BYTES : MAX_RESPONSE_BYTES,
    requestTimeoutMs = this.timeoutMs,
    signal?: AbortSignal
  ): Promise<unknown> {
    const headers: Record<string, string> = { Accept: "application/json" };
    if (this.token) {
      headers.Authorization = `Bearer ${this.token}`;
    }

    let response: Response;
    try {
      response = await this.fetchImpl(`${this.baseUrl}${path}`, {
        method: "GET",
        headers,
        redirect: "manual",
        signal: combineSignals(signal, requestTimeoutMs)
      });
    } catch {
      throw new DevDbError(`DevDB request failed or timed out at ${this.baseUrl}.`);
    }
    if (response.status >= 300 && response.status < 400) {
      void response.body?.cancel().catch(() => undefined);
      throw new DevDbError(`DevDB refused HTTP redirect for GET ${path}.`, response.status);
    }
    if (!response.ok) {
      void response.body?.cancel().catch(() => undefined);
      throw new DevDbError(`HTTP ${response.status} GET ${path}.`, response.status);
    }

    const body = await readBoundedBody(response, path, maxResponseBytes, issueMode);
    try {
      return issueMode ? parseStrictJson(body, false) : body.length > 0 ? JSON.parse(body) : {};
    } catch {
      throw new DevDbError(`DevDB returned invalid JSON for GET ${path}.`, undefined, "invalid");
    }
  }

  private async requestJson(
    method: "POST" | "PUT",
    path: string,
    body: unknown,
    signal?: AbortSignal
  ): Promise<unknown> {
    const headers: Record<string, string> = {
      Accept: "application/json",
      "Content-Type": "application/json"
    };
    if (this.token) {
      headers.Authorization = `Bearer ${this.token}`;
    }
    let response: Response;
    try {
      response = await this.fetchImpl(`${this.baseUrl}${path}`, {
        method,
        headers,
        body: JSON.stringify(body),
        redirect: "manual",
        signal: combineSignals(signal, this.timeoutMs)
      });
    } catch (error) {
      if (signal?.aborted) throw error;
      throw new DevDbError(`DevDB request failed or timed out at ${this.baseUrl}.`);
    }
    if (response.status >= 300 && response.status < 400) {
      void response.body?.cancel().catch(() => undefined);
      throw new DevDbError(`DevDB refused HTTP redirect for ${method} ${path}.`, response.status);
    }
    if (!response.ok) {
      void response.body?.cancel().catch(() => undefined);
      throw new DevDbError(`HTTP ${response.status} ${method} ${path}.`, response.status);
    }
    const text = await readBoundedBody(response, path, MAX_RESPONSE_BYTES, false, method);
    try {
      return text.length > 0 ? JSON.parse(text) : {};
    } catch {
      throw new DevDbError(`DevDB returned invalid JSON for ${method} ${path}.`, undefined, "invalid");
    }
  }

  private async readNamedManifest(
    key: string,
    signal?: AbortSignal
  ): Promise<Record<string, unknown> | null> {
    let result: unknown;
    try {
      result = await this.get(
        `/entities/${key}`, false, MAX_RESPONSE_BYTES, this.timeoutMs, signal
      );
    } catch (error) {
      if (error instanceof DevDbError && error.statusCode === 404) return null;
      throw error;
    }
    if (!isRecord(result) || typeof result.blob !== "string") {
      throw new DevDbError(`${key}: invalid manifest response.`, undefined, "invalid");
    }
    try {
      const parsed = JSON.parse(result.blob);
      if (!isRecord(parsed)) throw new Error("not an object");
      return parsed;
    } catch {
      throw new DevDbError(`${key}: invalid manifest JSON.`, undefined, "invalid");
    }
  }
}

function combineSignals(signal: AbortSignal | undefined, timeoutMs: number): AbortSignal {
  const timeout = AbortSignal.timeout(timeoutMs);
  return signal ? AbortSignal.any([signal, timeout]) : timeout;
}

function isValidGraphVertex(value: string): boolean {
  return value.length > 0 &&
    Buffer.byteLength(value, "utf8") <= 1_024 &&
    !/[\u0000-\u001f\u007f]/.test(value);
}

function validateGraphVertex(value: string): void {
  if (!isValidGraphVertex(value)) {
    throw new DevDbError("start_vertex must be a non-empty graph vertex identifier of at most 1024 bytes without control characters.");
  }
}

function validateRepositoryPath(value: string): void {
  if (typeof value !== "string" || value.length === 0 ||
      Buffer.byteLength(value, "utf8") > REPOSITORY_PATH_MAX_BYTES ||
      value.includes("\\") || value.startsWith("/") ||
      /[\u0000-\u001f\u007f]/.test(value)) {
    throw new DevDbError("path must be a bounded repository-relative POSIX path.");
  }
  const components = value.split("/");
  if (components.some(component =>
      component === "" || component === "." || component === "..")) {
    throw new DevDbError("path must not contain empty, dot or parent components.");
  }
}

function unverifiablePRPathScope(number: number, reason: string): PRPathScope {
  return {
    status: "unverifiable",
    pr_number: number,
    scope: "one caller-selected PR's stored pr_file_sets snapshot only",
    path_unit: "distinct file.path values plus previous_path values on rename records; both rename endpoints count and duplicate paths count once",
    path_rules: PR_PATH_SCOPE_RULES,
    reason,
    global_completeness: "not_established",
    freshness: "not_checked_against_github"
  };
}

function isValidPRScopePath(value: unknown): value is string {
  if (typeof value !== "string" || value.length === 0 || value.startsWith("/") || value.includes("\\") ||
      /[\u0000-\u001f\u007f]/.test(value) || Buffer.byteLength(value, "utf8") > PR_PATH_SCOPE_MAX_PATH_BYTES ||
      value.split("/").some((part) => part === "" || part === "." || part === "..")) {
    return false;
  }
  for (const character of value) {
    const code = character.codePointAt(0)!;
    if (code >= 0xd800 && code <= 0xdfff) return false;
  }
  return true;
}

function summarizePRFileSnapshot(snapshot: Record<string, unknown>, number: number): PRPathScope {
  if (snapshot.id !== `pr_file_set:${number}` || !Number.isSafeInteger(snapshot.number) ||
      snapshot.number !== number || snapshot.repository !== "makr-code/ThemisDB" ||
      snapshot.pr !== `pr:${number}` || !isSha(snapshot.head_sha) || !isSha(snapshot.base_sha)) {
    return unverifiablePRPathScope(number, "snapshot_metadata_invalid");
  }
  if (snapshot.files_complete !== true) {
    return unverifiablePRPathScope(number, "snapshot_not_marked_complete");
  }
  const files = snapshot.files;
  const fileCount = snapshot.file_count;
  if (!Array.isArray(files) || !Number.isSafeInteger(fileCount) || fileCount !== files.length) {
    return unverifiablePRPathScope(number, "snapshot_file_count_mismatch");
  }
  if (files.length > PR_PATH_SCOPE_MAX_FILES) {
    return unverifiablePRPathScope(number, "snapshot_exceeds_supported_file_limit");
  }

  const currentPaths = new Map<string, Set<string>>();
  const touchedPaths = new Set<string>();
  const validStatuses = new Set(["added", "removed", "modified", "renamed"]);
  for (const value of files) {
    if (!isRecord(value) || Object.keys(value).some((key) => !["path", "status", "previous_path"].includes(key)) ||
        typeof value.status !== "string" || !validStatuses.has(value.status) ||
        !isValidPRScopePath(value.path) ||
        ("previous_path" in value && !isValidPRScopePath(value.previous_path)) ||
        ("previous_path" in value && value.status !== "renamed") ||
        (value.status === "renamed" && !("previous_path" in value))) {
      return unverifiablePRPathScope(number, "snapshot_file_entry_invalid");
    }
    const previousStatuses = currentPaths.get(value.path) ?? new Set<string>();
    if (previousStatuses.size > 0 &&
        (previousStatuses.has(value.status) ||
         !(previousStatuses.size === 1 &&
           ((previousStatuses.has("added") && value.status === "removed") ||
            (previousStatuses.has("removed") && value.status === "added"))))) {
      return unverifiablePRPathScope(number, "snapshot_file_entry_invalid");
    }
    previousStatuses.add(value.status);
    currentPaths.set(value.path, previousStatuses);
    touchedPaths.add(value.path);
    if ("previous_path" in value) touchedPaths.add(value.previous_path as string);
  }
  if ("changed_path_count" in snapshot &&
      (!Number.isSafeInteger(snapshot.changed_path_count) || snapshot.changed_path_count !== currentPaths.size)) {
    return unverifiablePRPathScope(number, "snapshot_changed_path_count_mismatch");
  }

  return {
    status: "observed",
    pr_number: number,
    scope: "one caller-selected PR's stored pr_file_sets snapshot only",
    path_unit: "distinct file.path values plus previous_path values on rename records; both rename endpoints count and duplicate paths count once",
    path_rules: PR_PATH_SCOPE_RULES,
    unique_paths_examined: touchedPaths.size,
    path_counts: {
      src_paths: [...touchedPaths].filter((path) => path.startsWith("src/")).length,
      tests_paths: [...touchedPaths].filter((path) => path.startsWith("tests/")).length,
      docs_markdown_paths: [...touchedPaths].filter((path) =>
        path.startsWith("docs/") && (path.endsWith(".md") || path.endsWith(".markdown"))).length
    },
    snapshot: {
      status: "declared_complete_and_metadata_consistent",
      head_sha: snapshot.head_sha,
      base_sha: snapshot.base_sha
    },
    global_completeness: "not_established",
    freshness: "not_checked_against_github"
  };
}

function traceMetadata(document: Record<string, unknown>, table: "issues" | "prs", number: number): TraceMetadata | undefined {
  const kind = table === "issues" ? "issue" : "pr";
  const url = `https://github.com/makr-code/ThemisDB/${table === "issues" ? "issues" : "pull"}/${number}`;
  const title = document.title;
  if (document.id !== `${kind}:${number}` || document.number !== number || document.url !== url ||
      typeof title !== "string" || Array.from(title).length > 512 ||
      Array.from(title).some((char) => {
        const code = char.codePointAt(0)!;
        return code < 32 || (code >= 0x7f && code <= 0x9f) || (code >= 0xd800 && code <= 0xdfff);
      }) || (document.state !== "open" && document.state !== "closed")) {
    return undefined;
  }
  return { id: `${kind}:${number}`, number, title, state: document.state, url };
}

// JSON.parse alone silently overwrites duplicate keys. Scan the validated JSON
// separately so escaped aliases and nested duplicates cannot conceal evidence.
function parseStrictJson(text: string, checkDocumentNumber: boolean | string): unknown {
  const parsed: unknown = JSON.parse(text);
  let pos = 0;
  const whitespace = () => { while (/[ \t\r\n]/.test(text[pos] ?? "\0")) pos++; };
  const stringToken = (): string => {
    const start = pos++;
    while (text[pos] !== '"') {
      if (text[pos] === "\\") pos++;
      pos++;
    }
    pos++;
    return JSON.parse(text.slice(start, pos)) as string;
  };
  const scan = (depth: number, numberField = false): void => {
    if (depth > 256) throw new Error("JSON nesting limit exceeded");
    whitespace();
    if (text[pos] === "{") {
      pos++;
      whitespace();
      const keys = new Set<string>();
      while (text[pos] !== "}") {
        const key = stringToken();
        if (keys.has(key)) throw new Error("Duplicate JSON key");
        keys.add(key);
        whitespace();
        pos++; // colon
        scan(depth + 1, depth === 0 && key === (checkDocumentNumber === true ? "number" : checkDocumentNumber));
        whitespace();
        if (text[pos] !== ",") break;
        pos++;
        whitespace();
      }
      pos++;
    } else if (text[pos] === "[") {
      pos++;
      whitespace();
      while (text[pos] !== "]") {
        scan(depth + 1);
        whitespace();
        if (text[pos] !== ",") break;
        pos++;
      }
      pos++;
    } else if (text[pos] === '"') {
      stringToken();
    } else {
      const start = pos;
      while (pos < text.length && !/[\s,\]}]/.test(text[pos])) pos++;
      if (numberField && /[.eE]/.test(text.slice(start, pos))) {
        throw new Error("Non-integer document number");
      }
    }
  };
  scan(0);
  return parsed;
}

async function readBoundedBody(response: Response, path: string, maxBytes: number, strictUtf8: boolean, method = "GET"): Promise<string> {
  if (!response.body) {
    return "";
  }
  const reader = response.body.getReader();
  const chunks: Uint8Array[] = [];
  let bytes = 0;
  try {
    while (true) {
      const { done, value } = await reader.read();
      if (done) {
        break;
      }
      bytes += value.byteLength;
      if (bytes > maxBytes) {
        void reader.cancel().catch(() => undefined);
        throw new DevDbError(`DevDB response for ${method} ${path} exceeded the preview size limit.`, undefined, "invalid");
      }
      chunks.push(value);
    }
    const data = Buffer.concat(chunks, bytes);
    try {
      return strictUtf8 ? new TextDecoder("utf-8", { fatal: true }).decode(data) : data.toString("utf8");
    } catch {
      throw new DevDbError(`DevDB returned invalid UTF-8 for ${method} ${path}.`, undefined, "invalid");
    }
  } catch (error) {
    if (error instanceof DevDbError) {
      throw error;
    }
    throw new DevDbError(`DevDB response for ${method} ${path} failed or timed out.`);
  } finally {
    reader.releaseLock();
  }
}

function validFixes(fixes: unknown): fixes is string[] {
  return Array.isArray(fixes) &&
    fixes.every((ref) => typeof ref === "string" && /^issue:[1-9][0-9]{0,15}(?![\s\S])/.test(ref) &&
      Number.isSafeInteger(Number(ref.slice(6)))) &&
    new Set(fixes).size === fixes.length;
}

function decodeStoredArray(value: unknown): unknown {
  if (typeof value !== "string") return value;
  const parsed = parseStrictJson(value, false);
  if (!Array.isArray(parsed)) throw new Error("Encoded field is not an array.");
  return parsed;
}

function validateTraceInput(number: number, offset: number, limit: number): void {
  if (!Number.isSafeInteger(number) || number <= 0) {
    throw new DevDbError("PR number must be a positive safe integer.");
  }
  if (!Number.isSafeInteger(offset) || offset < 0) {
    throw new DevDbError("Offset must be a non-negative safe integer.");
  }
  if (!Number.isSafeInteger(limit) || limit < 1 || limit > 100) {
    throw new DevDbError("Page size must be an integer between 1 and 100.");
  }
}

function validatePRDocument(pr: Record<string, unknown>, number: number): void {
  if (
    pr.id !== `pr:${number}` ||
    pr.number !== number ||
    pr.url !== `https://github.com/makr-code/ThemisDB/pull/${number}` ||
    typeof pr.title !== "string" ||
    !Array.isArray(pr.fixes) ||
    !pr.fixes.every((item) => typeof item === "string" && /^issue:[1-9][0-9]*$/.test(item))
  ) {
    throw new DevDbError(`prs:${number}: invalid PR metadata.`);
  }
}

function isNotFound(error: unknown): error is DevDbError {
  return error instanceof DevDbError && error.statusCode === 404;
}

function isRecord(value: unknown): value is Record<string, unknown> {
  return typeof value === "object" && value !== null && !Array.isArray(value);
}

function isSha(value: unknown): value is string {
  return typeof value === "string" && /^[0-9a-f]{40}$/.test(value);
}

function errorMessage(error: unknown): string {
  return error instanceof Error ? error.message : String(error);
}
