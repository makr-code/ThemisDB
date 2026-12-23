import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import childProcesses from "node:child_process";
import { promises as fs } from "node:fs";
import { createServer as createHttpServer } from "node:http";
import { createServer } from "node:net";
import { join } from "node:path";
import { PassThrough, Readable } from "node:stream";
import { mock, test } from "node:test";
import { gzipSync } from "node:zlib";
import { Header } from "tar";
import { archivePath, extractBackend, findBackend } from "../backendArchive";
import { BackendProcess, backendConfig, backendEnvironment, ensurePortFree, hashFile, installBackend, loadInstallation, parseRelease, platformAsset, recoverOrphanInstallation } from "../backendSetup";
import { downloadRelease } from "../modelDownload";
import * as downloads from "../modelDownload";

const digest = "a".repeat(64);
function release(name = "ThemisDB-COMMUNITY-2.4.0-alpha-windows-x64.zip") {
  return {
    tag_name: "v2.4.0-alpha", draft: false, prerelease: false,
    assets: [{
      name, state: "uploaded", digest: `sha256:${digest}`, size: 100,
      browser_download_url: `https://github.com/makr-code/ThemisDB/releases/download/v2.4.0-alpha/${name}`
    }]
  };
}
async function fixture(fn: (dir: string) => Promise<void>) {
  const dir = await fs.mkdtemp(join(process.cwd(), ".setup-test-"));
  try { await fn(dir); } finally { await fs.rm(dir, { recursive: true, force: true, maxRetries: 5, retryDelay: 100 }); }
}
function tarball(entries: Array<{ name: string; text?: string; type?: "File" | "SymbolicLink" | "Link"; size?: number }>): Buffer {
  const blocks: Buffer[] = [];
  for (const entry of entries) {
    const data = Buffer.from(entry.text ?? "");
    const header = new Header({
      path: entry.name, type: entry.type ?? "File", size: entry.size ?? data.length,
      mode: 0o755, linkpath: entry.type ? "../../outside" : undefined
    });
    header.encode();
    blocks.push(Buffer.from(header.block!), data, Buffer.alloc((512 - data.length % 512) % 512));
  }
  return gzipSync(Buffer.concat([...blocks, Buffer.alloc(1024)]));
}
function zipfile(entries: Array<{ name: string; text?: string; mode?: number; size?: number }>): Buffer {
  const files: Buffer[] = [];
  const central: Buffer[] = [];
  let offset = 0;
  for (const entry of entries) {
    const name = Buffer.from(entry.name);
    const data = Buffer.from(entry.text ?? "");
    const local = Buffer.alloc(30);
    local.writeUInt32LE(0x04034b50);
    local.writeUInt16LE(20, 4);
    local.writeUInt32LE(data.length, 18);
    local.writeUInt32LE(entry.size ?? data.length, 22);
    local.writeUInt16LE(name.length, 26);
    const directory = Buffer.alloc(46);
    directory.writeUInt32LE(0x02014b50);
    directory.writeUInt16LE(3 * 256 + 20, 4);
    directory.writeUInt16LE(20, 6);
    directory.writeUInt32LE(data.length, 20);
    directory.writeUInt32LE(entry.size ?? data.length, 24);
    directory.writeUInt16LE(name.length, 28);
    directory.writeUInt32LE(((entry.mode ?? 0x8000) << 16) >>> 0, 38);
    directory.writeUInt32LE(offset, 42);
    files.push(local, name, data);
    central.push(directory, name);
    offset += local.length + name.length + data.length;
  }
  const end = Buffer.alloc(22);
  end.writeUInt32LE(0x06054b50);
  end.writeUInt16LE(entries.length, 8);
  end.writeUInt16LE(entries.length, 10);
  end.writeUInt32LE(Buffer.concat(central).length, 12);
  end.writeUInt32LE(offset, 16);
  return Buffer.concat([...files, ...central, end]);
}

test("release resolver rejects draft and unsafe identity; alpha remains a preview even when GitHub says otherwise", () => {
  const value = release();
  const parsed = parseRelease(value);
  assert.equal(parsed.preview, true);
  assert.equal(platformAsset(parsed, "win32", "x64").sha256, digest);
  for (const invalid of [{ ...value, draft: true }, { ...value, tag_name: "../outside" }, { ...value, assets: null }]) {
    assert.throws(() => parseRelease(invalid));
  }
  for (const change of [
    { digest: undefined }, { digest: "sha256:bad" }, { size: 3 * 1024 ** 3 },
    { browser_download_url: value.assets[0].browser_download_url.replace("github.com", "evil.example") },
    { state: "new" }
  ]) {
    const rejected = parseRelease({ ...value, assets: [{ ...value.assets[0], ...change }] });
    assert.throws(() => platformAsset(rejected, "win32", "x64"), /no unique/);
  }
  assert.throws(() => platformAsset(parsed, "linux", "x64"), /no unique/);
  assert.throws(() => platformAsset(parsed, "win32", "arm64"), /no unique/);
  assert.throws(() => platformAsset({ ...parsed, assets: [...parsed.assets, ...parsed.assets] }, "win32", "x64"), /no unique/);
  assert.equal(platformAsset(parseRelease(release("themisdb-2.4.0-alpha-Linux-aarch64.tar.gz")), "linux", "arm64").size, 100);
  for (const name of ["ThemisDB-ENTERPRISE-2.4.0-alpha-windows-x64.zip",
    "ThemisDB-2.4.0-alpha-ENTERPRISE-Windows-x64.zip", "ThemisDB-MINIMAL-2.4.0-alpha-windows-x64.zip"]) {
    assert.throws(() => platformAsset(parseRelease(release(name)), "win32", "x64"), /no unique/);
  }
});

test("archive paths reject traversal, alternate separators, Windows streams and device names", () => {
  assert.equal(archivePath("package/bin/themis_server"), "package/bin/themis_server");
  for (const name of ["/absolute", "../outside", "a/../outside", "a\\outside", "C:/outside",
    "a/file:stream", "NUL.txt", "a/COM1", "a//b", "a/./b", "a/file."]) {
    assert.throws(() => archivePath(name), /Unsafe/);
  }
});

test("portable tar extracts regular files in staging and identifies exactly one backend", () => fixture(async dir => {
  const archive = join(dir, "package.tar.gz");
  await fs.writeFile(archive, tarball([{ name: "./package/bin/themis_server", text: "backend fixture" }]));
  const destination = join(dir, "out");
  await extractBackend(archive, destination, new AbortController().signal);
  assert.equal(await fs.readFile(await findBackend(destination, false), "utf8"), "backend fixture");
  await fs.writeFile(join(destination, "themis_server"), "second");
  await assert.rejects(findBackend(destination, false), /exactly one/);
}));

test("portable ZIP extracts without executable hooks and rejects duplicate destinations", () => fixture(async dir => {
  const archive = join(dir, "package.zip");
  await fs.writeFile(archive, zipfile([{ name: "bin/themis_server.exe", text: "ZIP fixture" }]));
  const destination = join(dir, "good");
  await extractBackend(archive, destination, new AbortController().signal);
  assert.equal(await fs.readFile(await findBackend(destination, true), "utf8"), "ZIP fixture");
  await fs.writeFile(archive, zipfile([{ name: "BIN/file" }, { name: "bin/FILE" }]));
  await assert.rejects(extractBackend(archive, join(dir, "duplicate"), new AbortController().signal), /Duplicate/);
}));

test("Windows package admission rejects OS DLLs but preserves redistributable and third-party runtimes", () => fixture(async dir => {
  const archive = join(dir, "package.zip");
  await fs.writeFile(archive, zipfile([
    { name: "bin/themis_server.exe" }, { name: "bin/vcruntime140.dll" },
    { name: "bin/msvcp140.dll" }, { name: "bin/libcrypto-3-x64.dll" }
  ]));
  const accepted = join(dir, "accepted");
  await extractBackend(archive, accepted, new AbortController().signal);
  assert.equal(await findBackend(accepted, true), join(accepted, "bin", "themis_server.exe"));
  for (const name of ["bcrypt.dll", "KERNEL32.DLL"]) {
    await fs.writeFile(archive, zipfile([{ name: `bin/${name}` }]));
    await assert.rejects(extractBackend(archive, join(dir, name), new AbortController().signal),
      /OS-owned DLL.*corrected official release.*Do not remove DLLs/);
  }
  await fs.writeFile(join(accepted, "bin", "BcRyPt.DlL"), "old installed package");
  await assert.rejects(findBackend(accepted, true), /OS-owned DLL/);
}));

test("both archive formats reject traversal, links, decompression size abuse and cancellation", () => fixture(async dir => {
  let n = 0;
  for (const [suffix, bytes] of [
    [".zip", zipfile([{ name: "../outside", text: "bad" }])],
    [".zip", zipfile([{ name: "link", mode: 0xa000, text: "../../outside" }])],
    [".zip", zipfile([{ name: "file", size: 0xffffffff }])],
    [".tar.gz", tarball([{ name: "../outside", text: "bad" }])],
    [".tar.gz", tarball([{ name: "link", type: "SymbolicLink" }])],
    [".tar.gz", tarball([{ name: "link", type: "Link" }])],
    [".tar.gz", tarball([{ name: "huge", size: 7 * 1024 ** 3 }])]
  ] as const) {
    const archive = join(dir, `bad-${n}${suffix}`);
    await fs.writeFile(archive, bytes);
    await assert.rejects(extractBackend(archive, join(dir, `out-${n++}`), new AbortController().signal));
  }
  await assert.rejects(fs.stat(join(dir, "outside")), { code: "ENOENT" });
  const controller = new AbortController();
  controller.abort();
  await assert.rejects(extractBackend(join(dir, "missing.zip"), join(dir, "cancelled"), controller.signal), /abort/i);
  await assert.rejects(fs.stat(join(dir, "cancelled")), { code: "ENOENT" });
}));

test("official release download verifies digest across approved CDN redirects and cannot overwrite", () => fixture(async dir => {
  const data = Buffer.from("PK synthetic archive bytes");
  const sha256 = createHash("sha256").update(data).digest("hex");
  const opts = {
    source: release().assets[0].browser_download_url, directory: dir, filename: "backend.zip",
    sha256, maxBytes: data.length, signal: new AbortController().signal
  };
  let count = 0;
  const reply = (statusCode: number, chunks: Buffer[], headers: Record<string, string> = {}) =>
    Object.assign(Readable.from(chunks), { statusCode, headers });
  await downloadRelease(opts, async () => ++count === 1
    ? reply(302, [], { location: "https://release-assets.githubusercontent.com/file?signature=approved" })
    : reply(200, [data], { "content-length": String(data.length) }));
  assert.deepEqual(await fs.readFile(join(dir, opts.filename)), data);
  await assert.rejects(downloadRelease(opts, async () => reply(200, [data])));
  await assert.rejects(downloadRelease({ ...opts, filename: "bad.zip" }, async () =>
    reply(302, [], { location: "https://release-assets.githubusercontent.com.evil.example/file" })), /redirect/);
  await assert.rejects(downloadRelease({ ...opts, source: opts.source.replace("makr-code", "attacker") }));
  await assert.rejects(downloadRelease({ ...opts, filename: "wrong.zip", sha256: "0".repeat(64) }, async () => reply(200, [data])), /SHA-256/);
  const controller = new AbortController();
  await assert.rejects(downloadRelease({
    ...opts, filename: "cancelled.zip", signal: controller.signal, onProgress: () => controller.abort()
  }, async () => reply(200, [data])), /cancelled/);
  assert.deepEqual(await fs.readdir(dir), ["backend.zip"]);
}));

test("backend config isolates storage, disables implicit downloads and defaults to CPU; child environment drops overrides and secrets", () => {
  const config = backendConfig("isolated", 28092, true) as {
    host: string; storage: { rocksdb_path: string }; llm: { auto_download: boolean; required: boolean; gpu_layers: number }
  };
  assert.equal(config.host, "127.0.0.1");
  assert.equal(config.storage.rocksdb_path, join("isolated", "data"));
  assert.equal(config.llm.auto_download, false);
  assert.equal(config.llm.required, true);
  assert.equal(config.llm.gpu_layers, 0);
  assert.throws(() => backendConfig("isolated", 80, false));
  const saved = process.env.THEMIS_HOST;
  process.env.THEMIS_HOST = "0.0.0.0";
  try {
    assert.equal(backendEnvironment().THEMIS_HOST, undefined);
    assert.equal(backendEnvironment().THEMIS_WAL_GRPC_HOST, "127.0.0.1");
    assert.equal(backendEnvironment().THEMIS_ENTITY_TRUSTED_SINGLE_TENANT, "1");
    assert.equal(backendEnvironment().NODE_OPTIONS, undefined);
    assert.equal(backendEnvironment().GITHUB_TOKEN, undefined);
  } finally {
    if (saved === undefined) delete process.env.THEMIS_HOST; else process.env.THEMIS_HOST = saved;
  }
});

test("occupied ports are refused and the existing listener is left running", async () => {
  const server = createServer();
  await new Promise<void>(done => server.listen(0, "127.0.0.1", done));
  const address = server.address();
  assert.ok(address && typeof address !== "string");
  try {
    await assert.rejects(ensurePortFree(address.port), /already in use/);
    assert.equal(server.listening, true);
  } finally { await new Promise<void>((done, reject) => server.close(error => error ? reject(error) : done())); }
});

test("resume verifies installation confinement, executable/config hashes and missing model before launch", () => fixture(async root => {
  const repositoryId = digest;
  const runtimeIdentity = "b".repeat(64);
  const directory = join(root, "repositories", repositoryId);
  const runtimeDirectory = join(root, "runtimes", runtimeIdentity);
  const bin = join(runtimeDirectory, "backend");
  await fs.mkdir(bin, { recursive: true });
  await fs.mkdir(directory, { recursive: true });
  const executable = join(bin, process.platform === "win32" ? "themis_server.exe" : "themis_server");
  const config = join(directory, "server.json");
  await fs.writeFile(executable, "never executed");
  await fs.writeFile(config, JSON.stringify(backendConfig(directory, 28092, false)));
  const signal = new AbortController().signal;
  await fs.writeFile(join(runtimeDirectory, "runtime.json"), JSON.stringify({
    directory: runtimeDirectory, executable, executableSha256: await hashFile(executable, signal),
    model: false, release: "v2.4.0-alpha",
    asset: "backend.zip",
    source: "https://github.com/makr-code/ThemisDB/releases/download/v2.4.0-alpha/backend.zip",
    sha256: digest
  }));
  const receipt = {
    directory, repositoryId, runtimeIdentity, executable, config, model: false, tag: "v2.4.0-alpha", port: 28092,
    executableSha256: await hashFile(executable, signal), configSha256: await hashFile(config, signal),
    asset: "backend.zip", source: "https://github.com/makr-code/ThemisDB/releases/download/v2.4.0-alpha/backend.zip",
    sha256: digest, packageName: "backend.zip",
    packageSource: "https://github.com/makr-code/ThemisDB/releases/download/v2.4.0-alpha/backend.zip",
    packageSha256: digest
  };
  await fs.writeFile(join(directory, "receipt.json"), JSON.stringify(receipt));
  assert.deepEqual(await loadInstallation(root, directory, signal), {
    directory, runtimeIdentity, executable, config, model: false, tag: "v2.4.0-alpha", port: 28092,
    executableSha256: receipt.executableSha256, configSha256: receipt.configSha256,
    packageName: receipt.asset, packageSource: receipt.source, packageSha256: receipt.sha256
  });
  assert.deepEqual(await recoverOrphanInstallation(root, repositoryId, {
    release: receipt.tag,
    packageName: receipt.packageName,
    packageSource: receipt.packageSource,
    packageSha256: receipt.packageSha256,
    port: receipt.port
  }, signal), await loadInstallation(root, directory, signal));
  await assert.rejects(recoverOrphanInstallation(root, repositoryId, {
    release: "v9.9.9",
    packageName: receipt.packageName,
    packageSource: receipt.packageSource,
    packageSha256: receipt.packageSha256,
    port: receipt.port
  }, signal), /recovery refused.*does not match.*not changed/i);
  await fs.appendFile(config, " ");
  await assert.rejects(loadInstallation(root, directory, signal), /changed/);
  await fs.writeFile(config, JSON.stringify(backendConfig(directory, 28092, false)));
  await fs.writeFile(join(directory, "receipt.json"), JSON.stringify({ ...receipt, model: true }));
  await assert.rejects(loadInstallation(root, directory, signal), /ENOENT/);
  await assert.rejects(loadInstallation(root, root, signal), /inside/);
}));

test("spawn failure is surfaced, clears ownership and does not leave a managed process", () => fixture(async directory => {
  const process = new BackendProcess();
  await assert.rejects(process.start({
    directory, runtimeIdentity: digest, executable: join(directory, "missing-backend"), config: join(directory, "server.json"),
    executableSha256: digest, configSha256: digest, packageName: "backend.zip",
    packageSource: "https://github.com/example/backend.zip", packageSha256: digest,
    port: 0, model: false, tag: "v2.4.0-alpha"
  }, digest, new AbortController().signal, () => undefined), /ENOENT|exited/);
  assert.equal(process.running, false);
  await process.stop();
}));

test("installation reuses the verified runtime while retaining isolated repository contexts", () => fixture(async root => {
  const server = createServer();
  await new Promise<void>(done => server.listen(0, "127.0.0.1", done));
  const address = server.address();
  assert.ok(address && typeof address !== "string");
  const port = address.port;
  await new Promise<void>((done, reject) => server.close(error => error ? reject(error) : done()));
  const parsed = parseRelease(release());
  const disk = mock.method(fs, "statfs", async () => ({
    type: 0, bsize: 1, blocks: 8 * 1024 ** 3,
    bfree: 8 * 1024 ** 3, bavail: 8 * 1024 ** 3, files: 0, ffree: 0
  }));
  const stub = mock.method(downloads, "downloadRelease", async (options: downloads.DownloadOptions) => {
    const target = join(options.directory, options.filename);
    await fs.writeFile(target, zipfile([{
      name: process.platform === "win32" ? "bin/themis_server.exe" : "bin/themis_server", text: "not executed"
    }]));
    return target;
  });
  try {
    const signal = new AbortController().signal;
    const installed = await installBackend(root, parsed, parsed.assets[0], port, false, digest, signal, () => undefined);
    assert.deepEqual(await loadInstallation(root, installed.directory, signal), installed);
    assert.deepEqual((await fs.readdir(root)).sort(), ["repositories", "runtimes"]);
    await fs.writeFile(join(installed.directory, "retained-data"), "must remain");
    const raceId = "d".repeat(64);
    const raced = await Promise.allSettled([
      installBackend(root, parsed, parsed.assets[0], port, false, raceId, signal, () => undefined),
      installBackend(root, parsed, parsed.assets[0], port, false, raceId, signal, () => undefined)
    ]);
    assert.equal(raced.filter(result => result.status === "fulfilled").length, 1);
    const loser = raced.find(result => result.status === "rejected") as PromiseRejectedResult;
    assert.match(String(loser.reason), /already has an installation context/);
    assert.equal(await fs.stat(join(root, "repositories", raceId, "receipt.json")).then(() => true), true);
    const second = await installBackend(
      root, parsed, parsed.assets[0], port, false, "b".repeat(64), signal, () => undefined
    );
    assert.equal(second.runtimeIdentity, installed.runtimeIdentity);
    assert.equal(second.executable, installed.executable);
    assert.notEqual(second.directory, installed.directory);
    assert.notEqual(second.config, installed.config);
    assert.deepEqual((await fs.readdir(join(root, "repositories"))).sort(),
      ["a".repeat(64), "b".repeat(64), "d".repeat(64)]);
    assert.equal(await fs.readFile(join(installed.directory, "retained-data"), "utf8"), "must remain");
    stub.mock.mockImplementation(async (options: downloads.DownloadOptions) => {
      const archive = join(options.directory, options.filename);
      await fs.writeFile(archive, zipfile([{ name: "bin/BCRYPT.DLL" }]));
      return archive;
    });
    const model = mock.method(downloads, "downloadModel", async () => { throw new Error("Model download must not run."); });
    try {
      await assert.rejects(installBackend(root, parsed, parsed.assets[0], port, true, "c".repeat(64), signal, () => undefined), /Model download must not run/);
      assert.equal(model.mock.callCount(), 1);
      assert.deepEqual((await fs.readdir(join(root, "repositories"))).sort(),
        ["a".repeat(64), "b".repeat(64), "d".repeat(64)]);
    } finally { model.mock.restore(); }
  } finally {
    stub.mock.restore();
    disk.mock.restore();
  }
}));

test("Windows EPERM publication adopts only a fully matching concurrent runtime and rejects unsafe mismatches", () =>
  fixture(async root => {
    const reservation = createServer();
    await new Promise<void>(done => reservation.listen(0, "127.0.0.1", done));
    const address = reservation.address();
    assert.ok(address && typeof address !== "string");
    const port = address.port;
    await new Promise<void>((done, reject) => reservation.close(error => error ? reject(error) : done()));
    const parsed = parseRelease(release());
    const disk = mock.method(fs, "statfs", async () => ({
      type: 0, bsize: 1, blocks: 8 * 1024 ** 3,
      bfree: 8 * 1024 ** 3, bavail: 8 * 1024 ** 3, files: 0, ffree: 0
    }));
    const download = mock.method(downloads, "downloadRelease", async (options: downloads.DownloadOptions) => {
      const target = join(options.directory, options.filename);
      await fs.writeFile(target, zipfile([{
        name: process.platform === "win32" ? "bin/themis_server.exe" : "bin/themis_server",
        text: "concurrent runtime"
      }]));
      return target;
    });
    const originalRename = fs.rename.bind(fs);
    try {
      for (const mismatch of [undefined, "package", "executable"] as const) {
        const scenario = join(root, mismatch ?? "matching");
        await fs.mkdir(scenario, { recursive: true });
        let injected = false;
        const rename = mock.method(fs, "rename", async (
          source: Parameters<typeof fs.rename>[0], destination: Parameters<typeof fs.rename>[1]
        ) => {
          const from = String(source);
          const to = String(destination);
          if (!injected && /[\\/]\.runtime-[^\\/]+$/.test(from) &&
              /[\\/]runtimes[\\/][0-9a-f]{64}$/.test(to)) {
            injected = true;
            await fs.cp(from, to, { recursive: true });
            if (mismatch !== undefined) {
              const receiptPath = join(to, "runtime.json");
              const receipt = JSON.parse(await fs.readFile(receiptPath, "utf8"));
              if (mismatch === "package") receipt.sha256 = "e".repeat(64);
              else receipt.executableSha256 = "f".repeat(64);
              await fs.writeFile(receiptPath, JSON.stringify(receipt));
            }
            const error = new Error("Windows target directory is non-empty") as NodeJS.ErrnoException;
            error.code = "EPERM";
            throw error;
          }
          await originalRename(source, destination);
        });
        try {
          const operation = installBackend(
            scenario, parsed, parsed.assets[0], port, false, digest, new AbortController().signal, () => undefined
          );
          if (mismatch === undefined) {
            const installed = await operation;
            assert.equal(await fs.readFile(installed.executable, "utf8"), "concurrent runtime");
            assert.equal(injected, true);
            assert.deepEqual(await fs.readdir(join(scenario, "runtimes")),
              [installed.runtimeIdentity]);
          } else {
            await assert.rejects(operation, /Invalid backend runtime receipt/);
            assert.equal(injected, true);
            assert.deepEqual(await fs.readdir(join(scenario, "repositories")), []);
            assert.equal((await fs.readdir(join(scenario, "runtimes"))).length, 1);
          }
        } finally {
          rename.mock.restore();
        }
      }
    } finally {
      download.mock.restore();
      disk.mock.restore();
    }
  }));

test("application-control failures show the Windows status and do not recommend bypassing protection", () => fixture(async directory => {
  for (const code of [0xC0E90002, 0xC0E90002 | 0]) {
    const child = new childProcesses.ChildProcess();
    child.stdout = new PassThrough();
    child.stderr = new PassThrough();
    const stub = mock.method(childProcesses, "spawn", () => {
      setImmediate(() => child.emit("close", code, null));
      return child;
    });
    const runtime = new BackendProcess();
    try {
      await assert.rejects(runtime.start({
        directory, runtimeIdentity: digest, executable: "fixture-never-executed", config: "fixture-not-loaded",
        executableSha256: digest, configSha256: digest, packageName: "backend.zip",
        packageSource: "https://github.com/example/backend.zip", packageSha256: digest,
        port: 0, model: false, tag: "v2.4.0-alpha"
      }, digest, new AbortController().signal, () => undefined),
      /Windows application control.*0xC0E90002.*Do not disable Windows protections/);
      assert.equal(runtime.running, false);
    } finally { stub.mock.restore(); }
  }
}));

test("owned runtime checks real loopback health and bounded inference, stops only its child and rejects invalid generations", async () => {
  for (const tokens of [2, 0, 9]) {
    const reservation = createServer();
    await new Promise<void>(done => reservation.listen(0, "127.0.0.1", done));
    const address = reservation.address();
    assert.ok(address && typeof address !== "string");
    const port = address.port;
    await new Promise<void>((done, reject) => reservation.close(error => error ? reject(error) : done()));
    const requests: string[] = [];
    const server = createHttpServer((req, res) => {
      requests.push(`${req.method} ${req.url}`);
      res.setHeader("Content-Type", "application/json");
      if (req.url === "/api/v1/llm/inference") {
        let body = "";
        req.on("data", chunk => { body += String(chunk); });
        req.on("end", () => {
          assert.deepEqual(JSON.parse(body), {
            prompt: "Complete with one word: The sky is", max_tokens: 8, temperature: 0, model: "tinyllama"
          });
          assert.equal(req.headers.authorization, undefined);
          res.end(JSON.stringify({ text: "blue", tokens_generated: tokens }));
        });
      } else res.end(JSON.stringify({ status: "ok", version: "fixture" }));
    });
    const child = new childProcesses.ChildProcess();
    child.stdout = new PassThrough();
    child.stderr = new PassThrough();
    let stops = 0;
    child.kill = () => {
      stops++;
      server.close(() => child.emit("close", 0, null));
      server.closeAllConnections();
      return true;
    };
    const stub = mock.method(childProcesses, "spawn", () => {
      server.listen(port, "127.0.0.1");
      return child;
    });
    const runtime = new BackendProcess();
    try {
      const start = runtime.start({
        directory: process.cwd(), runtimeIdentity: digest, executable: "fixture-never-executed", config: "fixture-not-loaded",
        executableSha256: digest, configSha256: digest, packageName: "backend.zip",
        packageSource: "https://github.com/example/backend.zip", packageSha256: digest,
        port, model: true, tag: "v2.4.0-alpha"
      }, digest, new AbortController().signal, () => undefined);
      if (tokens === 2) {
        await start;
        assert.equal(runtime.running, true);
        await runtime.stop();
      } else await assert.rejects(start, /test inference failed/);
      assert.equal(runtime.running, false);
      assert.equal(stops, 1);
      assert.ok(requests.includes("GET /health") && requests.includes("GET /version"));
      assert.ok(requests.includes("POST /api/v1/llm/inference"));
      const options = stub.mock.calls[0].arguments[2];
      assert.equal(options?.shell, false);
      assert.equal(options?.env?.THEMIS_WAL_GRPC_ALLOW_INSECURE, "false");
    } finally {
      if (runtime.running) await runtime.stop();
      if (server.listening) await new Promise<void>((done, reject) => server.close(error => error ? reject(error) : done()));
      stub.mock.restore();
    }
  }
});
