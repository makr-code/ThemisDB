'use strict';
// Run: node --test .github/scripts/ci-failure-report.test.js
const test = require('node:test');
const assert = require('node:assert');
const { extractFindings, buildReport, renderMarkdown, fingerprint } = require('./ci-failure-report.js');

const LOG = [
  '2026-12-01T10:00:00.0000000Z \x1b[31m/home/runner/work/themisdb/themisdb/src/index/gpu_vector_index.cpp:42:13: error: use of undeclared identifier \'foo\'\x1b[0m',
  '2026-12-01T10:00:01.0000000Z   42 |   foo();',
  '2026-12-01T10:00:02.0000000Z /usr/bin/ld: libstorage.a(x.o): undefined reference to `themis::Bar::run()\'',
  '2026-12-01T10:00:03.0000000Z collect2: error: ld returned 1 exit status',
  '2026-12-01T10:00:04.0000000Z CPack Error: Cannot find NSIS',
  '2026-12-01T10:00:05.0000000Z curl: (6) Could not resolve host: example.org',
].join('\n');

test('classifies compile, link, package and infra findings with locations', () => {
  const f = extractFindings(LOG, 'build/3_compile.txt');
  const cats = new Set(f.map((x) => x.category));
  for (const c of ['compile', 'link', 'package', 'infra']) assert.ok(cats.has(c), c);
  const compile = f.find((x) => x.category === 'compile');
  assert.strictEqual(compile.file, 'src/index/gpu_vector_index.cpp');
  assert.strictEqual(compile.line, 42);
  assert.ok(!compile.message.includes('\x1b'));
});

test('fingerprint ignores line numbers and addresses', () => {
  assert.strictEqual(
    fingerprint('compile', 'a.cpp:10:5: error: boom 0x1f'),
    fingerprint('compile', 'a.cpp:99:7: error: boom 0xab'),
  );
});

test('no error evidence yields no actionable report', () => {
  const report = buildReport(extractFindings('all good\nstep finished', 'x.txt'));
  assert.strictEqual(report.actionable, false);
  assert.strictEqual(report.copilot_ready, false);
});

test('infra-only failures are actionable but not copilot-ready', () => {
  const report = buildReport(extractFindings('Could not resolve host: x', 'x.txt'));
  assert.strictEqual(report.actionable, true);
  assert.strictEqual(report.infra_only, true);
  assert.strictEqual(report.copilot_ready, false);
});

test('rendered body contains evidence, repro, criteria and agent instructions', () => {
  const report = buildReport(extractFindings(LOG, 'build/3_compile.txt'));
  assert.strictEqual(report.primary_category, 'link');
  assert.strictEqual(report.copilot_ready, true);
  const md = renderMarkdown(report, { workflow: 'Build: Mainline', runUrl: 'https://x/run/1', sha: 'abcdef1234567890' });
  for (const s of ['## Error Evidence', '## Reproduction', '## Acceptance Criteria', '## Agent Instructions', 'undefined reference', 'ci-failure:fingerprint:']) {
    assert.ok(md.includes(s), s);
  }
});
