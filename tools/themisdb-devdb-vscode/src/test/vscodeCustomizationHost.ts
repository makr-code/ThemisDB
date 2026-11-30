import assert from "node:assert/strict";
import * as vscode from "vscode";

export async function run(): Promise<void> {
  const extension = vscode.extensions.getExtension("makr-code.themisdb-devdb-vscode-preview");
  assert.ok(extension, "VSIX extension was not discovered");
  const contributions = extension.packageJSON.contributes;
  for (const [kind, count] of [
    ["chatSkills", 3], ["chatInstructions", 1], ["chatPromptFiles", 1]
  ] as const) {
    assert.equal(contributions[kind]?.length, count, `missing ${kind} contribution`);
    for (const entry of contributions[kind] as Array<{ path: string }>) {
      const uri = vscode.Uri.joinPath(extension.extensionUri, entry.path);
      assert.equal((await vscode.workspace.fs.stat(uri)).type, vscode.FileType.File);
    }
  }
  assert.equal(contributions.chatPlugins?.length, 1, "missing optional plugin contribution");
  assert.equal(contributions.chatPlugins[0].when, "themisdbDevdb.agentPluginEnabled");
  for (const path of [
    "copilot-plugin/.plugin/plugin.json",
    "copilot-plugin/hooks/hooks.json",
    "copilot-plugin/scripts/guard-mutations.cjs",
    "copilot-plugin/extensions/themisdb-evidence/extension.json",
    "copilot-plugin/extensions/themisdb-evidence/extension.mjs"
  ]) {
    const uri = vscode.Uri.joinPath(extension.extensionUri, path);
    assert.equal((await vscode.workspace.fs.stat(uri)).type, vscode.FileType.File);
  }
  await extension.activate();
  const commands = await vscode.commands.getCommands(true);
  assert.ok(commands.includes("themisdbDevdb.openSecurityDashboard"));
  await vscode.commands.executeCommand("themisdbDevdb.openSecurityDashboard");
  console.log("HOST PASS: packaged contributions and optional plugin files resolve; dashboard opens");
}
