import { DevDbClient, DevDbError } from "./devdbClient";
import { mcpOrigin } from "./mcpSecurity";
import {
  DEVDB_MCP_ADAPTER_VERSION,
  DEVDB_MCP_CONTRACT_VERSION
} from "./mcpCompatibility";

const tools = [
  {
    name: "themis_health",
    description: "Read local DevDB health and version without credentials.",
    inputSchema: { type: "object", properties: {}, additionalProperties: false },
    annotations: { readOnlyHint: true, destructiveHint: false, openWorldHint: false }
  },
  {
    name: "themis_get_entity",
    description: "Read one stored issue, PR, PR file-set, or PR commit-set entity by exact numeric ID. The HTTP response is capped at 60,000 bytes. This is a local snapshot lookup, not a live GitHub read; no listing, query language, or write is available.",
    inputSchema: {
      type: "object",
      properties: {
        table: { type: "string", enum: ["issues", "prs", "pr_file_sets", "pr_commit_sets"] },
        number: { type: "integer", minimum: 1, maximum: Number.MAX_SAFE_INTEGER }
      },
      required: ["table", "number"],
      additionalProperties: false
    },
    annotations: { readOnlyHint: true, destructiveHint: false, openWorldHint: false }
  },
  {
    name: "themis_trace_pr",
    description: "Read stored PR issue references, file and commit snapshots; GitHub freshness is not checked.",
    inputSchema: {
      type: "object",
      properties: {
        number: { type: "integer", minimum: 1 },
        offset: { type: "integer", minimum: 0 },
        limit: { type: "integer", minimum: 1, maximum: 100 }
      },
      required: ["number"],
      additionalProperties: false
    },
    annotations: { readOnlyHint: true, destructiveHint: false, openWorldHint: false }
  },
  {
    name: "themis_analyze_pr_path_scope",
    description: "Count literal src/, tests/, and docs Markdown paths in one caller-selected stored PR file snapshot. These counts do not identify missing tests or documentation; no GitHub freshness or wider completeness is established.",
    inputSchema: {
      type: "object",
      properties: { number: { type: "integer", minimum: 1, maximum: Number.MAX_SAFE_INTEGER } },
      required: ["number"],
      additionalProperties: false
    },
    annotations: { readOnlyHint: true, destructiveHint: false, openWorldHint: false }
  },
  {
    name: "themis_trace_issue",
    description: "Read issue metadata and check only caller-selected PRs for exact stored closing references; GitHub freshness is not checked.",
    inputSchema: {
      type: "object",
      properties: {
        number: { type: "integer", minimum: 1, maximum: Number.MAX_SAFE_INTEGER },
        pr_numbers: {
          type: "array", minItems: 1, maxItems: 20, uniqueItems: true,
          items: { type: "integer", minimum: 1, maximum: Number.MAX_SAFE_INTEGER }
        }
      },
      required: ["number", "pr_numbers"],
      additionalProperties: false
    },
    annotations: { readOnlyHint: true, destructiveHint: false, openWorldHint: false }
  },
  {
    name: "themis_scan_issue_prs",
    description: "Scan one unordered PR page for exact stored closing references using a fixed read-only POST. Each page may read all PRs server-side. No stable snapshot, global completeness, or GitHub freshness is established; never infer absent links from a page or error. When reporting any candidate, explicitly repeat the result's user_notice: this is a partial, single-page scan and overall completeness is not established.",
    inputSchema: {
      type: "object",
      properties: {
        number: { type: "integer", minimum: 1, maximum: Number.MAX_SAFE_INTEGER },
        offset: { type: "integer", minimum: 0, maximum: 10000, default: 0 },
        limit: { type: "integer", minimum: 1, maximum: 50, default: 20 }
      },
      required: ["number"],
      additionalProperties: false
    },
    annotations: { readOnlyHint: true, destructiveHint: false, openWorldHint: false }
  },
  {
    name: "themis_suggest_issue_prs",
    description: "Use the stored issue title to retrieve top PR-title candidates from the existing BM25 fulltext index, then check exact stored closing references for those candidates. Suggestions are not exhaustive or current GitHub links; no AQL fallback is used.",
    inputSchema: {
      type: "object",
      properties: {
        number: { type: "integer", minimum: 1, maximum: Number.MAX_SAFE_INTEGER },
        limit: { type: "integer", minimum: 1, maximum: 20, default: 10 }
      },
      required: ["number"],
      additionalProperties: false
    },
    annotations: { readOnlyHint: true, destructiveHint: false, openWorldHint: false }
  },
  {
    name: "themis_get_entities",
    description: "Read 1–8 selected stored entities from one allowlisted issue, PR, PR file-set, or PR commit-set collection. Uses exact numeric-key GETs under one overall request timeout; each response is capped at 60,000 bytes. Any failed read fails the whole call. This is not a collection query or live GitHub read.",
    inputSchema: {
      type: "object",
      properties: {
        table: { type: "string", enum: ["issues", "prs", "pr_file_sets", "pr_commit_sets"] },
        numbers: {
          type: "array", minItems: 1, maxItems: 8, uniqueItems: true,
          items: { type: "integer", minimum: 1, maximum: Number.MAX_SAFE_INTEGER }
        }
      },
      required: ["table", "numbers"],
      additionalProperties: false
    },
    annotations: { readOnlyHint: true, destructiveHint: false, openWorldHint: false }
  },
  {
    name: "themis_graph_traverse",
    description: "Bounded read-only BFS traversal in the active default graph. Maximum depth is 4; no graph or edge writes are available.",
    inputSchema: {
      type: "object",
      properties: {
        start_vertex: { type: "string", minLength: 1, maxLength: 1024 },
        max_depth: { type: "integer", minimum: 0, maximum: 4, default: 1 }
      },
      required: ["start_vertex"],
      additionalProperties: false
    },
    annotations: { readOnlyHint: true, destructiveHint: false, openWorldHint: false }
  },
  {
    name: "themis_get_repo_file",
    description: "Read one exact path from the stored repository snapshot by SHA-256 path hash. Content is hash-verified and subject to the 60,000-byte MCP output limit; repo_files are not live repository reads.",
    inputSchema: {
      type: "object",
      properties: {
        path: { type: "string", minLength: 1, maxLength: 4096 }
      },
      required: ["path"],
      additionalProperties: false
    },
    annotations: { readOnlyHint: true, destructiveHint: false, openWorldHint: false }
  },
  {
    name: "themis_read_query",
    description: "Run one fixed, allowlisted AQL read operation: count a collection or return an unordered bounded page of its positive numeric IDs. The server may scan the selected allowlisted collection, but output and paging are bounded; arbitrary AQL, writes, and bind variables are rejected.",
    inputSchema: {
      type: "object",
      properties: {
        operation: { type: "string", enum: ["count", "page_numbers"] },
        collection: {
          type: "string",
          enum: ["issues", "prs", "pr_file_sets", "pr_commit_sets", "repo_files"]
        },
        offset: { type: "integer", minimum: 0, maximum: 10000, default: 0 },
        limit: { type: "integer", minimum: 1, maximum: 100, default: 100 }
      },
      required: ["operation", "collection"],
      additionalProperties: false
    },
    annotations: { readOnlyHint: true, destructiveHint: false, openWorldHint: false }
  },
  {
    name: "themis_hybrid_readiness",
    description: "Inspect bounded server capability and vector-index configuration for hybrid-search readiness. This tool never executes vector or hybrid search and does not claim semantic retrieval is available.",
    inputSchema: { type: "object", properties: {}, additionalProperties: false },
    annotations: { readOnlyHint: true, destructiveHint: false, openWorldHint: false }
  }
];

const compatibilityByClient = new WeakMap<
  DevDbClient,
  Awaited<ReturnType<DevDbClient["checkMcpCompatibility"]>>
>();

const protocols = ["2025-06-18", "2025-03-26", "2024-11-05"];
const MAX_MESSAGE_BYTES = 128_000;
const MAX_RESULT_BYTES = 60_000;

function record(value: unknown): value is Record<string, unknown> {
  return value !== null && typeof value === "object" && !Array.isArray(value);
}

function numberArray(value: unknown): value is number[] {
  return Array.isArray(value) && value.every((item) => typeof item === "number");
}

function toolError(message: string): object {
  return { content: [{ type: "text", text: message }], isError: true };
}

async function callTool(client: DevDbClient, params: unknown): Promise<object> {
  if (!record(params) || typeof params.name !== "string" ||
      (params.arguments !== undefined && !record(params.arguments))) {
    return toolError("Invalid tool request.");
  }
  const args = (params.arguments ?? {}) as Record<string, unknown>;
  try {
    let result: unknown;
    if (params.name === "themis_health" && Object.keys(args).length === 0) {
      result = await client.checkHealth();
    } else if (params.name === "themis_get_entity" &&
        Object.keys(args).length === 2 && typeof args.table === "string" &&
        typeof args.number === "number") {
      result = await client.readEntity(args.table, args.number);
    } else if (params.name === "themis_trace_pr" &&
        Object.keys(args).every((key) => ["number", "offset", "limit"].includes(key)) &&
        (args.offset === undefined || typeof args.offset === "number") &&
        (args.limit === undefined || typeof args.limit === "number")) {
      result = await client.tracePullRequest(
        args.number as number, (args.offset ?? 0) as number, (args.limit ?? 20) as number
      );
    } else if (params.name === "themis_analyze_pr_path_scope" &&
        Object.keys(args).length === 1 && Object.hasOwn(args, "number")) {
      result = await client.analyzePrPathScope(args.number as number);
    } else if (params.name === "themis_trace_issue" &&
        Object.keys(args).length === 2 && Object.hasOwn(args, "number") && Object.hasOwn(args, "pr_numbers")) {
      result = await client.traceIssue(args.number as number, args.pr_numbers as number[]);
    } else if (params.name === "themis_scan_issue_prs" && Object.hasOwn(args, "number") &&
        Object.keys(args).every((key) => ["number", "offset", "limit"].includes(key))) {
      result = await client.scanIssuePrs(args.number as number,
        args.offset === undefined ? 0 : args.offset as number,
        args.limit === undefined ? 20 : args.limit as number);
    } else if (params.name === "themis_suggest_issue_prs" && Object.hasOwn(args, "number") &&
        Object.keys(args).every((key) => ["number", "limit"].includes(key))) {
      result = await client.suggestIssuePrs(args.number as number,
        args.limit === undefined ? 10 : args.limit as number);
    } else if (params.name === "themis_get_entities" &&
        Object.keys(args).length === 2 && typeof args.table === "string" &&
        numberArray(args.numbers)) {
      result = await client.readEntities(args.table, args.numbers);
    } else if (params.name === "themis_graph_traverse" &&
        Object.keys(args).every((key) => ["start_vertex", "max_depth"].includes(key)) &&
        typeof args.start_vertex === "string" &&
        (args.max_depth === undefined || typeof args.max_depth === "number")) {
      result = await client.graphTraverse(
        args.start_vertex, args.max_depth === undefined ? 1 : args.max_depth as number
      );
    } else if (params.name === "themis_get_repo_file" &&
        Object.keys(args).length === 1 && typeof args.path === "string") {
      result = await client.readRepositoryFile(args.path);
    } else if (params.name === "themis_read_query" &&
        Object.hasOwn(args, "operation") && Object.hasOwn(args, "collection") &&
        Object.keys(args).every((key) =>
          ["operation", "collection", "offset", "limit"].includes(key)) &&
        typeof args.operation === "string" && typeof args.collection === "string" &&
        (args.offset === undefined || typeof args.offset === "number") &&
        (args.limit === undefined || typeof args.limit === "number")) {
      result = await client.readBoundedQuery(
        args.operation as "count" | "page_numbers",
        args.collection,
        args.offset === undefined ? 0 : args.offset as number,
        args.limit === undefined ? 100 : args.limit as number
      );
    } else if (params.name === "themis_hybrid_readiness" &&
        Object.keys(args).length === 0) {
      result = await client.hybridReadiness();
    } else {
      return toolError("Tool or arguments are not allowed.");
    }
    const text = JSON.stringify(result);
    if (Buffer.byteLength(text, "utf8") > MAX_RESULT_BYTES) {
      return toolError(params.name === "themis_get_entities"
        ? "Batch result exceeds MCP output limit; request fewer entities."
        : "Result exceeds MCP output limit.");
    }
    const content = [{ type: "text", text }];
    if (params.name === "themis_scan_issue_prs" && record(result) &&
        typeof result.user_notice === "string") {
      content.push({ type: "text", text: `Important limitation: ${result.user_notice}` });
    }
    return { content,
      isError: (params.name === "themis_scan_issue_prs" ||
        params.name === "themis_analyze_pr_path_scope" ||
        params.name === "themis_suggest_issue_prs") && record(result) &&
        (result.status === "unverifiable" || result.status === "issue_not_imported" ||
          result.status === "unsearchable_issue_title") };
  } catch (error) {
    return toolError(error instanceof DevDbError ? error.message : "DevDB request failed.");
  }
}

export async function handleMessage(
  client: DevDbClient,
  message: unknown,
  expectedContractVersion?: number
): Promise<object | undefined> {
  if (!record(message) || message.jsonrpc !== "2.0" || typeof message.method !== "string") {
    return { jsonrpc: "2.0", id: null, error: { code: -32600, message: "Invalid request." } };
  }
  if (!Object.hasOwn(message, "id")) {
    return undefined;
  }
  const id = message.id;
  if (!(typeof id === "string" || (typeof id === "number" && Number.isSafeInteger(id)))) {
    return { jsonrpc: "2.0", id: null, error: { code: -32600, message: "Invalid request." } };
  }
  let result: unknown;
  switch (message.method) {
    case "initialize": {
      const requested = record(message.params) ? message.params.protocolVersion : undefined;
      if (expectedContractVersion !== undefined) {
        try {
          compatibilityByClient.set(
            client,
            await client.checkMcpCompatibility(expectedContractVersion)
          );
        } catch (error) {
          return {
            jsonrpc: "2.0",
            id,
            error: {
              code: -32002,
              message: error instanceof DevDbError
                ? error.message
                : "DevDB MCP compatibility check failed."
            }
          };
        }
      }
      result = {
        protocolVersion: typeof requested === "string" && protocols.includes(requested) ? requested : protocols[0],
        capabilities: { tools: { listChanged: false } },
        serverInfo: {
          name: "themisdb-devdb-readonly",
          version: DEVDB_MCP_ADAPTER_VERSION
        },
        instructions: "Read-only local snapshots; exact entity lookup is limited to stored issues, PRs, PR file sets, and PR commit sets. Multi-entity lookup performs at most eight selected exact-key reads and fails as a whole if any read fails. Issue links are parsed closing references. PR path scope reports literal path counts from one selected stored snapshot only and never identifies missing tests or docs. PR scan pages may read the entire collection, are unordered, and never establish absence, completeness, or GitHub freshness. Issue candidate suggestions use only top BM25 matches from the stored PR-title index and do not establish completeness or GitHub freshness."
      };
      break;
    }
    case "ping":
      result = {};
      break;
    case "tools/list":
      {
        const compatibility = compatibilityByClient.get(client);
        const devdbCapabilities = compatibility &&
          record(compatibility.capabilities.devdb_mcp)
          ? compatibility.capabilities.devdb_mcp
          : undefined;
        const graphSupported =
          devdbCapabilities?.graph_traversal_contract_version === 1;
        result = {
          tools: graphSupported
            ? tools
            : tools.filter(tool => tool.name !== "themis_graph_traverse")
        };
      }
      break;
    case "tools/call":
      result = await callTool(client, message.params);
      break;
    default:
      return { jsonrpc: "2.0", id, error: { code: -32601, message: "Method not found." } };
  }
  return { jsonrpc: "2.0", id, result };
}

async function main(): Promise<void> {
  if (process.argv.length !== 6) {
    throw new Error("Invalid launch configuration.");
  }
  const expectedContractVersion = Number(process.argv[4]);
  if (!Number.isInteger(expectedContractVersion) ||
      expectedContractVersion !== DEVDB_MCP_CONTRACT_VERSION) {
    throw new Error("Unsupported DevDB MCP contract version.");
  }
  if (process.argv[5] !== DEVDB_MCP_ADAPTER_VERSION) {
    throw new Error("Adapter version mismatch with bundled extension.");
  }
  const client = new DevDbClient(mcpOrigin(process.argv[2]), undefined, Number(process.argv[3]));
  // Bound input before readline can buffer an arbitrary-length line.
  let pending = Buffer.alloc(0);
  for await (const chunk of process.stdin) {
    pending = Buffer.concat([pending, Buffer.from(chunk as Buffer)]);
    while (true) {
      const newline = pending.indexOf(10);
      if (newline < 0) {
        break;
      }
      if (newline > MAX_MESSAGE_BYTES) {
        throw new Error("Input limit exceeded.");
      }
      const line = pending.subarray(0, newline);
      pending = pending.subarray(newline + 1);
      let request: unknown;
      try {
        request = JSON.parse(line.toString("utf8"));
      } catch {
        process.stdout.write(JSON.stringify({
          jsonrpc: "2.0", id: null, error: { code: -32700, message: "Parse error." }
        }) + "\n");
        continue;
      }
      const reply = await handleMessage(
        client, request, expectedContractVersion
      );
      if (reply) {
        process.stdout.write(JSON.stringify(reply) + "\n");
      }
    }
    if (pending.length > MAX_MESSAGE_BYTES) {
      throw new Error("Input limit exceeded.");
    }
  }
}

if (require.main === module) {
  main().catch(() => {
    process.stderr.write("ThemisDB DevDB MCP stopped: configuration or internal error.\n");
    process.exitCode = 1;
  });
}
