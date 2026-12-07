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

test('branch names containing wix-error are not package failures', () => {
  const log = [
    ' * [new branch] copilot/fix-cpack-wix-error -> origin/copilot/fix-cpack-wix-error',
    'WiX Toolset: error CNDL0001: invalid XML',
  ].join('\n');
  const findings = extractFindings(log, 'checkout.txt');
  assert.strictEqual(findings.length, 1);
  assert.strictEqual(findings[0].category, 'package');
  assert.match(findings[0].message, /WiX Toolset: error CNDL0001/);
});

test('successful CTest summaries are not failures, but nonzero failures are', () => {
  for (const log of [
    '100% tests passed, 0 tests failed out of 10',
    '100% tests passed, 0 tests failed out of 0',
    '0 tests failed',
  ]) {
    const report = buildReport(extractFindings(log, 'ctest.txt'));
    assert.strictEqual(report.actionable, false, log);
    assert.strictEqual(report.copilot_ready, false, log);
  }
  for (const log of ['1 test failed', '10 tests failed', '0% tests passed, 10 tests failed out of 10']) {
    assert.strictEqual(extractFindings(log, 'ctest.txt')[0].category, 'test', log);
  }
});

test('recognizes pytest and unittest failures without treating passing summaries as failures', () => {
  for (const log of [
    'FAILED tests/test_parser.py::test_input - AssertionError: bad input',
    'ERROR tests/test_parser.py::test_input - fixture not found',
    'FAIL: test_input (test_parser.ParserTest.test_input)',
    'ERROR: test_input (test_parser.ParserTest.test_input)',
    '=== 1 passed, 2 failed, 1 error in 0.12s ===',
  ]) {
    const report = buildReport(extractFindings(log, 'python.txt'));
    assert.strictEqual(report.primary_category, 'test', log);
    assert.strictEqual(report.copilot_ready, true, log);
  }
  for (const log of ['=== 10 passed in 0.12s ===', '=== 10 passed, 0 failed in 0.12s ===', 'OK']) {
    assert.strictEqual(buildReport(extractFindings(log, 'python.txt')).actionable, false, log);
  }
});

test('locations belong to the finding, not later unrelated diagnostics', () => {
  const findings = extractFindings([
    '/usr/bin/ld: undefined reference to `missing_symbol\'',
    'src/unrelated.cpp:42:3: error: unrelated compile failure',
    'CMake Error at cmake/Check.cmake:17 (message):',
    'tests/test_parser.py:19: error: bad input',
  ].join('\n'), 'mixed.txt');
  assert.strictEqual(findings[0].file, null);
  assert.strictEqual(findings[0].line, null);
  assert.strictEqual(findings[1].file, 'src/unrelated.cpp');
  assert.strictEqual(findings[1].line, 42);
  assert.strictEqual(findings[2].file, 'cmake/Check.cmake');
  assert.strictEqual(findings[2].line, 17);
  assert.strictEqual(findings[3].file, 'tests/test_parser.py');
  assert.strictEqual(findings[3].line, 19);
  const onlyLink = buildReport(extractFindings([
    '/usr/bin/ld: undefined reference to `missing_symbol\'',
    'src/unrelated.cpp:42:3: note: unrelated location',
  ].join('\n'), 'mixed.txt'));
  assert.strictEqual(onlyLink.copilot_ready, false);
  assert.ok(!renderMarkdown(onlyLink).includes('Affected files:'));
});

test('substantive linker findings outrank repeated generic linker summaries', () => {
  const logs = [
    'collect2: error: ld returned 1 exit status',
    'collect2: error: ld returned 1 exit status',
    'clang++: error: linker command failed with exit code 1',
    'app.exe : fatal error LNK1120: 1 unresolved externals',
    '/usr/bin/ld: libapp.a(foo.o): undefined reference to `missing_symbol\'',
  ];
  const report = buildReport(extractFindings(logs.join('\n'), 'link.txt'), { maxFindings: 1 });
  assert.match(report.findings[0].message, /undefined reference/);
  assert.strictEqual(report.primary_fingerprint, fingerprint('link', logs[4]));
  assert.strictEqual(report.total_unique, 4);
  const summaryOnly = buildReport(extractFindings(logs[0], 'link.txt'));
  assert.strictEqual(summaryOnly.primary_category, 'link');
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
