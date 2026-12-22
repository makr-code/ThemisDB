import { createHash, randomUUID } from "node:crypto";
import { createReadStream, promises as fs } from "node:fs";
import * as https from "node:https";
import * as http from "node:http";
import { createServer } from "node:net";
import { cpus } from "node:os";
import { basename, dirname, join, relative } from "node:path";
import { ChildProcess, spawn } from "node:child_process";
import { setTimeout as delay } from "node:timers/promises";
import { extractBackend, findBackend } from "./backendArchive";
import { downloadModel, downloadRelease } from "./modelDownload";
import { DevDbClient } from "./devdbClient";

const REPOSITORY = "https://api.github.com/repos/makr-code/ThemisDB/releases";
export const SMOKE_MODEL = {
  name: "TinyLlama 1.1B Chat Q4_K_M",
  filename: "tinyllama-1.1b-chat-v1.0.Q4_K_M.gguf",
  source: "https://huggingface.co/TheBloke/TinyLlama-1.1B-Chat-v1.0-GGUF/resolve/c1d7cb837a660d93ba28f936efb148591bfba3e9/tinyllama-1.1b-chat-v1.0.Q4_K_M.gguf",
  sha256: "9fecc3b3cd76bba89d504f29b616eedf7da85b96540e490ca5824d3f7d2776a0",
  maxBytes: 700 * 1024 ** 2,
  license: "Apache-2.0 (review the model card and upstream terms)",
  licenseUrl: "https://huggingface.co/TheBloke/TinyLlama-1.1B-Chat-v1.0-GGUF"
} as const;

export interface ReleaseAsset { name: string; source: string; sha256: string; size: number }
export interface BackendRelease { tag: string; preview: boolean; assets: ReleaseAsset[] }
export interface Installation {
  directory: string;
  runtimeIdentity: string;
  executable: string;
  executableSha256: string;
  config: string;
  configSha256: string;
  packageName: string;
  packageSource: string;
  packageSha256: string;
  model: boolean;
  tag: string;
  port: number;
}

export interface ExpectedInstallation {
  repositoryId: string;
  release: string;
  packageName: string;
  packageSource: string;
  packageSha256: string;
  port: number;
}

function record(value: unknown): value is Record<string, unknown> {
  return value !== null && typeof value === "object" && !Array.isArray(value);
}

export function parseRelease(value: unknown): BackendRelease {
  if (!record(value) || typeof value.tag_name !== "string" ||
      !/^v[0-9][A-Za-z0-9._-]{0,100}$/.test(value.tag_name) ||
      value.draft !== false || typeof value.prerelease !== "boolean" || !Array.isArray(value.assets)) {
    throw new Error("Invalid published GitHub release.");
  }
  const tag = value.tag_name;
  const assets: ReleaseAsset[] = [];
  for (const asset of value.assets) {
    if (!record(asset) || typeof asset.name !== "string" ||
        !/^[A-Za-z0-9][A-Za-z0-9._-]*\.(zip|tar\.gz)$/.test(asset.name)) continue;
    if (asset.state !== "uploaded" || typeof asset.digest !== "string" || !/^sha256:[0-9a-f]{64}$/.test(asset.digest) ||
        typeof asset.size !== "number" || !Number.isSafeInteger(asset.size) || asset.size < 4 || asset.size > 2 * 1024 ** 3 ||
        asset.browser_download_url !== `https://github.com/makr-code/ThemisDB/releases/download/${tag}/${asset.name}`) {
      continue; // An unverified package is never an installation candidate.
    }
    assets.push({ name: asset.name, source: asset.browser_download_url, sha256: asset.digest.slice(7), size: asset.size });
  }
  return { tag, preview: value.prerelease || !/^v\d+\.\d+\.\d+$/.test(tag), assets };
}

export function platformAsset(release: BackendRelease, platform: string, arch: string): ReleaseAsset {
  const lane = `${platform}-${arch}`;
  const version = "\\d+\\.\\d+\\.\\d+(?:-(?:alpha|beta|rc|nightly)(?:[.-]\\d+)*)?";
  const patterns: Record<string, RegExp> = {
    "win32-x64": new RegExp(`^ThemisDB-(?:COMMUNITY-)?${version}-windows-x64\\.zip$`, "i"),
    "linux-x64": new RegExp(`^themisdb-${version}-Linux-x86_64\\.tar\\.gz$`, "i"),
    "linux-arm64": new RegExp(`^themisdb-${version}-Linux-aarch64\\.tar\\.gz$`, "i"),
    "darwin-arm64": new RegExp(`^themisdb-${version}-(?:Darwin|macos)-arm64\\.tar\\.gz$`, "i"),
    "darwin-x64": new RegExp(`^themisdb-${version}-(?:Darwin|macos)-x86_64\\.tar\\.gz$`, "i")
  };
  const matches = release.assets.filter(asset => patterns[lane]?.test(asset.name));
  if (matches.length !== 1) throw new Error(
    `${release.tag} has no unique SHA-256-verified portable Community package for ${lane}. Choose another published release. No fallback or installer was executed.`
  );
  return matches[0];
}

export async function publishedReleases(signal: AbortSignal): Promise<BackendRelease[]> {
  const read = (url: string) => new Promise<unknown>((done, reject) => {
    const req = https.get(url, {
      signal, headers: { "User-Agent": "ThemisDB-DevDB-VSCode-Setup", Accept: "application/vnd.github+json" }
    }, response => {
      const chunks: Buffer[] = [];
      let size = 0;
      response.on("error", reject);
      if (response.statusCode !== 200) {
        response.resume();
        reject(new Error(`GitHub release lookup failed (HTTP ${response.statusCode}); no credentials or redirects are used.`));
        return;
      }
      response.on("data", (chunk: Buffer) => {
        size += chunk.length;
        if (size > 4 * 1024 ** 2) response.destroy(new Error("GitHub release response exceeds limit."));
        else chunks.push(chunk);
      });
      response.on("end", () => {
        try { done(JSON.parse(Buffer.concat(chunks).toString("utf8"))); }
        catch { reject(new Error("Invalid GitHub release JSON.")); }
      });
    });
    req.setTimeout(30_000, () => req.destroy(new Error("GitHub release lookup timed out.")));
    req.on("error", reject);
  });
  const [latest, recent] = await Promise.all([read(`${REPOSITORY}/latest`), read(`${REPOSITORY}?per_page=10`)]);
  if (!Array.isArray(recent)) throw new Error("Invalid GitHub release list.");
  const releases = [parseRelease(latest), ...recent.filter(value => record(value) && value.draft === false).map(parseRelease)];
  return [...new Map(releases.map(release => [release.tag, release])).values()];
}

export function backendConfig(directory: string, port: number, model: boolean): object {
  if (!Number.isInteger(port) || port < 1024 || port > 65535) throw new Error("Choose a port from 1024 to 65535.");
  return {
    host: "127.0.0.1", port, worker_threads: Math.max(1, Math.min(4, cpus().length)),
    storage: { rocksdb_path: join(directory, "data"), memtable_size_mb: 64, block_cache_size_mb: 128 },
    llm: {
      enabled: model, required: model, auto_download: false,
      model_path: join(directory, "models", SMOKE_MODEL.filename), model_id: "tinyllama",
      gpu_layers: 0, context_size: 2048, threads: Math.max(1, Math.min(4, cpus().length))
    },
    tracing: { enabled: false }, sharding: { enabled: false }
  };
}

export async function ensurePortFree(port: number): Promise<void> {
  await new Promise<void>((done, reject) => {
    const server = createServer();
    server.once("error", () => reject(new Error(`127.0.0.1:${port} is already in use or unavailable; the existing listener was not touched.`)));
    server.listen({ host: "127.0.0.1", port, exclusive: true }, () => server.close(error => error ? reject(error) : done()));
  });
}

export async function hashFile(path: string, signal: AbortSignal): Promise<string> {
  const hash = createHash("sha256");
  for await (const chunk of createReadStream(path, { signal })) hash.update(chunk);
  return hash.digest("hex");
}

export async function installBackend(
  root: string, release: BackendRelease, asset: ReleaseAsset, port: number, model: boolean,
  repositoryId: string, signal: AbortSignal, progress: (message: string) => void
): Promise<Installation> {
  if (!release.assets.some(item => item.source === asset.source && item.sha256 === asset.sha256 && item.size === asset.size)) {
    throw new Error("Package does not belong to selected release.");
  }
  backendConfig(root, port, model);
  await fs.mkdir(root, { recursive: true, mode: 0o700 });
  const realRoot = await fs.realpath(root);
  if (!/^[0-9a-f]{64}$/.test(repositoryId)) throw new Error("Invalid repository identity.");
  const runtimeIdentity = createHash("sha256")
    .update(JSON.stringify([release.tag, asset.source, asset.sha256]))
    .digest("hex");
  const runtimesRoot = join(realRoot, "runtimes");
  const contextRoot = join(realRoot, "repositories");
  await fs.mkdir(runtimesRoot, { recursive: true, mode: 0o700 });
  await fs.mkdir(contextRoot, { recursive: true, mode: 0o700 });
  const runtimeDirectory = join(runtimesRoot, runtimeIdentity);
  const directory = join(contextRoot, repositoryId);
  const attempt = directory;
  try {
    await fs.mkdir(attempt, { recursive: false, mode: 0o700 });
  } catch (error) {
    if ((error as NodeJS.ErrnoException).code === "EEXIST") {
      throw new Error("This repository already has an installation context; resume it instead of replacing it.");
    }
    throw error;
  }
  let committed = false;
  const ownerToken = randomUUID();
  try {
    await fs.writeFile(join(attempt, ".provision-owner.json"), JSON.stringify({
      owner: ownerToken, repository_id: repositoryId, created_at: new Date().toISOString()
    }), { flag: "wx", mode: 0o600 });
    await ensurePortFree(port);
    const disk = await fs.statfs(realRoot);
    if (disk.bavail * disk.bsize < asset.size + 6 * 1024 ** 3 + (model ? SMOKE_MODEL.maxBytes : 0)) {
      throw new Error("Insufficient free disk space: reserve package size plus 6 GiB extraction budget and the optional model.");
    }
    let executable: string;
    if (await pathExists(runtimeDirectory)) {
      const runtime = await loadRuntime(root, runtimeDirectory, signal, {
        release: release.tag,
        asset: asset.name,
        source: asset.source,
        packageSha256: asset.sha256
      });
      executable = runtime.executable;
    } else {
      const staging = await fs.mkdtemp(join(runtimesRoot, ".runtime-"));
      try {
        progress(`Downloading ${asset.name}`);
        const archive = await downloadRelease({
          source: asset.source, sha256: asset.sha256, directory: staging, filename: asset.name,
          maxBytes: asset.size, signal, onProgress: bytes => progress(`Backend ${(bytes / 1048576).toFixed(0)} / ${(asset.size / 1048576).toFixed(0)} MiB`)
        });
        progress("Verifying and extracting backend (no installer scripts)");
        const bin = join(staging, "backend");
        await extractBackend(archive, bin, signal);
        await fs.unlink(archive);
        executable = await findBackend(bin, process.platform === "win32");
        const executableSha256 = await hashFile(executable, signal);
        await fs.writeFile(join(staging, "runtime.json"), JSON.stringify({
          directory: runtimeDirectory, executable: executable.replace(staging, runtimeDirectory),
          executableSha256, release: release.tag,
          asset: asset.name, source: asset.source, sha256: asset.sha256
        }, null, 2), { flag: "wx", mode: 0o600 });
        signal.throwIfAborted();
        try {
          await fs.rename(staging, runtimeDirectory);
          executable = executable.replace(staging, runtimeDirectory);
        } catch (error) {
          const code = (error as NodeJS.ErrnoException).code;
          if (code !== "EEXIST" && code !== "ENOTEMPTY" && code !== "EPERM") throw error;
          if (code === "EPERM" && !await pathExists(runtimeDirectory)) throw error;
          const runtime = await loadRuntime(root, runtimeDirectory, signal, {
            release: release.tag,
            asset: asset.name,
            source: asset.source,
            packageSha256: asset.sha256,
            executableSha256
          });
          executable = runtime.executable;
        }
      } finally {
        await fs.rm(staging, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 }).catch(() => undefined);
      }
    }
    if (model) {
      const models = join(attempt, "models");
      await fs.mkdir(models, { mode: 0o700 });
      progress("Downloading pinned TinyLlama smoke model");
      await downloadModel({
        ...SMOKE_MODEL, directory: models, signal,
        onProgress: bytes => progress(`Model ${(bytes / 1048576).toFixed(0)} MiB / at most 700 MiB`)
      });
    }
    const config = join(attempt, "server.json");
    await fs.writeFile(config, JSON.stringify(backendConfig(directory, port, model), null, 2), { flag: "wx", mode: 0o600 });
    const installation: Installation = {
      directory, runtimeIdentity, executable, config: join(directory, "server.json"), model, tag: release.tag, port,
      executableSha256: await hashFile(executable, signal), configSha256: await hashFile(config, signal),
      packageName: asset.name, packageSource: asset.source, packageSha256: asset.sha256
    };
    await fs.writeFile(join(attempt, "receipt.json"), JSON.stringify({
      ...installation, repositoryId, asset: asset.name, source: asset.source, sha256: asset.sha256
    }, null, 2), { flag: "wx", mode: 0o600 });
    signal.throwIfAborted();
    committed = true;
    return installation;
  } finally {
    if (!committed) {
      await removeOwnedAttempt(attempt, repositoryId, ownerToken);
    }
  }
}

async function removeOwnedAttempt(path: string, repositoryId: string, owner: string): Promise<void> {
  const markerPath = join(path, ".provision-owner.json");
  try {
    const markerStat = await fs.lstat(markerPath);
    if (markerStat.isSymbolicLink() || !markerStat.isFile() || markerStat.size > 4096) return;
    const marker: unknown = JSON.parse(await fs.readFile(markerPath, "utf8"));
    if (!record(marker) || marker.owner !== owner || marker.repository_id !== repositoryId) return;
  } catch {
    return;
  }
  await fs.rm(path, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 });
}

async function loadRuntime(root: string, directory: string, signal: AbortSignal, expected: {
  release: string;
  asset: string;
  source: string;
  packageSha256: string;
  executableSha256?: string;
}): Promise<{
  executable: string; executableSha256: string; release: string;
  packageSha256: string;
}> {
  const actualRoot = await fs.realpath(root);
  const actual = await fs.realpath(directory);
  const local = relative(actualRoot, actual);
  if (!/^runtimes[\\/][0-9a-f]{64}$/.test(local)) throw new Error("Runtime is not inside extension storage.");
  const receiptPath = join(actual, "runtime.json");
  const receiptStat = await fs.lstat(receiptPath);
  if (receiptStat.isSymbolicLink() || !receiptStat.isFile() || receiptStat.size > 16_384) {
    throw new Error("Invalid backend runtime receipt.");
  }
  const bytes = await fs.readFile(receiptPath);
  if (bytes.length > 16_384) throw new Error("Invalid backend runtime receipt.");
  const value: unknown = JSON.parse(bytes.toString("utf8"));
  if (!record(value) || value.directory !== actual || typeof value.executable !== "string" ||
      typeof value.executableSha256 !== "string" || !/^[0-9a-f]{64}$/.test(value.executableSha256) ||
      typeof value.release !== "string" ||
      typeof value.asset !== "string" || typeof value.source !== "string" ||
      typeof value.sha256 !== "string" || !/^[0-9a-f]{64}$/.test(value.sha256) ||
      value.release !== expected.release || value.asset !== expected.asset ||
      value.source !== expected.source || value.sha256 !== expected.packageSha256 ||
      (expected.executableSha256 !== undefined && value.executableSha256 !== expected.executableSha256)) {
    throw new Error("Invalid backend runtime receipt.");
  }
  const executable = await findBackend(join(actual, "backend"), process.platform === "win32");
  if (executable !== value.executable || await hashFile(executable, signal) !== value.executableSha256) {
    throw new Error("Installed backend runtime changed. Review it before a new repository start.");
  }
  return {
    executable,
    executableSha256: value.executableSha256,
    release: value.release,
    packageSha256: value.sha256
  };
}

async function pathExists(path: string): Promise<boolean> {
  try { await fs.lstat(path); return true; }
  catch (error) {
    if ((error as NodeJS.ErrnoException).code === "ENOENT") return false;
    throw error;
  }
}

export async function recoverOrphanInstallation(
  root: string,
  repositoryId: string,
  expected: Omit<ExpectedInstallation, "repositoryId">,
  signal: AbortSignal
): Promise<Installation | undefined> {
  const directory = join(root, "repositories", repositoryId);
  try {
    await fs.lstat(directory);
  } catch (error) {
    if ((error as NodeJS.ErrnoException).code === "ENOENT") return undefined;
    throw error;
  }
  try {
    return await loadInstallation(root, directory, signal, { repositoryId, ...expected });
  } catch (error) {
    throw new Error(
      `Installation recovery refused: repository context ${repositoryId} is incomplete or does not match ` +
      `the expected release/package. Existing data was not changed. ${String(error)}`
    );
  }
}

export async function loadInstallation(
  root: string,
  directory: string,
  signal: AbortSignal,
  expected?: ExpectedInstallation
): Promise<Installation> {
  const actualRoot = await fs.realpath(root);
  const actual = await fs.realpath(directory);
  const local = relative(actualRoot, actual);
  if (!/^repositories[\\/][0-9a-f]{64}$/.test(local)) throw new Error("Installation is not inside this extension's repository setup storage.");
  const receiptPath = join(actual, "receipt.json");
  if ((await fs.lstat(receiptPath)).isSymbolicLink()) throw new Error("Installation contains unexpected links.");
  if ((await fs.stat(receiptPath)).size > 16_384) throw new Error("Invalid backend receipt.");
  const bytes = await fs.readFile(receiptPath);
  if (bytes.length > 16_384) throw new Error("Invalid backend receipt.");
  const value: unknown = JSON.parse(bytes.toString("utf8"));
  if (!record(value) || value.directory !== actual || typeof value.executable !== "string" ||
      typeof value.repositoryId !== "string" || value.repositoryId !== basename(actual) ||
      typeof value.runtimeIdentity !== "string" || !/^[0-9a-f]{64}$/.test(value.runtimeIdentity) ||
      typeof value.config !== "string" || value.config !== join(actual, "server.json") ||
      typeof value.tag !== "string" || !/^v[0-9][A-Za-z0-9._-]{0,100}$/.test(value.tag) ||
      typeof value.model !== "boolean" || typeof value.port !== "number" ||
      typeof value.executableSha256 !== "string" || !/^[0-9a-f]{64}$/.test(value.executableSha256) ||
      typeof value.configSha256 !== "string" || !/^[0-9a-f]{64}$/.test(value.configSha256) ||
      typeof value.asset !== "string" || value.asset.length === 0 ||
      typeof value.source !== "string" || value.source.length === 0 ||
      typeof value.sha256 !== "string" || !/^[0-9a-f]{64}$/.test(value.sha256) ||
      value.packageName !== value.asset || value.packageSource !== value.source ||
      value.packageSha256 !== value.sha256) throw new Error("Invalid backend receipt.");
  if (expected && (
      value.repositoryId !== expected.repositoryId ||
      value.tag !== expected.release ||
      value.asset !== expected.packageName ||
      value.source !== expected.packageSource ||
      value.sha256 !== expected.packageSha256 ||
      value.port !== expected.port
    )) {
    throw new Error("Backend receipt does not match the expected repository, release, package or port.");
  }
  const runtimeDirectory = join(await fs.realpath(root), "runtimes", value.runtimeIdentity);
  const runtime = await loadRuntime(root, runtimeDirectory, signal, {
    release: value.tag,
    asset: value.asset,
    source: value.source,
    packageSha256: value.sha256
  });
  const executable = runtime.executable;
  if (executable !== value.executable || await fs.realpath(executable) !== executable ||
      await fs.realpath(value.config) !== value.config ||
      await hashFile(executable, signal) !== value.executableSha256 ||
      await hashFile(value.config, signal) !== value.configSha256 ||
      (value.model && await hashFile(join(actual, "models", SMOKE_MODEL.filename), signal) !== SMOKE_MODEL.sha256)) {
    throw new Error("Installed backend, configuration or model changed. Review it before a new installation.");
  }
  backendConfig(actual, value.port, value.model);
  return {
    directory: actual, runtimeIdentity: value.runtimeIdentity,
    executable, config: value.config, tag: value.tag, model: value.model, port: value.port,
    executableSha256: value.executableSha256, configSha256: value.configSha256,
    packageName: value.asset, packageSource: value.source, packageSha256: value.sha256
  };
}

export function backendEnvironment(): NodeJS.ProcessEnv {
  const env: NodeJS.ProcessEnv = {};
  // Do not forward workspace secrets, NODE_OPTIONS, loader overrides or THEMIS_* overrides.
  for (const key of ["SystemRoot", "WINDIR", "TEMP", "TMP", "HOME", "USERPROFILE", "LANG"]) {
    if (process.env[key]) env[key] = process.env[key];
  }
  env.THEMIS_DISABLE_AUTO_DOWNLOAD = "1";
  env.THEMIS_ENTITY_TRUSTED_SINGLE_TENANT = "1";
  env.THEMIS_WAL_GRPC_HOST = "127.0.0.1";
  env.THEMIS_WAL_GRPC_ALLOW_INSECURE = "false";
  return env;
}

export class BackendProcess {
  private child: ChildProcess | undefined;
  private closed: Promise<void> | undefined;
  private repositoryId: string | undefined;
  private expectedStop = false;
  private exitListener: ((event: {
    repositoryId: string;
    pid: number | null;
    expected: boolean;
    error: Error;
  }) => void | Promise<void>) | undefined;
  get running(): boolean { return this.child !== undefined; }
  get ownedRepositoryId(): string | undefined { return this.repositoryId; }
  get pid(): number | undefined { return this.child?.pid; }

  onExit(listener: typeof this.exitListener): void {
    this.exitListener = listener;
  }

  async stop(): Promise<void> {
    const child = this.child;
    if (!child) return;
    this.expectedStop = true;
    if (!child.kill()) throw new Error("Could not signal the owned backend; check its process status.");
    const stopped = await Promise.race([this.closed!.then(() => true), delay(5000, false, { ref: false })]);
    if (!stopped) {
      if (!child.kill("SIGKILL") || !await Promise.race([this.closed!.then(() => true), delay(5000, false, { ref: false })])) {
        throw new Error("Owned backend did not stop within 10 seconds. Data was retained; check its process status.");
      }
    }
  }

  dispose(): void {
    this.expectedStop = true;
    this.child?.kill();
  }

  async start(
    installation: Installation,
    repositoryId: string,
    signal: AbortSignal,
    log: (message: string) => void
  ): Promise<void> {
    if (this.child) throw new Error("This window already owns a backend. Stop it before starting another.");
    await ensurePortFree(installation.port);
    signal.throwIfAborted();
    const binaryDirectory = dirname(installation.executable);
    // Portable packages keep resource/config files next to their bin/ directory.
    const workingDirectory = basename(binaryDirectory).toLowerCase() === "bin" ? dirname(binaryDirectory) : binaryDirectory;
    const child = spawn(installation.executable, [
      "--config", installation.config, "--host", "127.0.0.1",
      "--port", String(installation.port), "--data-dir", join(installation.directory, "data")
    ], { cwd: workingDirectory, env: backendEnvironment(), windowsHide: true, shell: false, stdio: ["ignore", "pipe", "pipe"] });
    this.child = child;
    this.repositoryId = repositoryId;
    this.expectedStop = false;
    const childPid = child.pid ?? null;
    let failure: Error | undefined;
    child.on("error", error => { failure = error; });
    this.closed = new Promise(done => child.once("close", (code, sig) => {
      const windowsPolicyBlocked = code !== null && (code >>> 0) === 0xC0E90002;
      failure ??= new Error(windowsPolicyBlocked
        ? "Windows application control refused a native image (0xC0E90002). Inspect Windows Code Integrity events and use a corrected official release or an existing backend. Do not disable Windows protections. Installed files and data were retained."
        : `Backend exited (${sig ?? code}). See setup output; installed files and data were retained.`);
      log(failure.message);
      this.child = undefined;
      this.repositoryId = undefined;
      try {
        void this.exitListener?.({
          repositoryId, pid: childPid, expected: this.expectedStop, error: failure
        });
      } catch { /* registry reconciliation is best-effort after an already observed exit */ }
      done();
    }));
    child.stdout?.on("data", (data: Buffer) => log(data.toString("utf8")));
    child.stderr?.on("data", (data: Buffer) => log(data.toString("utf8")));
    try {
      const origin = `http://127.0.0.1:${installation.port}`;
      const deadline = Date.now() + 120_000;
      while (Date.now() < deadline) {
        signal.throwIfAborted();
        if (failure) throw failure;
        const health = await new DevDbClient(origin, undefined, 1000).checkHealth();
        if (health.status === "reachable") {
          if (installation.model) await smokeInference(installation.port, signal);
          signal.throwIfAborted();
          if (failure) throw failure;
          return;
        }
        await delay(500, undefined, { signal });
      }
      throw new Error("Backend health/version did not become reachable within 120 seconds. Check setup output.");
    } catch (error) {
      await this.stop();
      throw error;
    }
  }
}

async function smokeInference(port: number, signal: AbortSignal): Promise<void> {
  await new Promise<void>((done, reject) => {
    const body = JSON.stringify({ prompt: "Complete with one word: The sky is", max_tokens: 8, temperature: 0, model: "tinyllama" });
    const req = http.request({
      hostname: "127.0.0.1", port, path: "/api/v1/llm/inference", method: "POST",
      agent: false, signal: AbortSignal.any([signal, AbortSignal.timeout(120_000)]),
      headers: { "Content-Type": "application/json", "Content-Length": Buffer.byteLength(body) }
    }, response => {
      let text = "";
      response.on("error", reject);
      response.on("data", (chunk: Buffer) => {
        if (Buffer.byteLength(text) + chunk.length > 65_536) response.destroy(new Error("Inference response exceeds limit."));
        else text += chunk.toString("utf8");
      });
      response.on("end", () => {
        try {
          const value: unknown = JSON.parse(text);
          if (response.statusCode !== 200 || !record(value) || typeof value.text !== "string" || !value.text.trim() ||
              typeof value.tokens_generated !== "number" || !Number.isInteger(value.tokens_generated) ||
              value.tokens_generated < 1 || value.tokens_generated > 8) throw new Error();
          done();
        } catch { reject(new Error("TinyLlama test inference failed or returned no generated tokens. Health alone is not model readiness.")); }
      });
    });
    req.setTimeout(120_000, () => req.destroy(new Error("Test inference timed out.")));
    req.on("error", reject);
    req.end(body);
  });
}
