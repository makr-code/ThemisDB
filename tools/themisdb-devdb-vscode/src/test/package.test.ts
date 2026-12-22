import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { createHash } from "node:crypto";
import { existsSync, readFileSync } from "node:fs";
import { resolve } from "node:path";
import { test } from "node:test";
import { DEVDB_MCP_ADAPTER_VERSION } from "../mcpCompatibility";

test("VSIX file list contains only the preview runtime and required metadata", () => {
  const root = resolve(__dirname, "../..");
  const files = execFileSync(process.execPath, [
    resolve(root, "node_modules/@vscode/vsce/vsce"),
    "ls",
    "--no-dependencies"
  ], { cwd: root, encoding: "utf8" }).trim().split(/\r?\n/).sort();
  assert.deepEqual(files, [
    "LICENSE",
    "README.md",
    "BOOTSTRAP_RUNBOOK.md",
    "copilot-plugin/.plugin/plugin.json",
    "copilot-plugin/hooks/hooks.json",
    "copilot-plugin/scripts/guard-mutations.cjs",
    "copilot-plugin/extensions/themisdb-evidence/board.mjs",
    "copilot-plugin/extensions/themisdb-evidence/extension.json",
    "copilot-plugin/extensions/themisdb-evidence/extension.mjs",
    "copilot-plugin/extensions/themisdb-evidence/instances.mjs",
    "copilot-plugin/extensions/themisdb-evidence/page.mjs",
    "copilot-plugin/extensions/themisdb-evidence/server.mjs",
    "dist/devdbClient.js",
    "dist/devdbBootstrap.js",
    "dist/devdbSync.js",
    "dist/devdbRepositorySync.js",
    "dist/devdbChatIngest.js",
    "dist/codeql/codeql_sarif_mcp.py",
    "dist/codeql/inspect_codeql_sarif.py",
    "dist/codeql/strict_json.py",
    "dist/extension.js",
    "dist/backendArchive.js",
    "dist/backendArchive.LICENSE.txt",
    "dist/backendSetup.js",
    "dist/setupWizard.js",
    "dist/mcpSecurity.js",
    "dist/mcpCompatibility.js",
    "dist/mcpServer.js",
    "dist/modelDownload.js",
    "dist/ollamaPull.js",
    "dist/repositoryRegistry.js",
    "dist/security.js",
    "dist/securityDashboard.js",
    "dist/setupState.js",
    "icon.png",
    "instructions/themisdb-evidence.instructions.md",
    "prompts/themisdb-review-pr.prompt.md",
    "skills/themisdb-codeql-snapshot/SKILL.md",
    "skills/themisdb-change-impact/SKILL.md",
    "skills/themisdb-consistency-audit/SKILL.md",
    "skills/themisdb-default-routing/SKILL.md",
    "skills/themisdb-devdb-readiness/SKILL.md",
    "skills/themisdb-sync-operator/SKILL.md",
    "skills/themisdb-traceability/SKILL.md",
    "skills/themisdb-vsix-skill-authoring/SKILL.md",
    "package.json"
  ].sort());
});

test("MCP adapter version matches the extension package version", () => {
  const manifest = JSON.parse(readFileSync(resolve(__dirname, "../../package.json"), "utf8"));
  assert.equal(DEVDB_MCP_ADAPTER_VERSION, manifest.version);
});

test("contributed chat customizations resolve to packaged files and valid skill names", () => {
  const root = resolve(__dirname, "../..");
  const manifest = JSON.parse(readFileSync(resolve(root, "package.json"), "utf8"));
  const contributions = manifest.contributes;
  assert.equal(contributions.chatSkills.length, 8);
  assert.equal(contributions.chatInstructions.length, 1);
  assert.equal(contributions.chatPromptFiles.length, 1);
  for (const entry of [
    ...contributions.chatSkills, ...contributions.chatInstructions, ...contributions.chatPromptFiles
  ]) {
    assert.ok(existsSync(resolve(root, entry.path)), `missing contribution: ${entry.path}`);
  }
  for (const entry of contributions.chatSkills) {
    const text = readFileSync(resolve(root, entry.path), "utf8");
    const name = /^name: ([a-z0-9-]+)$/m.exec(text)?.[1];
    assert.ok(name, `invalid skill name: ${entry.path}`);
    assert.equal(entry.path, `./skills/${name}/SKILL.md`);
    assert.match(text, /^description: .+$/m);
  }
  const traceability = readFileSync(resolve(root, "skills/themisdb-traceability/SKILL.md"), "utf8");
  const authoring = readFileSync(resolve(root, "skills/themisdb-vsix-skill-authoring/SKILL.md"), "utf8");
  const routing = readFileSync(resolve(root, "skills/themisdb-default-routing/SKILL.md"), "utf8");
  const readiness = readFileSync(resolve(root, "skills/themisdb-devdb-readiness/SKILL.md"), "utf8");
  const impact = readFileSync(resolve(root, "skills/themisdb-change-impact/SKILL.md"), "utf8");
  const audit = readFileSync(resolve(root, "skills/themisdb-consistency-audit/SKILL.md"), "utf8");
  const sync = readFileSync(resolve(root, "skills/themisdb-sync-operator/SKILL.md"), "utf8");
  const evidence = readFileSync(resolve(root, "instructions/themisdb-evidence.instructions.md"), "utf8");
  const review = readFileSync(resolve(root, "prompts/themisdb-review-pr.prompt.md"), "utf8");
  for (const text of [traceability, evidence, review]) {
    assert.match(text, /themis_scan_issue_prs/);
    assert.match(text, /Scan PRs for an\s+Issue \(Partial Snapshot\)/);
    assert.match(text, /user_notice/);
  }
  assert.match(traceability, /Do not claim to have run the command/);
  assert.ok(contributions.chatSkills.some(
    (entry: { path: string }) => entry.path === "./skills/themisdb-vsix-skill-authoring/SKILL.md"
  ));
  assert.match(authoring, /does not author repository\s+`\.github\/skills` or ThemisDB runtime packages/);
  assert.match(authoring, /package\.json/);
  assert.match(authoring, /npm test/);
  assert.match(authoring, /cannot grant tools, permissions, or consent/);
  assert.match(routing, /themis_health/);
  assert.match(routing, /never enable MCP|Never enable MCP/);
  for (const text of [readiness, impact, audit, sync]) {
    assert.match(text, /Exact model backend not verifiable/);
    assert.match(text, /not grant|does not grant|Never grant|never grant/);
  }
  assert.match(impact, /themis_trace_pr/);
  assert.match(audit, /source, tests, and documentation/i);
  assert.match(sync, /Sync GitHub Issue and PR Metadata/);
});

test("Marketplace icon is a square PNG included in the manifest", () => {
  const root = resolve(__dirname, "../..");
  const manifest = JSON.parse(readFileSync(resolve(root, "package.json"), "utf8"));
  assert.notEqual(manifest.preview, true);
  assert.equal(manifest.icon, "icon.png");
  assert.ok(manifest.categories.includes("Other"));
  assert.ok(manifest.categories.includes("Data Science"));
  for (const tag of ["copilot", "mcp", "github", "traceability"]) {
    assert.ok(manifest.keywords.includes(tag));
  }
  assert.deepEqual(manifest.extensionKind, ["workspace"]);
  assert.equal(manifest.engines.vscode, "^1.148.0");
  assert.equal(manifest.galleryBanner.theme, "dark");
  assert.ok(!manifest.keywords.includes("preview"));
  const icon = readFileSync(resolve(root, manifest.icon));
  assert.deepEqual(icon.subarray(0, 8), Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]));
  assert.equal(icon[25], 6, "marketplace icon must use PNG RGBA color type");
  assert.equal(icon.readUInt32BE(16), 256);
  assert.equal(icon.readUInt32BE(20), 256);
});

test("packaged license is the unmodified repository Government Clause license", () => {
  const root = resolve(__dirname, "../..");
  const license = readFileSync(resolve(root, "LICENSE"));
  const repositoryLicense = resolve(root, "../../LICENSE");
  if (existsSync(repositoryLicense)) {
    assert.deepEqual(license, readFileSync(repositoryLicense));
  } else {
    assert.equal(
      createHash("sha256").update(license).digest("hex"),
      "6fa2fef000de227eb13debbe5767292b971573ba1bdf6825e23299a0256ae913"
    );
  }
  const manifest = JSON.parse(readFileSync(resolve(root, "package.json"), "utf8"));
  assert.equal(manifest.license, "LicenseRef-ThemisDB-Government-Clause");
});

test("VSCE-transformed README does not present unpublished source paths as links", async () => {
  const root = resolve(__dirname, "../..");
  const vsce = require(resolve(root, "node_modules/@vscode/vsce/out/package")) as {
    readManifest(cwd: string): Promise<unknown>;
    collect(manifest: unknown, options: object): Promise<Array<{ path: string; contents?: Buffer | string }>>;
  };
  const files = await vsce.collect(await vsce.readManifest(root), {
    cwd: root,
    dependencies: false
  });
  const readme = files.find((file) => file.path.toLowerCase() === "extension/readme.md");
  assert.ok(readme?.contents, "VSCE did not produce the package README");
  const text = readme.contents.toString();
  assert.match(text, /`tools\/themisdb-devdb-mcp\/README\.md`/);
  assert.match(text, /`\.github\/skills\/themisdb-devdb\/SKILL\.md`/);
  assert.match(text, /documents are not included in\s+the VSIX/);
  assert.doesNotMatch(text, /\]\([^)]+(?:themisdb-devdb-mcp\/README\.md|themisdb-devdb\/SKILL\.md)[^)]*\)/);
  assert.doesNotMatch(text, /github\.com\/makr-code\/ThemisDB\/(?:blob\/HEAD\/\.\.|issues\/351)/);
});
