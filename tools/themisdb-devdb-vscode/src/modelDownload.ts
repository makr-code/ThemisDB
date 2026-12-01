import { createHash, randomBytes } from "node:crypto";
import { promises as fs } from "node:fs";
import * as https from "node:https";
import { isAbsolute, join } from "node:path";
import { IncomingMessage } from "node:http";

export const MAX_MODEL_BYTES = 32 * 1024 * 1024 * 1024;
const allowedHosts = new Set([
  "huggingface.co", "cdn-lfs.huggingface.co", "cas-bridge.xethub.hf.co",
  "cdn-lfs-us-1.hf.co", "cdn-lfs-eu-1.hf.co", "us.aws.cdn.hf.co", "us.gcp.cdn.hf.co"
]);

export function validateSource(value: string): URL {
  let url: URL;
  try { url = new URL(value); } catch { throw new Error("Invalid Hugging Face URL."); }
  if (url.protocol !== "https:" || url.hostname !== "huggingface.co" ||
      url.port || url.username || url.password || url.search || url.hash ||
      !/^\/[^/]+\/[^/]+\/resolve\/[^/]+\/.+/i.test(url.pathname) ||
      !url.pathname.toLowerCase().endsWith(".gguf")) {
    throw new Error("Use a public HTTPS huggingface.co repository resolve URL ending in .gguf, without credentials or query.");
  }
  return url;
}

export function validateFilename(name: string): void {
  if (!/^[a-zA-Z0-9][a-zA-Z0-9._-]{0,179}\.gguf$/i.test(name) ||
      /^(con|prn|aux|nul|com[1-9]|lpt[1-9])(\.|$)/i.test(name)) {
    throw new Error("Filename must be a simple portable .gguf name.");
  }
}

export async function resolveDirectory(directory: string): Promise<string> {
  const resolved = await fs.realpath(directory);
  if (!isAbsolute(resolved) || resolved.startsWith("\\\\") || resolved.startsWith("//")) {
    throw new Error("Select a local directory, not a network path.");
  }
  if (!(await fs.stat(resolved)).isDirectory()) throw new Error("Select a directory.");
  return resolved;
}

type Response = Pick<IncomingMessage, "statusCode" | "headers"> & {
  destroy(): unknown;
} & AsyncIterable<Buffer>;
type Request = (url: URL, signal: AbortSignal) => Promise<Response>;

const request: Request = (url, signal) => new Promise((resolve, reject) => {
  const req = https.get(url, { signal, headers: { "accept-encoding": "identity" } }, resolve);
  req.setTimeout(30_000, () => req.destroy(new Error("Network timeout")));
  req.on("error", reject);
});

function redirectUrl(location: string, from: URL): URL {
  let url: URL;
  try { url = new URL(location, from); } catch { throw new Error("Invalid download redirect."); }
  if (url.protocol !== "https:" || !allowedHosts.has(url.hostname) ||
      url.port || url.username || url.password || url.hash) {
    throw new Error("Download redirect rejected: untrusted HTTPS host or URL.");
  }
  return url;
}

export interface DownloadOptions {
  source: string;
  directory: string;
  filename: string;
  sha256: string;
  maxBytes: number;
  signal: AbortSignal;
  onProgress?: (bytes: number) => void;
}

export async function downloadModel(options: DownloadOptions, get: Request = request): Promise<string> {
  const url = validateSource(options.source);
  validateFilename(options.filename);
  return downloadFile(options, get, url, redirectUrl, true);
}

export async function downloadRelease(options: DownloadOptions, get: Request = request): Promise<string> {
  const url = new URL(options.source);
  if (url.protocol !== "https:" || url.host !== "github.com" || url.username || url.password ||
      url.search || url.hash ||
      !/^\/makr-code\/ThemisDB\/releases\/download\/[A-Za-z0-9._-]+\/[A-Za-z0-9._-]+$/.test(url.pathname) ||
      !/^[A-Za-z0-9][A-Za-z0-9._-]*\.(zip|tar\.gz)$/.test(options.filename) ||
      options.maxBytes > 2 * 1024 ** 3) {
    throw new Error("Invalid official release download.");
  }
  return downloadFile(options, get, url, (location, from) => {
    const next = new URL(location, from);
    if (next.protocol !== "https:" || next.port || next.username || next.password || next.hash ||
        !["github.com", "release-assets.githubusercontent.com", "objects.githubusercontent.com"].includes(next.hostname)) {
      throw new Error("Invalid download redirect.");
    }
    return next;
  }, false);
}

async function downloadFile(
  options: DownloadOptions, get: Request, initialUrl: URL,
  redirect: (location: string, from: URL) => URL, requireGguf: boolean
): Promise<string> {
  let url = initialUrl;
  if (!/^[0-9a-f]{64}$/i.test(options.sha256)) throw new Error("A trusted SHA-256 digest is required.");
  if (!Number.isSafeInteger(options.maxBytes) || options.maxBytes < 1 || options.maxBytes > MAX_MODEL_BYTES) {
    throw new Error("Invalid size limit.");
  }
  options.signal.throwIfAborted();
  const directory = await resolveDirectory(options.directory);
  const target = join(directory, options.filename);
  const partial = join(directory, `.themisdb-download-${randomBytes(16).toString("hex")}.part`);
  const file = await fs.open(partial, "wx", 0o600);
  let response: Response | undefined;
  try {
    for (let redirects = 0; ; redirects++) {
      options.signal.throwIfAborted();
      response = await get(url, options.signal);
      if ([301, 302, 303, 307, 308].includes(response.statusCode ?? 0)) {
        const location = response.headers.location;
        response.destroy();
        response = undefined;
        if (!location || redirects >= 5) throw new Error("Missing redirect location or redirect limit exceeded.");
        url = redirect(location, url);
        continue;
      }
      if (response.statusCode !== 200) throw new Error(`Download failed (HTTP ${response.statusCode ?? "unknown"}).`);
      if (response.headers["content-encoding"] && response.headers["content-encoding"] !== "identity") {
        throw new Error("Encoded download responses are not supported.");
      }
      const length = response.headers["content-length"];
      if (length !== undefined && (!/^\d+$/.test(length) || Number(length) > options.maxBytes)) {
        throw new Error("Download exceeds the selected size limit or has an invalid length.");
      }
      const hash = createHash("sha256");
      let total = 0;
      let magic = Buffer.alloc(0);
      for await (const chunk of response) {
        options.signal.throwIfAborted();
        total += chunk.length;
        if (total > options.maxBytes) throw new Error("Download exceeds the selected size limit.");
        if (requireGguf && magic.length < 4) {
          magic = Buffer.concat([magic, chunk.subarray(0, 4 - magic.length)]);
          if (magic.length === 4 && !magic.equals(Buffer.from("GGUF"))) {
            throw new Error("Invalid GGUF magic bytes; download discarded.");
          }
        }
        hash.update(chunk);
        let offset = 0;
        while (offset < chunk.length) {
          const result = await file.write(chunk, offset, chunk.length - offset);
          if (!result.bytesWritten) throw new Error("Unable to write download.");
          offset += result.bytesWritten;
        }
        options.onProgress?.(total);
      }
      if (total < 4 || (length !== undefined && total !== Number(length))) {
        throw new Error("Download is empty or incomplete.");
      }
      if (hash.digest("hex") !== options.sha256.toLowerCase()) throw new Error("SHA-256 mismatch; download discarded.");
      await file.close();
      options.signal.throwIfAborted();
      // Linking is atomic and fails if the destination already exists, unlike rename.
      await fs.link(partial, target);
      return target;
    }
  } catch (error) {
    if (options.signal.aborted) throw new Error("Download cancelled.");
    if (error instanceof Error && (error.message.startsWith("Download ") ||
        error.message.startsWith("SHA-256 ") || error.message.startsWith("Encoded ") ||
        error.message.startsWith("Invalid download") || error.message.startsWith("Invalid GGUF") ||
        error.message.startsWith("Missing redirect"))) throw error;
    throw new Error("Download failed (network, file, or destination already exists). No existing file was overwritten.");
  } finally {
    response?.destroy();
    await file.close().catch(() => undefined);
    try {
      await fs.unlink(partial);
    } catch {
      throw new Error("Partial-file cleanup failed; check the selected directory. The final file may already have been saved.");
    }
  }
}
