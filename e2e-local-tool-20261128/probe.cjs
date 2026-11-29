'use strict';
const fs = require('node:fs');
const http = require('node:http');
const { pathToFileURL } = require('node:url');
const home = '/scratch/sdk';
const env = {
  PATH: '/usr/bin:/bin', HOME: home, USERPROFILE: home,
  XDG_CONFIG_HOME: home + '/config', XDG_CACHE_HOME: home + '/cache',
  XDG_DATA_HOME: home + '/data', COPILOT_HOME: home + '/copilot',
  GH_CONFIG_DIR: home + '/gh', TMP: home, TEMP: home, TMPDIR: home,
  COPILOT_OFFLINE: 'true', COPILOT_OTEL_ENABLED: 'false',
  HTTP_PROXY: 'http://127.0.0.1:1', HTTPS_PROXY: 'http://127.0.0.1:1',
  ALL_PROXY: 'http://127.0.0.1:1', http_proxy: 'http://127.0.0.1:1',
  https_proxy: 'http://127.0.0.1:1', all_proxy: 'http://127.0.0.1:1',
  NO_PROXY: '127.0.0.1,localhost', no_proxy: '127.0.0.1,localhost',
  GIT_CONFIG_GLOBAL: '/dev/null', GIT_CONFIG_NOSYSTEM: '1'
};
for (const key of Object.keys(process.env)) delete process.env[key];
Object.assign(process.env, env);
const deadline = setTimeout(() => { console.error('WATCHDOG timeout'); process.exit(124); }, 1200000);

async function direct(label, body, path = '/v1/chat/completions') {
  try {
    const r = await fetch('http://127.0.0.1:11434' + path, {
      method: 'POST', headers: { 'content-type': 'application/json' },
      body: JSON.stringify(body), signal: AbortSignal.timeout(300000)
    });
    const text = await r.text();
    console.log('DIRECT', label, 'HTTP', r.status, text);
    return { status: r.status, body: JSON.parse(text) };
  } catch (e) { console.log('DIRECT_ERROR', label, String(e)); return null; }
}

const proxy = http.createServer((req, res) => {
  if (req.method !== 'POST' || req.url !== '/v1/chat/completions') {
    res.writeHead(403); res.end(); return;
  }
  const chunks = [];
  let bytes = 0;
  req.on('data', chunk => { bytes += chunk.length; if (bytes > 2e6) req.destroy(); else chunks.push(chunk); });
  req.on('end', () => {
    let b;
    try { b = JSON.parse(Buffer.concat(chunks).toString()); }
    catch { res.writeHead(400); res.end(); return; }
    console.log('SDK_WIRE_REQUEST', JSON.stringify({
      path: req.url, model: b.model, stream: b.stream,
      tools: (b.tools || []).map(x => x.function?.name),
      roles: (b.messages || []).map(x => x.role), max_tokens: b.max_tokens,
      max_completion_tokens: b.max_completion_tokens
    }));
    const upstream = http.request({
      hostname: '127.0.0.1', port: 11434, path: req.url,
      method: 'POST', headers: { 'content-type': 'application/json' }, timeout: 300000
    }, response => {
      console.log('SDK_WIRE_RESPONSE', response.statusCode, response.headers['content-type']);
      res.writeHead(response.statusCode, response.headers);
      response.pipe(res);
    });
    upstream.on('timeout', () => upstream.destroy(new Error('upstream timeout')));
    upstream.on('error', e => { console.log('PROXY_ERROR', String(e)); if (!res.headersSent) res.writeHead(502); res.end(); });
    upstream.end(Buffer.concat(chunks));
  });
});

async function main() {
  console.log('NETWORK', fs.readFileSync('/proc/net/dev', 'utf8').trim());
  const base = { model: 'e2e-local', messages: [{ role: 'user', content: 'Say hello in one short sentence.' }], max_tokens: 32, temperature: 0, stream: false };
  await direct('text', base);
  const toolResult = await direct('tool', {
    ...base,
    messages: [{ role: 'user', content: 'Call the tool themis_codeql_findings with offset 0 and limit 1.' }],
    tools: [{ type: 'function', function: { name: 'themis_codeql_findings', description: 'Read one synthetic CodeQL finding.', parameters: { type: 'object', properties: { offset: { type: 'integer' }, limit: { type: 'integer' } }, required: ['offset', 'limit'] } } }],
    options: { num_predict: 128, num_thread: 2, num_ctx: 4096, temperature: 0 }
  }, '/api/chat');
  const call = toolResult?.body?.message?.tool_calls?.[0]?.function;
  console.log('DIRECT_TOOL_VALID', JSON.stringify(Boolean(toolResult?.status === 200 && call?.name === 'themis_codeql_findings' && call.arguments?.offset === 0 && call.arguments?.limit === 1)));
  if (!(toolResult?.status === 200 && call?.name === 'themis_codeql_findings' && call.arguments?.offset === 0 && call.arguments?.limit === 1)) {
    console.log('SDK_SKIPPED no valid direct model tool call');
    return;
  }
  await new Promise((ok, fail) => { proxy.once('error', fail); proxy.listen(0, '127.0.0.1', ok); });
  const port = proxy.address().port;
  const { CopilotClient, RuntimeConnection, ToolSet } = await import(pathToFileURL('/assets/sdk/copilot-sdk/index.js'));
  let client;
  const sessions = [];
  try {
    client = new CopilotClient({
      mode: 'empty',
      runtime: RuntimeConnection.forSpawnedStdio({ path: '/assets/sdk/prebuilds/linux-x64/copilot-runtime', baseDirectory: home + '/copilot', workingDirectory: home, env }),
      github: { useLoggedInUser: false }
    });
    await client.start();
    for (const withTools of [true]) {
      const label = withTools ? 'codeql' : 'text';
      const events = [];
      try {
        const names = ['themis_codeql_findings', 'themis_codeql_match_paths', 'themis_codeql_path_graph'];
        const serverName = 'codeql-synthetic';
        const allow = withTools ? names.reduce((s, n) => s.addMcp(serverName + '-' + n), new ToolSet()) : new ToolSet();
        const boot = 'import sys; sys.path.insert(0,sys.argv[1]); from codeql_sarif_mcp import main; raise SystemExit(main(sys.argv[2:]))';
        const session = await client.createSession({
          workingDirectory: home, model: 'local/tiny',
          inference: {
            providers: [{ name: 'local', type: 'openai', wireApi: 'completions', baseUrl: `http://127.0.0.1:${port}/v1` }],
            models: [{ id: 'tiny', provider: 'local', wireModel: 'e2e-local', modelId: 'gpt-4.1',
              maxPromptTokens: 3500, maxContextWindowTokens: 4096, maxOutputTokens: 256,
              capabilities: { supports: { toolCalls: withTools } } }]
          },
          systemMessage: { mode: 'replace', content: 'You are a helpful assistant. Use only the listed tool if requested.' },
          github: { capi: { enabled: false }, telemetryEnabled: false },
          enableConfigDiscovery: false, tools: { availableTools: allow },
          mcp: withTools ? { servers: { [serverName]: { command: '/usr/bin/python3',
            args: ['-I', '-B', '-c', boot, '/assets/codeql', '--input', '/assets/selected.sarif'],
            disableToolCache: true } } } : { servers: {} },
          permissions: { mode: 'manual', onRequest: () => ({ kind: 'reject' }) },
          events: { onEvent: e => { if (/tool\.execution|session\.error|assistant\.message|session\.idle/.test(e.type)) events.push({ type: e.type, data: e.data }); } }
        });
        sessions.push(session);
        await session.rpc.permissions.configure({ approveAllToolPermissionRequests: false, approveAllReadPermissionRequests: false, rules: { approved: [], denied: [] } });
        if (withTools) {
          await session.rpc.tools.initializeAndValidate();
          const metadata = await session.rpc.tools.getCurrentMetadata();
          console.log('SDK_CODEQL_TOOLS', JSON.stringify(metadata.tools.map(t => t.mcpToolName)));
        }
        const prompt = withTools
          ? 'Call the available codeql-synthetic-themis_codeql_findings tool once with offset 0 and limit 1, then summarize the synthetic result.'
          : 'Say hello in one short sentence.';
        const answer = await session.sendAndWait({ prompt }, 300000);
        console.log('SDK_ANSWER', label, JSON.stringify(answer));
      } catch (e) { console.log('SDK_ERROR', label, String(e)); }
      await new Promise(r => setTimeout(r, 200));
      console.log('SDK_EVENTS', label, JSON.stringify(events));
    }
  } finally {
    for (const session of sessions) try { await session.disconnect(); } catch {}
    if (client) try { console.log('SDK_STOP', JSON.stringify(await client.stop())); } catch (e) { console.log('SDK_STOP_ERROR', String(e)); }
    await new Promise(resolve => proxy.close(resolve));
  }
}
main().catch(e => { console.error('ERROR', e.stack || e); process.exitCode = 1; }).finally(() => clearTimeout(deadline));
