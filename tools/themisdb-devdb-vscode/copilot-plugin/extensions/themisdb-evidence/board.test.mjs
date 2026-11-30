import test from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import { createHash } from 'node:crypto';
import vm from 'node:vm';
import { evaluateBoard } from './board.mjs';
import { createInstances } from './instances.mjs';
import { startServer } from './server.mjs';
import declaration from './extension.json' with { type: 'json' };
import plugin from '../../.plugin/plugin.json' with { type: 'json' };

const sample = {
  selection: { issue: 12, pullRequest: 34 },
  evidence: [
    { kind: 'issue', source: 'github', status: 'present' },
    { kind: 'link', source: 'devdb_snapshot', status: 'truncated' }
  ]
};

test('board retains reported provenance and reports incomplete and absent evidence', () => {
  const result = evaluateBoard(sample);
  assert.deepEqual(result.input, sample);
  assert.deepEqual(result.summary.missingPresentEvidenceFor, ['pull_request', 'files', 'commits', 'link']);
  assert.equal(result.summary.incompleteObservations, 1);
  assert.match(result.summary.notice, /unverified/);
  assert.deepEqual(evaluateBoard({ selection: { issue: 1 }, evidence: [] }).summary.missingPresentEvidenceFor, ['issue']);
});

test('board rejects arbitrary strings, unknown fields and excessive inputs', () => {
  const invalid = [
    null, {}, { selection: {}, evidence: [] },
    { selection: { issue: 0 }, evidence: [] },
    { selection: { issue: 2147483648 }, evidence: [] },
    { selection: { issue: 1, repo: 'private' }, evidence: [] },
    { selection: { issue: 1 }, evidence: Array(21).fill(sample.evidence[0]) },
    { selection: { issue: 1 }, evidence: [{ ...sample.evidence[0], note: '<script>secret</script>' }] },
    { selection: { issue: 1 }, evidence: [{ kind: 'issue', source: 'github', status: 'verified' }] }
  ];
  for (const input of invalid) assert.throws(() => evaluateBoard(input));
});

test('instances are isolated, idempotent and cleaned up without affecting others', async () => {
  const instances = createInstances();
  const [first, repeated, second] = await Promise.all([instances.open('one'), instances.open('one'), instances.open('two')]);
  assert.equal(first, repeated);
  assert.notEqual(first, second);
  const exposed = instances.replace('one', sample);
  exposed.input.selection.issue = 999;
  assert.deepEqual(instances.get('one').input, sample);
  assert.equal(instances.get('two'), null);
  assert.throws(() => instances.replace('one', {}));
  assert.deepEqual(instances.get('one').input, sample);
  await instances.close('one');
  assert.throws(() => instances.get('one'));
  assert.equal((await request(second)).status, 200);
  await instances.close('two');
  await instances.close('two');
});

function request(url, options = {}) {
  return new Promise((resolve, reject) => {
    const req = http.request(url, options, response => {
      let body = '';
      response.setEncoding('utf8');
      response.on('data', chunk => { body += chunk; });
      response.on('end', () => resolve({ status: response.statusCode, headers: response.headers, body }));
    });
    req.on('error', reject);
    req.end();
  });
}

test('browser renders pasted agent results locally with the same validation', () => {
  const listeners = {};
  const nodes = {
    form: { addEventListener: (name, callback) => { listeners[name] = callback; } },
    '#board': { value: JSON.stringify(evaluateBoard(sample)) },
    '#output': { textContent: '' },
    '#status': { textContent: '' },
    '#clear': { addEventListener: (name, callback) => { listeners.clear = callback; } }
  };
  return startServer().then(async server => {
    try {
      const response = await request(server.url);
      const script = response.body.match(/<script>([\s\S]*)<\/script>/)[1];
      vm.runInNewContext(script, { document: { querySelector: key => nodes[key] } });
      listeners.submit({ preventDefault() {} });
      assert.equal(JSON.parse(nodes['#output'].textContent).input.selection.issue, 12);
      nodes['#board'].value = '{"selection":{"issue":1},"evidence":[{"kind":"<img>","source":"github","status":"present"}]}';
      listeners.submit({ preventDefault() {} });
      assert.equal(nodes['#output'].textContent, '');
      assert.match(nodes['#status'].textContent, /Cannot display/);
      listeners.clear();
      assert.equal(nodes['#board'].value, '');
    } finally {
      await server.close();
    }
  });
});

test('HTTP serves only fixed static content, rejects inputs and shuts down', async () => {
  const server = await startServer();
  try {
    const page = await request(server.url);
    assert.equal(page.status, 200);
    assert.equal(page.headers['cache-control'], 'no-store');
    assert.match(page.headers['content-security-policy'], /default-src 'none'/);
    const script = page.body.match(/<script>([\s\S]*)<\/script>/)[1];
    const hash = createHash('sha256').update(script.replace(/\r\n?/g, '\n')).digest('base64');
    assert.ok(page.headers['content-security-policy'].includes(`'sha256-${hash}'`));
    assert.doesNotMatch(page.body, /secret-to-reflect/);
    assert.equal((await request(`${server.url}?secret-to-reflect`)).status, 404);
    assert.equal((await request(`${server.url}anything`)).status, 404);
    assert.equal((await request(server.url, { method: 'POST' })).status, 404);
    assert.equal((await request(server.url, { headers: { Host: 'attacker.example' } })).status, 404);
    assert.equal((await request(server.url, { method: 'HEAD' })).body, '');
  } finally {
    await server.close();
  }
  await assert.rejects(request(server.url));
});

test('plugin and dormant sidecar declare the expected single canvas and actions', () => {
  assert.equal(plugin.extensions, 'extensions/');
  assert.equal(declaration.version, 1);
  assert.equal(declaration.initialization, 'module');
  assert.deepEqual(declaration.canvases.map(canvas => canvas.id), ['themisdb-traceability-evidence']);
  assert.deepEqual(declaration.canvases[0].actions.map(action => action.name), ['replace_board', 'get_board']);
});
