import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { readFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { test } from "node:test";

const plugin = resolve(__dirname, "../../copilot-plugin");
const script = join(plugin, "scripts", "guard-mutations.cjs");
const config = JSON.parse(readFileSync(join(plugin, "hooks", "hooks.json"), "utf8"));
const mutations = [
  "themis_put_entity", "themis_put_entities", "themis_create_edge",
  "themis_vector_insert", "themis_vector_persist"
];

function invoke(input: string | Buffer) {
  return spawnSync(process.execPath, [script], { input, encoding: "utf8" });
}

test("plugin hook uses the Copilot preToolUse contract and quoted plugin root", () => {
  assert.equal(config.version, 1);
  assert.deepEqual(Object.keys(config.hooks), ["preToolUse"]);
  const [hook] = config.hooks.preToolUse;
  assert.equal(hook.type, "command");
  assert.equal(hook.command, 'node "${PLUGIN_ROOT}/scripts/guard-mutations.cjs"');
  if (process.platform === "win32") {
    const root = "C:\\A plugin path with spaces";
    const command = hook.command.replace("${PLUGIN_ROOT}", root);
    const result = spawnSync("powershell.exe", [
      "-NoProfile", "-NonInteractive", "-Command",
      `function node { param([string]$p) [Console]::Out.Write($p) }; ${command}`
    ], { encoding: "utf8" });
    assert.equal(result.status, 0, result.stderr);
    assert.equal(result.stdout, `${root}/scripts/guard-mutations.cjs`);
  }
});

test("denies only explicitly named adapter mutation tools without reading arguments", () => {
  for (const name of mutations) {
    for (const toolName of [name, `themisdb-devdb-${name}`]) {
      const result = invoke(JSON.stringify({ toolName, toolArgs: { secret: "do-not-echo" } }));
      assert.equal(result.status, 0, result.stderr);
      assert.equal(JSON.parse(result.stdout).permissionDecision, "deny");
      assert.ok(!result.stdout.includes("do-not-echo"));
      assert.equal(result.stderr, "");
    }
  }
});

test("leaves unrelated tools in the normal permission flow", () => {
  for (const toolName of [
    "bash", "themis_health", "themisdb-devdb-themis_graph_traverse",
    "other-server-themis_put_entity", "themisdb-devdb-themis_put_entity_extra",
    "themisdb-devdb-other-themis_put_entity", "Themisdb-devdb-themis_put_entity"
  ]) {
    const result = invoke(JSON.stringify({ toolName, toolArgs: { secret: "do-not-echo" } }));
    assert.equal(result.status, 0, result.stderr);
    assert.deepEqual(JSON.parse(result.stdout), {});
    assert.equal(result.stderr, "");
  }
});

test("fails explicitly and without exposing malformed or oversized input", () => {
  const prefix = '{"toolName":"bash","toolArgs":"';
  const suffix = '"}';
  const atLimit = prefix + "s".repeat(1024 * 1024 - prefix.length - suffix.length) + suffix;
  assert.equal(invoke(atLimit).status, 0);
  const inputs = [
    "", "{secret", "null", "[]", "{}", '{"toolName":42}',
    '{"toolName":" "}', Buffer.from([0xff, 0xfe]),
    prefix + "s".repeat(1024 * 1024 - prefix.length - suffix.length + 1) + suffix
  ];
  for (const input of inputs) {
    const result = invoke(input);
    assert.equal(result.status, 2);
    assert.equal(result.stdout, "");
    assert.equal(result.stderr, "ThemisDB hook: invalid or oversized input.\n");
  }
});
