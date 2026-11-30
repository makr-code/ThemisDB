import assert from "node:assert/strict";
import * as http from "node:http";
import { AddressInfo } from "node:net";
import { Readable } from "node:stream";
import { test } from "node:test";
import { pullOllamaModel, validateOllamaModel, validateOllamaPort } from "../ollamaPull";

const options = () => ({ model: "library/qwen:7b", port: "11434", signal: new AbortController().signal });
const response = (status: number, chunks: string[]) =>
  Object.assign(Readable.from(chunks.map((chunk) => Buffer.from(chunk))), { statusCode: status });

test("strict model and numeric port validation rejects unsafe input before sending", async () => {
  for (const name of ["", "../x", "https://evil", "name?token=x", "NAME", "a/b/c", "-a", "foo:tag\n", "a..b", "a".repeat(129)]) {
    assert.throws(() => validateOllamaModel(name));
    await assert.rejects(pullOllamaModel({ ...options(), model: name }, async () => { throw new Error("sent"); }), /Invalid Ollama model/);
  }
  for (const port of ["0", "65536", "127.0.0.1:11434", "01", " 11434", "1.5"]) {
    assert.throws(() => validateOllamaPort(port));
    await assert.rejects(pullOllamaModel({ ...options(), port }, async () => { throw new Error("sent"); }), /Invalid Ollama port/);
  }
});

test("consumes split status records and requires a final success without exposing server text", async () => {
  const updates: string[] = [];
  await pullOllamaModel({ ...options(), onProgress: (text) => updates.push(text) }, async () =>
    response(200, ['{"status":"pull', 'ing sha256:secret"}\n{"status":"verifying sha256 digest"}\n', '{"status":"success"}']));
  assert.deepEqual(updates, ["Ollama is pulling", "Ollama is verifying", "Ollama reports success"]);
  for (const chunks of [
    ['{"status":"pulling"}\n'], ['{"status":"success"}\n{"status":"pulling"}\n'],
    ['{"error":"private-token"}\n'], ['not json\n'], ['{"status":"success"}\n{"status":9}\n'],
    ['{"status":"x","padding":"' + "x".repeat(65536) + '"}\n']
  ]) {
    await assert.rejects(pullOllamaModel(options(), async () => response(200, chunks)), (error: Error) => {
      assert.doesNotMatch(error.message, /private-token/);
      return true;
    });
  }
});

test("HTTP errors and redirects fail without following or disclosing bodies", async () => {
  for (const status of [301, 302, 307, 400, 500]) {
    let requests = 0;
    await assert.rejects(pullOllamaModel(options(), async () => {
      requests++;
      return response(status, ['{"error":"secret"}']);
    }), new RegExp(`HTTP ${status}`));
    assert.equal(requests, 1);
  }
});

test("abort destroys response and never reports success", async () => {
  const controller = new AbortController();
  const updates: string[] = [];
  const body = response(200, ['{"status":"pulling"}\n', '{"status":"success"}\n']);
  await assert.rejects(pullOllamaModel({
    ...options(), signal: controller.signal,
    onProgress: (status) => { updates.push(status); controller.abort(); }
  }, async () => body), /cancelled/);
  assert.equal(body.destroyed, true);
  assert.deepEqual(updates, ["Ollama is pulling"]);
  controller.abort();
  await assert.rejects(pullOllamaModel({ ...options(), signal: controller.signal }, async () => {
    throw new Error("sent");
  }), /cancelled before sending/);
});

test("real HTTP request is fixed to numeric loopback and sends only the selected model", async () => {
  const server = http.createServer((req, res) => {
    const chunks: Buffer[] = [];
    req.on("data", (chunk: Buffer) => chunks.push(chunk));
    req.on("end", () => {
      assert.equal(req.method, "POST");
      assert.equal(req.url, "/api/pull");
      assert.equal(req.headers.authorization, undefined);
      assert.deepEqual(JSON.parse(Buffer.concat(chunks).toString()), { model: "library/qwen:7b", stream: true });
      res.writeHead(200, { "content-type": "application/x-ndjson" });
      res.end('{"status":"success"}\n');
    });
  });
  await new Promise<void>((resolve) => server.listen(0, "127.0.0.1", resolve));
  try {
    await pullOllamaModel({ ...options(), port: String((server.address() as AddressInfo).port) });
  } finally {
    await new Promise<void>((resolve, reject) => server.close((error) => error ? reject(error) : resolve()));
  }
});
