import assert from "node:assert/strict";
import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import Module from "node:module";
import { tmpdir } from "node:os";
import { join } from "node:path";
import * as vscode from "vscode";

type Loader = (request: string, parent: { filename?: string } | undefined, isMain: boolean) => unknown;

export async function run(): Promise<void> {
  const python = process.env.THEMIS_CODEQL_TEST_PYTHON;
  assert.ok(python, "THEMIS_CODEQL_TEST_PYTHON must name a trusted Python executable");
  const extension = vscode.extensions.getExtension("makr-code.themisdb-devdb-vscode-preview");
  assert.ok(extension, "installed extension was not found");
  assert.equal(extension.isActive, false, "extension activated before the test installed its dialog harness");
  const directory = mkdtempSync(join(tmpdir(), "themis-codeql-host-"));
  const input = join(directory, "fixture.sarif");
  writeFileSync(input, JSON.stringify({
    version: "2.1.0", runs: [{ tool: { driver: { name: "CodeQL" } }, results: [{
      ruleId: "cpp/host-test", message: { text: "PRIVATE TEST MESSAGE" }, locations: [{
        physicalLocation: { artifactLocation: { uri: "src/host.cpp" }, region: { startLine: 3 } }
      }]
    }] }]
  }));
  const inputUri = vscode.Uri.file(input);
  const pythonUri = vscode.Uri.file(python);
  const selected = [inputUri, pythonUri];
  const errors: string[] = [];
  const loader = Module as unknown as { _load: Loader };
  const previous = loader._load;
  let approved = false;
  let provider: vscode.McpServerDefinitionProvider<vscode.McpStdioServerDefinition> | undefined;
  const modulePath = join(extension.extensionPath, "dist", "extension.js");
  loader._load = function (request, parent, isMain) {
    const actual = previous.call(this, request, parent, isMain);
    if (request !== "vscode" || parent?.filename?.toLowerCase() !== modulePath.toLowerCase()) return actual;
    const api = actual as typeof vscode;
    const window = Object.create(api.window) as typeof vscode.window;
    Object.defineProperty(window, "showOpenDialog", {
      value: async () => {
        const uri = selected.shift();
        assert.ok(uri, "unexpected file-selection dialog");
        return [uri];
      }
    });
    Object.defineProperty(window, "showWarningMessage", {
      value: async (message: string, options: { modal: boolean; detail: string }) => {
        assert.match(message, /selected CodeQL snapshot/);
        assert.equal(options.modal, true);
        assert.ok(options.detail.includes(inputUri.fsPath));
        assert.ok(options.detail.includes(pythonUri.fsPath));
        approved = true;
        return "Enable CodeQL MCP";
      }
    });
    Object.defineProperty(window, "showErrorMessage", {
      value: async (message: string) => { errors.push(message); }
    });
    const lm = Object.create(api.lm) as typeof vscode.lm;
    Object.defineProperty(lm, "registerMcpServerDefinitionProvider", {
      value: (id: string, definition: vscode.McpServerDefinitionProvider<vscode.McpStdioServerDefinition>) => {
        if (id === "themisdbDevdbCodeql") provider = definition;
        return api.lm.registerMcpServerDefinitionProvider(id, definition);
      }
    });
    return { ...api, window, lm };
  };
  const cancellation = new vscode.CancellationTokenSource();
  const id = "makr-code.themisdb-devdb-vscode-preview/ThemisDB CodeQL Snapshot Read Only";
  try {
    await extension.activate();
    assert.ok(provider, "CodeQL provider was not registered with VS Code");
    assert.deepEqual(await provider.provideMcpServerDefinitions(cancellation.token), []);
    await vscode.commands.executeCommand("themisdbDevdb.enableCodeqlMcp");
    assert.deepEqual(errors, []);
    assert.equal(approved, true);
    const definitions = await provider.provideMcpServerDefinitions(cancellation.token);
    assert.equal(definitions?.length, 1);
    assert.equal(definitions[0].command, pythonUri.fsPath);
    assert.deepEqual(definitions[0].args.slice(0, 3), ["-I", "-B", "-c"]);
    assert.equal(definitions[0].args.at(-1), inputUri.fsPath);
    await new Promise((resolve) => setTimeout(resolve, 1500));
    await vscode.commands.executeCommand("workbench.mcp.startServer", id);
    const deadline = Date.now() + 15000;
    let tool = vscode.lm.tools.find((item) => item.name.includes("themis_codeql_findings"));
    while (!tool && Date.now() < deadline) {
      await new Promise((resolve) => setTimeout(resolve, 250));
      tool = vscode.lm.tools.find((item) => item.name.includes("themis_codeql_findings"));
    }
    assert.ok(tool, "VS Code did not discover the CodeQL MCP tool");
    const invoked = await Promise.race([
      vscode.lm.invokeTool(tool.name, { input: {}, toolInvocationToken: undefined }),
      new Promise<undefined>((resolve) => setTimeout(() => resolve(undefined), 10000))
    ]);
    assert.ok(invoked, "CodeQL MCP invocation timed out");
    const text = invoked.content.find((part) => part instanceof vscode.LanguageModelTextPart);
    assert.ok(text instanceof vscode.LanguageModelTextPart);
    const result = JSON.parse(text.value);
    assert.equal(result.result_count, 1);
    assert.equal(result.findings[0].rule_id, "cpp/host-test");
    assert.equal(text.value.includes("PRIVATE TEST MESSAGE"), false);
    const matchTool = vscode.lm.tools.find((item) => item.name.includes("themis_codeql_match_paths"));
    assert.ok(matchTool, "VS Code did not discover the CodeQL path matcher");
    const matched = await Promise.race([
      vscode.lm.invokeTool(matchTool.name, {
        input: { paths: ["src/host.cpp", "src/other.cpp"] }, toolInvocationToken: undefined
      }),
      new Promise<undefined>((resolve) => setTimeout(() => resolve(undefined), 10000))
    ]);
    assert.ok(matched, "CodeQL path matcher invocation timed out");
    const matchedText = matched.content.find((part) => part instanceof vscode.LanguageModelTextPart);
    assert.ok(matchedText instanceof vscode.LanguageModelTextPart);
    const pathResult = JSON.parse(matchedText.value);
    assert.equal(pathResult.coverage, "caller_selected_paths_only");
    assert.deepEqual(pathResult.matches.map((entry: { primary_location_count: number }) =>
      entry.primary_location_count), [1, 0]);
    const graphTool = vscode.lm.tools.find((item) => item.name.includes("themis_codeql_path_graph"));
    assert.ok(graphTool, "VS Code did not discover the CodeQL path graph");
    const graph = await Promise.race([
      vscode.lm.invokeTool(graphTool.name, {
        input: { paths: ["src/host.cpp"] }, toolInvocationToken: undefined
      }),
      new Promise<undefined>((resolve) => setTimeout(() => resolve(undefined), 10000))
    ]);
    assert.ok(graph, "CodeQL graph invocation timed out");
    const graphText = graph.content.find((part) => part instanceof vscode.LanguageModelTextPart);
    assert.ok(graphText instanceof vscode.LanguageModelTextPart);
    const graphResult = JSON.parse(graphText.value);
    assert.equal(graphResult.storage, "transient");
    assert.equal(graphResult.matched_findings, 1);
    assert.equal(graphResult.nodes.length, 2);
    assert.equal(graphResult.edges[0].kind, "primary_location");
    assert.equal(graphText.value.includes("PRIVATE TEST MESSAGE"), false);
    await vscode.commands.executeCommand("themisdbDevdb.disableCodeqlMcp");
    assert.deepEqual(await provider.provideMcpServerDefinitions(cancellation.token), []);
    console.log("HOST PASS: installed extension invoked CodeQL findings, path matching and transient graph; file selection and approval simulated");
  } finally {
    loader._load = previous;
    cancellation.dispose();
    await vscode.commands.executeCommand("workbench.mcp.stopServer", id);
    rmSync(directory, { recursive: true, force: true });
  }
}
