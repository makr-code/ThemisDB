import assert from "node:assert/strict";
import { createHash, randomBytes } from "node:crypto";
import { promises as fs } from "node:fs";
import { resolve, join } from "node:path";
import { Readable } from "node:stream";
import { test } from "node:test";
import { downloadModel, MAX_MODEL_BYTES, validateFilename, validateSource } from "../modelDownload";

const source = "https://huggingface.co/example/model/resolve/main/model.gguf";
const data = Buffer.from("GGUFsmall test model");
const sha256 = createHash("sha256").update(data).digest("hex");

function response(status: number, chunks: Buffer[], headers: Record<string, string> = {}) {
  return Object.assign(Readable.from(chunks), { statusCode: status, headers });
}

async function fixture(fn: (dir: string) => Promise<void>) {
  const dir = resolve(process.cwd(), `.model-test-${randomBytes(8).toString("hex")}`);
  await fs.mkdir(dir);
  try { await fn(dir); } finally { await fs.rm(dir, { recursive: true, force: true, maxRetries: 5, retryDelay: 100 }); }
}

test("source and filename reject credentials, non-HF hosts and unsafe paths", () => {
  validateSource(source);
  for (const value of [
    "http://huggingface.co/example/model/resolve/main/model.gguf",
    "https://huggingface.co.evil.example/example/model/resolve/main/model.gguf",
    "https://user:secret@huggingface.co/example/model/resolve/main/model.gguf",
    `${source}?token=secret`,
    "https://huggingface.co/example/model/blob/main/model.gguf"
  ]) assert.throws(() => validateSource(value));
  for (const name of ["../model.gguf", "model.gguf:evil", "CON.gguf", "model.bin"]) {
    assert.throws(() => validateFilename(name));
  }
});

test("validates redirects, publishes matching content and never overwrites", () => fixture(async (dir) => {
  const opts = { source, directory: dir, filename: "model.gguf", sha256, maxBytes: 100, signal: new AbortController().signal };
  const urls: string[] = [];
  const get = async (url: URL) => {
    urls.push(url.hostname);
    return urls.length === 1
      ? response(302, [], { location: "https://cas-bridge.xethub.hf.co/file?signature=secret" })
      : response(200, [data.subarray(0, 2), data.subarray(2)], { "content-length": String(data.length) });
  };
  assert.equal(await downloadModel(opts, get), join(dir, "model.gguf"));
  assert.deepEqual(urls, ["huggingface.co", "cas-bridge.xethub.hf.co"]);
  assert.deepEqual(await fs.readFile(join(dir, "model.gguf")), data);
  await assert.rejects(downloadModel(opts, async () => response(200, [data])));
  assert.deepEqual(await fs.readFile(join(dir, "model.gguf")), data);
  assert.deepEqual(await fs.readdir(dir), ["model.gguf"]);
}));

test("known exact HF CDN redirects work without wildcards, including a 32 GiB limit", () => fixture(async (dir) => {
  for (const host of ["cdn-lfs.huggingface.co", "cas-bridge.xethub.hf.co", "cdn-lfs-us-1.hf.co",
    "cdn-lfs-eu-1.hf.co", "us.aws.cdn.hf.co", "us.gcp.cdn.hf.co"]) {
    let count = 0;
    await downloadModel({
      source, directory: dir, filename: `${count}-${host}.gguf`, sha256,
      maxBytes: MAX_MODEL_BYTES, signal: new AbortController().signal
    }, async () => ++count === 1 ? response(302, [], { location: `https://${host}/file?signature=secret` }) : response(200, [data]));
  }
  assert.equal(MAX_MODEL_BYTES, 32 * 1024 ** 3);
  await assert.rejects(downloadModel({
    source, directory: dir, filename: "rejected.gguf", sha256, maxBytes: MAX_MODEL_BYTES,
    signal: new AbortController().signal
  }, async () => response(302, [], { location: "https://cdn-lfs-us-1.hf.co.evil.example/file" })), /redirect rejected/);
}));

test("a matching digest cannot publish a file with non-GGUF magic", () => fixture(async (dir) => {
  const invalid = Buffer.from("not a GGUF");
  await assert.rejects(downloadModel({
    source, directory: dir, filename: "model.gguf",
    sha256: createHash("sha256").update(invalid).digest("hex"), maxBytes: 100,
    signal: new AbortController().signal
  }, async () => response(200, [invalid.subarray(0, 2), invalid.subarray(2)])), /GGUF magic/);
  assert.deepEqual(await fs.readdir(dir), []);
}));

test("rejects unsafe redirects, oversized and corrupt or incomplete responses", () => fixture(async (dir) => {
  const opts = { source, directory: dir, filename: "model.gguf", sha256, maxBytes: 100, signal: new AbortController().signal };
  for (const r of [
    response(302, [], { location: "https://evil.example/file?secret=x" }),
    response(200, [data], { "content-length": "101" }),
    response(200, [Buffer.alloc(101)]),
    response(200, [Buffer.from("wrong")]),
    response(200, [Buffer.from("GGUFwrong")]),
    response(200, [data], { "content-length": "99" }),
    response(200, [data], { "content-encoding": "gzip" })
  ]) {
    await assert.rejects(downloadModel(opts, async () => r));
    assert.deepEqual(await fs.readdir(dir), []);
  }
}));

test("cancellation removes the partial file without publishing", () => fixture(async (dir) => {
  const controller = new AbortController();
  await assert.rejects(downloadModel({
    source, directory: dir, filename: "model.gguf", sha256, maxBytes: 100, signal: controller.signal,
    onProgress: () => controller.abort()
  }, async () => response(200, [data, data])), /cancelled/i);
  assert.deepEqual(await fs.readdir(dir), []);
}));
