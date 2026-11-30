import { DevDbError, normalizeBaseUrl } from "./devdbClient";

export function mcpOrigin(value: string): string {
  const origin = normalizeBaseUrl(value);
  if (new URL(origin).hostname.toLowerCase() === "localhost") {
    throw new DevDbError("MCP requires a numeric loopback address, not localhost.");
  }
  return origin;
}
