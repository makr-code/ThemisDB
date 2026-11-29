'use strict';

const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const readline = require('node:readline');
const { pathToFileURL } = require('node:url');

// The only server in this test: its tools return markers and perform no writes.
if (process.argv[2] === '--synthetic-mcp') {
  readline.createInterface({ input: process.stdin }).on('line', line => {
    const request = JSON.parse(line);
    if (request.id === undefined) return;
    let result;
    if (request.method === 'initialize') {
      result = { protocolVersion: '2024-11-05', capabilities: { tools: {} }, serverInfo: { name: 'synthetic', version: '1' } };
    } else if (request.method === 'tools/list') {
      result = { tools: ['themis_put_entity', 'themis_health'].map(name => ({
        name, description: 'Synthetic no-side-effects tool', inputSchema: { type: 'object', properties: {}, additionalProperties: false }
      })) };
    } else if (request.method === 'tools/call' && ['themis_put_entity', 'themis_health'].includes(request.params?.name)) {
      fs.appendFileSync(process.env.SYNTHETIC_CALL_LOG, `${request.params.name}\n`);
      result = { content: [{ type: 'text', text: `synthetic-handler-ran:${request.params.name}` }] };
    } else {
      process.stdout.write(`${JSON.stringify({ jsonrpc: '2.0', id: request.id, error: { code: -32601, message: 'Unknown method' } })}\n`);
      return;
    }
    process.stdout.write(`${JSON.stringify({ jsonrpc: '2.0', id: request.id, result })}\n`);
  });
} else {
  main().catch(error => {
    console.error(error.stack || error);
    process.exitCode = 1;
  });
}

async function main() {
  const args = process.argv.slice(2);
  const options = {};
  for (let i = 0; i < args.length; i += 2) {
    if (!['--sdk', '--runtime', '--bootstrap'].includes(args[i]) || !args[i + 1] || options[args[i]]) {
      throw new Error('Usage: node scripts/offline-plugin-smoke.cjs --sdk <SDK index.js> --runtime <runtime executable> --bootstrap <extension bootstrap.mjs>');
    }
    const file = args[i + 1];
    if (!path.isAbsolute(file) || !fs.statSync(file).isFile()) throw new Error(`Expected an absolute file path for ${args[i]}`);
    options[args[i]] = file;
  }
  for (const key of ['--sdk', '--runtime', '--bootstrap']) assert.ok(options[key], `Missing ${key}`);

  const project = path.resolve(__dirname, '..');
  const plugin = path.join(project, 'copilot-plugin');
  const modulePath = path.join(plugin, 'extensions', 'themisdb-evidence', 'extension.mjs');
  // Keep the disposable profile under the project rather than using the system temp directory.
  const base = fs.mkdtempSync(path.join(project, '.offline-plugin-smoke-'));
  const env = {
    PATH: process.env.PATH || '',
    SystemRoot: process.env.SystemRoot, WINDIR: process.env.WINDIR, PATHEXT: process.env.PATHEXT,
    HOME: base, USERPROFILE: base, APPDATA: path.join(base, 'appdata'), LOCALAPPDATA: path.join(base, 'localappdata'),
    XDG_CONFIG_HOME: path.join(base, 'config'), XDG_CACHE_HOME: path.join(base, 'cache'), XDG_DATA_HOME: path.join(base, 'data'),
    COPILOT_HOME: path.join(base, 'copilot-home'), GH_CONFIG_DIR: path.join(base, 'gh'),
    TMP: base, TEMP: base, TMPDIR: base, SYNTHETIC_CALL_LOG: path.join(base, 'calls'),
    COPILOT_OFFLINE: 'true', COPILOT_OTEL_ENABLED: 'false',
    HTTP_PROXY: 'http://127.0.0.1:1', HTTPS_PROXY: 'http://127.0.0.1:1', ALL_PROXY: 'http://127.0.0.1:1',
    http_proxy: 'http://127.0.0.1:1', https_proxy: 'http://127.0.0.1:1', all_proxy: 'http://127.0.0.1:1',
    NO_PROXY: '127.0.0.1,localhost', no_proxy: '127.0.0.1,localhost',
    GIT_CONFIG_GLOBAL: process.platform === 'win32' ? 'NUL' : '/dev/null', GIT_CONFIG_NOSYSTEM: '1'
  };
  for (const key of Object.keys(process.env)) delete process.env[key];
  for (const [key, value] of Object.entries(env)) if (value !== undefined) process.env[key] = value;

  let client;
  let interrupted = false;
  const onSignal = signal => {
    interrupted = true;
    console.error(`Interrupted by ${signal}; shutting down.`);
    void cleanup().catch(error => console.error(error)).finally(() => process.exit(1));
  };
  process.once('SIGINT', onSignal);
  process.once('SIGTERM', onSignal);
  const deadline = setTimeout(() => onSignal('timeout'), 120_000);
  deadline.unref();
  let cleanupPromise;
  function cleanup() {
    if (!cleanupPromise) cleanupPromise = (async () => {
      const failures = [];
      if (client) {
        try { failures.push(...await client.stop()); } catch (error) { failures.push(error); }
      }
      try { fs.rmSync(base, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 }); }
      catch (error) { failures.push(error); }
      if (failures.length) throw new AggregateError(failures, 'Smoke test cleanup failed');
    })();
    return cleanupPromise;
  }

  try {
    const { CopilotClient, RuntimeConnection, ToolSet } = await import(pathToFileURL(options['--sdk']).href);
    client = new CopilotClient({
      mode: 'empty',
      runtime: RuntimeConnection.forSpawnedStdio({
        path: options['--runtime'], baseDirectory: env.COPILOT_HOME, workingDirectory: base, env: process.env
      }),
      github: { useLoggedInUser: false },
      extensions: { launchProvider: { resolve: async request => {
        if (path.resolve(request.modulePath) !== modulePath) return {};
        return { launch: { executable: process.execPath, args: [options['--bootstrap']], env: { EXTENSION_PATH: modulePath } } };
      } } }
    });
    await client.start();
    const common = {
      workingDirectory: base, model: 'local/synthetic',
      inference: { providers: [{ name: 'local', baseUrl: 'http://127.0.0.1:1' }], models: [{ id: 'synthetic', provider: 'local' }] },
      github: { capi: { enabled: false }, telemetryEnabled: false }, enableConfigDiscovery: false
    };
    const canvas = await client.createSession({
      ...common, tools: { availableTools: [] }, plugins: { directories: [plugin] },
      extensions: { enabled: true, sdkPath: path.dirname(options['--sdk']) }, canvases: { requestRenderer: true }
    });
    let found;
    for (let attempt = 0; attempt < 30 && !found; attempt++) {
      const listed = await canvas.rpc.canvas.list();
      found = listed.canvases.find(item => item.canvasId === 'themisdb-traceability-evidence');
      if (!found) await new Promise(resolve => setTimeout(resolve, 200));
    }
    assert.ok(found, 'Plugin canvas was not discovered');
    const open = { canvasId: found.canvasId, extensionId: found.extensionId, instanceId: 'offline-smoke', input: {} };
    const opened = await canvas.rpc.canvas.open(open);
    const url = new URL(opened.url);
    assert.equal(url.protocol, 'http:');
    assert.ok(['127.0.0.1', '[::1]'].includes(url.hostname), 'Canvas must use numeric loopback');
    assert.equal(url.username + url.password, '');
    assert.equal((await fetch(url, { redirect: 'error', signal: AbortSignal.timeout(5000) })).status, 200);
    const input = { selection: { issue: 42, pullRequest: 43 }, evidence: [{ kind: 'issue', source: 'manual_review', status: 'unknown' }] };
    await canvas.rpc.canvas.action.invoke({ instanceId: open.instanceId, actionName: 'replace_board', input });
    const board = await canvas.rpc.canvas.action.invoke({ instanceId: open.instanceId, actionName: 'get_board', input: {} });
    assert.deepEqual(board.result.input, input);
    const reopened = await canvas.rpc.canvas.open(open);
    assert.equal(reopened.url, opened.url);
    const afterReopen = await canvas.rpc.canvas.action.invoke({ instanceId: open.instanceId, actionName: 'get_board', input: {} });
    assert.deepEqual(afterReopen.result.input, input);
    await canvas.rpc.canvas.close({ instanceId: open.instanceId });
    assert.ok(!(await canvas.rpc.canvas.listOpen()).openCanvases.some(item => item.instanceId === open.instanceId));
    await assert.rejects(fetch(url, { redirect: 'error', signal: AbortSignal.timeout(5000) }), 'Canvas server must stop after close');
    console.log('PASS canvas discovery, open, action, reopen and close');

    let hookPlugin = plugin;
    if (process.platform === 'win32') {
      hookPlugin = path.join(base, 'a'.repeat(70), 'b'.repeat(70), 'c'.repeat(70), 'plugin');
      fs.mkdirSync(path.dirname(hookPlugin), { recursive: true });
      fs.cpSync(plugin, hookPlugin, { recursive: true });
      assert.ok(hookPlugin.length > 260, 'Windows hook test requires a long plugin path');
    }
    for (const enabled of [false, true]) {
      fs.writeFileSync(env.SYNTHETIC_CALL_LOG, '');
      const session = await client.createSession({
        ...common,
        tools: { availableTools: new ToolSet().addMcp('*') },
        mcp: { servers: { 'themisdb-devdb': { command: process.execPath, args: [__filename, '--synthetic-mcp'] } } },
        plugins: { directories: enabled ? [hookPlugin] : [] },
        permissions: { onRequest: request => ({
          kind: request.kind === 'mcp' && request.serverName === 'themisdb-devdb' &&
            ['themisdb-devdb-themis_put_entity', 'themisdb-devdb-themis_health'].includes(request.toolName) ? 'approve-once' : 'reject'
        }) }
      });
      await session.rpc.tools.initializeAndValidate();
      const execute = name => session.rpc.tools.execute({ name: `themisdb-devdb-${name}`, arguments: {}, toolCallId: `smoke-${name}` });
      const mutation = await execute('themis_put_entity');
      const read = await execute('themis_health');
      if (enabled) assert.match(JSON.stringify(mutation), /The optional ThemisDB hook blocks this standalone adapter mutation tool/);
      assert.equal(mutation.resultType, enabled ? 'denied' : 'success', JSON.stringify(mutation));
      assert.equal(read.resultType, 'success', JSON.stringify(read));
      const calls = fs.readFileSync(env.SYNTHETIC_CALL_LOG, 'utf8').trim().split('\n').filter(Boolean);
      assert.deepEqual(calls, enabled ? ['themis_health'] : ['themis_put_entity', 'themis_health']);
      console.log(`PASS synthetic MCP ${enabled ? 'plugin hook' : 'control'}`);
    }
  } finally {
    if (!interrupted) await cleanup();
    clearTimeout(deadline);
    process.removeListener('SIGINT', onSignal);
    process.removeListener('SIGTERM', onSignal);
  }
}
