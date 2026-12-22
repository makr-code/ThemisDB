import { randomBytes } from "node:crypto";
import * as vscode from "vscode";

function commandForMessage(message: unknown): string | undefined {
  if (typeof message !== "object" || message === null || Array.isArray(message) ||
      Object.keys(message).length !== 1 || !Object.hasOwn(message, "action")) {
    return undefined;
  }
  switch ((message as { action: unknown }).action) {
    case "setup": return "themisdbDevdb.setup";
    case "syncGithub": return "themisdbDevdb.syncGithub";
    case "syncRepository": return "themisdbDevdb.syncRepository";
    case "importReviewedChat": return "themisdbDevdb.importReviewedChat";
    case "enableAgentPlugin": return "themisdbDevdb.enableAgentPlugin";
    case "disableAgentPlugin": return "themisdbDevdb.disableAgentPlugin";
    case "enableDevdbMcp": return "themisdbDevdb.enableMcp";
    case "showSetupState": return "themisdbDevdb.showSetupState";
    case "enableCodeqlMcp": return "themisdbDevdb.enableCodeqlMcp";
    case "tracePullRequest": return "themisdbDevdb.tracePullRequest";
    case "checkHealth": return "themisdbDevdb.checkHealth";
    default: return undefined;
  }
}

export function openSecurityDashboard(): void {
  const panel = vscode.window.createWebviewPanel(
    "themisdbDevdbSecurityDashboard",
    "DevDB Security and Capabilities",
    vscode.ViewColumn.Active,
    { enableScripts: true, enableCommandUris: false, localResourceRoots: [] }
  );
  const nonce = randomBytes(32).toString("base64");
  panel.webview.html = dashboardHtml(nonce);
  let pending = false;
  const receiver = panel.webview.onDidReceiveMessage(async (message: unknown) => {
    const command = commandForMessage(message);
    if (!command || pending) return;
    pending = true;
    try {
      await vscode.commands.executeCommand(command);
    } catch {
      void vscode.window.showErrorMessage("The DevDB action could not be completed.");
    } finally {
      pending = false;
    }
  });
  panel.onDidDispose(() => receiver.dispose());
}

function dashboardHtml(nonce: string): string {
  return `<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src 'nonce-${nonce}'; style-src 'nonce-${nonce}'; connect-src 'none'; img-src 'none'; font-src 'none'; form-action 'none'; base-uri 'none';">
<title>DevDB Security and Capabilities</title>
<style nonce="${nonce}">
  body { color: var(--vscode-editor-foreground); background: var(--vscode-editor-background); font-family: var(--vscode-font-family); line-height: 1.5; padding: 1rem; }
  main { max-width: 48rem; }
  button { display: block; margin: .75rem 0; padding: .5rem .75rem; color: var(--vscode-button-foreground); background: var(--vscode-button-background); border: 1px solid var(--vscode-contrastBorder, transparent); cursor: pointer; }
  button:hover { background: var(--vscode-button-hoverBackground); }
  button:focus-visible { outline: 2px solid var(--vscode-focusBorder); outline-offset: 2px; }
</style>
</head>
<body>
<main>
  <h1>DevDB Security and Capabilities</h1>
  <p>This panel is read-only and does not connect automatically. Actions run only when selected and use the extension's existing prompts and consent dialogs.</p>
  <p>Guided setup can initialize the current repository's isolated privacy-minimized issue/PR metadata and must reach READY before DevDB MCP is available. It never guesses another repository. Enabling MCP makes read-only tools available to Copilot. The DevDB MCP is unauthenticated; CodeQL uses a selected local snapshot. Review the existing confirmation before enabling either.</p>
  <p>Disabling MCP withdraws its definition, but does not guarantee process termination or revoke access or credentials. Check and stop running or forwarded servers in the host's MCP controls.</p>
  <p>Health and PR trace may contact the configured DevDB and can prompt before sending a stored token. Results appear in the existing output channel. Health is not a readiness assessment; PR snapshots may be incomplete or stale.</p>
  <p>This panel does not grant Copilot write, graph, or vector access. The explicit GitHub and repository snapshot actions are local setup-owned write workflows with their own confirmation.</p>
  <p>The optional agent plugin contains a canvas and a narrowly scoped hook;
  VS Code may enable it in Copilot immediately after confirmation. Withdrawing it requires
  a new Copilot session to stop previously loaded hooks.</p>
  <h2>Actions</h2>
  <button type="button" data-action="showSetupState">Show sanitized setup state manifest</button>
  <button type="button" data-action="setup">Set up local backend, GitHub metadata and optional model</button>
  <button type="button" data-action="syncGithub">Sync GitHub issue and PR metadata</button>
  <button type="button" data-action="syncRepository">Snapshot selected repository files</button>
  <button type="button" data-action="importReviewedChat">Import reviewed chat summary</button>
  <button type="button" data-action="enableAgentPlugin">Make optional Copilot plugin available</button>
  <button type="button" data-action="disableAgentPlugin">Withdraw optional Copilot plugin</button>
  <button type="button" data-action="enableDevdbMcp">Enable DevDB read-only MCP</button>
  <button type="button" data-action="enableCodeqlMcp">Enable CodeQL snapshot read-only MCP</button>
  <button type="button" data-action="tracePullRequest">Trace a pull request</button>
  <button type="button" data-action="checkHealth">Check DevDB health</button>
</main>
<script nonce="${nonce}">
  const vscode = acquireVsCodeApi();
  document.querySelectorAll('button[data-action]').forEach((button) => {
    button.addEventListener('click', () => vscode.postMessage({ action: button.dataset.action }));
  });
</script>
</body>
</html>`;
}
