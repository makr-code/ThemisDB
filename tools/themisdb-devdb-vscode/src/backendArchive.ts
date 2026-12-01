import { createReadStream, createWriteStream, promises as fs } from "node:fs";
import { basename, dirname, join, relative, resolve } from "node:path";
import { pipeline } from "node:stream/promises";
import * as tar from "tar";
import * as yauzl from "yauzl";

const MAX_EXPANDED_BYTES = 6 * 1024 ** 3;
const MAX_ENTRIES = 50_000;
// Injected from cmake/packaging/WindowsRuntimePolicy.cmake by the VSIX bundler.
declare const __THEMIS_WINDOWS_OS_DLLS__: readonly string[];
const windowsOsDlls = new Set(__THEMIS_WINDOWS_OS_DLLS__);

function rejectWindowsOsDll(name: string): void {
  if (windowsOsDlls.has(basename(name).toLowerCase())) {
    throw new Error(
      `Windows package contains the OS-owned DLL ${basename(name)}. This package is not portable and can be blocked by Windows Code Integrity. Choose a corrected official release or connect an existing backend. Do not remove DLLs or disable Windows protections to run it.`
    );
  }
}

export function archivePath(name: string): string {
  const normalized = name.replace(/\/$/, "");
  if (!normalized || normalized.length > 2000 || normalized.includes("\\") ||
      normalized.split("/").some(part => !part || part === "." || part === ".." ||
        /[<>:"|?*\x00-\x1f]/.test(part) || /[. ]$/.test(part) ||
        /^(con|prn|aux|nul|com[1-9]|lpt[1-9])(\.|$)/i.test(part))) {
    throw new Error("Unsafe archive entry path.");
  }
  return normalized;
}

function entryValidator() {
  let total = 0;
  const paths = new Set<string>();
  return (name: string, size: number, directory: boolean) => {
    const path = archivePath(name);
    const key = path.toLowerCase();
    if (paths.has(key) || !Number.isSafeInteger(size) || size < 0 ||
        paths.size >= MAX_ENTRIES || (total += size) > MAX_EXPANDED_BYTES ||
        (directory && size !== 0)) throw new Error("Duplicate or oversized archive entry.");
    paths.add(key);
    return path;
  };
}

// Only regular files/directories enter a fresh staging directory; no links or executable hooks.
export async function extractBackend(archive: string, destination: string, signal: AbortSignal): Promise<void> {
  signal.throwIfAborted();
  await fs.mkdir(destination, { recursive: false, mode: 0o700 });
  if (archive.endsWith(".zip")) {
    const zip = await new Promise<yauzl.ZipFile>((resolveZip, reject) =>
      yauzl.open(archive, { lazyEntries: true, autoClose: false, strictFileNames: true },
        (error, file) => error ? reject(error) : resolveZip(file!)));
    const validate = entryValidator();
    let active: Promise<void> = Promise.resolve();
    try {
      await new Promise<void>((done, reject) => {
        const abort = () => { zip.close(); reject(new Error("Extraction cancelled.")); };
        const finish = (error?: Error) => {
          signal.removeEventListener("abort", abort);
          if (error) reject(error); else done();
        };
        signal.addEventListener("abort", abort, { once: true });
        zip.on("error", finish);
        zip.on("end", () => finish());
        zip.on("entry", (entry: yauzl.Entry) => {
          active = (async () => {
            signal.throwIfAborted();
            const type = (entry.externalFileAttributes >>> 16) & 0xf000;
            const directory = entry.fileName.endsWith("/");
            if ((type !== 0 && type !== (directory ? 0x4000 : 0x8000)) ||
                (entry.generalPurposeBitFlag & 1)) throw new Error("Archive links, special or encrypted entries are not supported.");
            const path = join(destination, validate(entry.fileName, entry.uncompressedSize, directory));
            if (!directory) rejectWindowsOsDll(path);
            if (directory) await fs.mkdir(path, { recursive: true, mode: 0o700 });
            else {
              await fs.mkdir(dirname(path), { recursive: true, mode: 0o700 });
              const input = await new Promise<NodeJS.ReadableStream>((resolveStream, rejectStream) =>
                zip.openReadStream(entry, (error, stream) => error ? rejectStream(error) : resolveStream(stream!)));
              await pipeline(input, createWriteStream(path, { flags: "wx", mode: 0o600 }), { signal });
            }
            zip.readEntry();
          })();
          void active.catch(finish);
        });
        if (signal.aborted) abort(); else zip.readEntry();
      });
    } finally {
      zip.close();
      // Wait for any in-flight write before the caller can remove staging files.
      await active;
    }
  } else {
    const validate = entryValidator();
    for await (const entry of tar.entries(createReadStream(archive, { signal }), { strict: true, platform: "posix" })) {
      signal.throwIfAborted();
      if (entry.type !== "File" && entry.type !== "Directory") throw new Error("Archive links and special entries are not supported.");
      // CPack uses a leading ./ for some tar packages.
      if (entry.path === "./" && entry.type === "Directory") continue;
      const directory = entry.type === "Directory";
      const path = join(destination, validate(entry.path.replace(/^\.\//, ""), entry.size, directory));
      if (directory) await fs.mkdir(path, { recursive: true, mode: 0o700 });
      else {
        await fs.mkdir(dirname(path), { recursive: true, mode: 0o700 });
        async function* body() {
          const reader = entry.body.getReader();
          try {
            for (;;) {
              const next = await reader.read();
              if (next.done) return;
              yield next.value;
            }
          } finally { reader.releaseLock(); }
        }
        await pipeline(body(), createWriteStream(path, { flags: "wx", mode: 0o600 }), { signal });
      }
    }
    signal.throwIfAborted();
  }
}

export async function findBackend(directory: string, windows: boolean): Promise<string> {
  const found: string[] = [];
  async function visit(path: string): Promise<void> {
    for (const entry of await fs.readdir(path, { withFileTypes: true })) {
      const child = join(path, entry.name);
      if (windows && entry.isFile()) rejectWindowsOsDll(entry.name);
      if (entry.isSymbolicLink()) throw new Error("Unexpected link in backend installation.");
      if (entry.isDirectory()) await visit(child);
      else if (entry.isFile() && entry.name === (windows ? "themis_server.exe" : "themis_server")) found.push(child);
    }
  }
  await visit(directory);
  if (found.length !== 1) throw new Error("Release must contain exactly one themis_server executable.");
  const executable = found[0];
  if (relative(resolve(directory), executable).startsWith("..")) throw new Error("Backend escaped installation directory.");
  if (!windows) await fs.chmod(executable, 0o700);
  return executable;
}
