"use strict";

const blocked = new Set([
  "themis_put_entity",
  "themis_put_entities",
  "themis_create_edge",
  "themis_vector_insert",
  "themis_vector_persist"
]);
const maxBytes = 1024 * 1024;
const chunks = [];
let size = 0;
let finished = false;

function invalidInput() {
  if (finished) return;
  finished = true;
  process.stderr.write("ThemisDB hook: invalid or oversized input.\n", () => process.exit(2));
}

process.stdin.on("error", invalidInput);
process.stdin.on("data", (chunk) => {
  if (finished) return;
  size += chunk.length;
  if (size > maxBytes) {
    invalidInput();
    return;
  }
  chunks.push(chunk);
});
process.stdin.on("end", () => {
  if (finished) return;
  let input;
  try {
    input = JSON.parse(new TextDecoder("utf-8", { fatal: true }).decode(Buffer.concat(chunks)));
  } catch {
    invalidInput();
    return;
  }
  if (!input || typeof input !== "object" || Array.isArray(input) ||
      typeof input.toolName !== "string" || input.toolName.trim().length === 0) {
    invalidInput();
    return;
  }
  const name = input.toolName;
  const adapterPrefix = "themisdb-devdb-";
  const adapterName = name.startsWith(adapterPrefix) ? name.slice(adapterPrefix.length) : name;
  if (blocked.has(adapterName)) {
    process.stdout.write(JSON.stringify({
      permissionDecision: "deny",
      permissionDecisionReason: "The optional ThemisDB hook blocks this standalone adapter mutation tool."
    }));
  } else {
    process.stdout.write("{}");
  }
});
