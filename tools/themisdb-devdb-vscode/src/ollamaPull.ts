import * as http from "node:http";
import { IncomingMessage } from "node:http";
import { TextDecoder } from "node:util";

type Response = Pick<IncomingMessage, "statusCode"> & { destroy(): unknown } & AsyncIterable<Buffer>;
type Request = (port: number, model: string, signal: AbortSignal) => Promise<Response>;
const MAX_STREAM_BYTES = 16 * 1024 * 1024;
const MAX_LINE_BYTES = 64 * 1024;

export function validateOllamaModel(model: string): void {
  const component = "[a-z0-9](?:[a-z0-9._-]*[a-z0-9])?";
  if (model.length > 128 || model.includes("..") ||
      !new RegExp(`^(?:${component}/)?${component}(?::${component})?$`).test(model)) {
    throw new Error("Invalid Ollama model name. Use lowercase name or namespace/name with an optional :tag.");
  }
}

export function validateOllamaPort(port: string): number {
  if (!/^[1-9][0-9]{0,4}$/.test(port) || Number(port) > 65535) throw new Error("Invalid Ollama port.");
  return Number(port);
}

const request: Request = (port, model, signal) => new Promise((resolve, reject) => {
  const body = JSON.stringify({ model, stream: true });
  const req = http.request({
    hostname: "127.0.0.1", port, path: "/api/pull", method: "POST",
    agent: false, signal, headers: { "content-type": "application/json", "content-length": Buffer.byteLength(body) }
  }, resolve);
  req.setTimeout(120_000, () => req.destroy(new Error("idle timeout")));
  req.on("error", reject);
  req.end(body);
});

export interface PullOptions {
  model: string;
  port: string;
  signal: AbortSignal;
  onProgress?: (status: string) => void;
}

export async function pullOllamaModel(options: PullOptions, send: Request = request): Promise<void> {
  validateOllamaModel(options.model);
  const port = validateOllamaPort(options.port);
  if (options.signal.aborted) throw new Error("Ollama pull cancelled before sending.");
  let response: Response | undefined;
  let abort: (() => void) | undefined;
  try {
    response = await send(port, options.model, options.signal);
    abort = () => response?.destroy();
    options.signal.addEventListener("abort", abort, { once: true });
    if (options.signal.aborted) throw new Error("cancelled");
    if (response.statusCode !== 200) throw new Error(`Ollama returned HTTP ${response.statusCode ?? "unknown"}; redirects are not followed.`);
    const decoder = new TextDecoder("utf-8", { fatal: true });
    let pending = "";
    let total = 0;
    let finalSuccess = false;
    const consume = (line: string) => {
      if (!line.trim()) return;
      let item: unknown;
      try { item = JSON.parse(line); } catch { throw new Error("Invalid Ollama status stream."); }
      if (!item || typeof item !== "object" || Array.isArray(item)) throw new Error("Invalid Ollama status stream.");
      const event = item as Record<string, unknown>;
      if ("error" in event) throw new Error("Ollama reported a pull error; check the local Ollama service.");
      if (typeof event.status !== "string" || event.status.length > 512) throw new Error("Invalid Ollama status stream.");
      finalSuccess = event.status === "success";
      const status = finalSuccess ? "Ollama reports success" :
        event.status.startsWith("pulling") ? "Ollama is pulling" :
        event.status.startsWith("verifying") ? "Ollama is verifying" :
        event.status.startsWith("writing") ? "Ollama is writing its store" : "Ollama is processing";
      options.onProgress?.(status);
    };
    for await (const chunk of response) {
      if (options.signal.aborted) throw new Error("cancelled");
      total += chunk.length;
      if (total > MAX_STREAM_BYTES) throw new Error("Ollama status stream exceeded its limit.");
      pending += decoder.decode(chunk, { stream: true });
      let newline: number;
      while ((newline = pending.indexOf("\n")) !== -1) {
        const line = pending.slice(0, newline);
        if (Buffer.byteLength(line) > MAX_LINE_BYTES) throw new Error("Ollama status line exceeded its limit.");
        consume(line);
        pending = pending.slice(newline + 1);
      }
      if (Buffer.byteLength(pending) > MAX_LINE_BYTES) throw new Error("Ollama status line exceeded its limit.");
    }
    if (options.signal.aborted) throw new Error("cancelled");
    pending += decoder.decode();
    if (pending) consume(pending);
    if (!finalSuccess) throw new Error("Ollama status stream ended without success; result is unknown.");
  } catch (error) {
    if (options.signal.aborted) throw new Error("Ollama pull cancelled; the server may still have changed its store or continued downloading.");
    if (error instanceof Error && (error.message.startsWith("Ollama ") || error.message.startsWith("Invalid Ollama "))) throw error;
    throw new Error("Ollama connection or status stream failed; check the local service. Its store may have changed.");
  } finally {
    if (abort) options.signal.removeEventListener("abort", abort);
    response?.destroy();
  }
}
