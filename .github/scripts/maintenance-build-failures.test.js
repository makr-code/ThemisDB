'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { collect, findChronicIssue, resolveChronicIssueForUpdate, upsertFindings } = require('./maintenance-build-failures.js');

const repo = { owner: 'example', repo: 'project' };

function withLogs(callback) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'maintenance-failures-'));
  try {
    const write = (name, meta, text) => {
      const bundle = path.join(dir, name);
      fs.mkdirSync(bundle);
      fs.writeFileSync(path.join(bundle, '_metadata.json'), JSON.stringify(meta));
      fs.writeFileSync(path.join(bundle, 'build.log'), text);
    };
    return callback(dir, write);
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
}

function fixture(run, workflow, date) {
  return { run_id: run, workflow, created_at: date, head_sha: `sha${run}`, head_branch: `branch${run}`,
    html_url: `https://github.com/example/project/actions/runs/${run}` };
}

function fakeGitHub(issues) {
  const writes = [];
  const labelReads = [];
  return {
    writes,
    labelReads,
    paginate: async (_method, params) => {
      assert.equal(params.state, 'all');
      return issues;
    },
    rest: { issues: {
      listForRepo() {},
      getLabel: async (args) => { labelReads.push(args); },
      createLabel: async (args) => writes.push({ kind: 'label', ...args }),
      addLabels: async (args) => writes.push({ kind: 'addLabels', ...args }),
      update: async (args) => writes.push({ kind: 'update', ...args }),
      create: async (args) => writes.push({ kind: 'create', ...args }),
    } },
  };
}

test('each fingerprint uses its actual newest source run, including manual lookback bundles', () => {
  withLogs((dir, write) => {
    write('run-logs-1', fixture(1, 'Build A', '2026-12-01T00:00:00Z'),
      'src/old.cpp:1: error: old\nsrc/shared.cpp:1: error: shared');
    write('run-logs-2', fixture(2, 'Build B', '2026-12-02T00:00:00Z'),
      'src/shared.cpp:9: error: shared\nsrc/new.cpp:2: error: new');
    write('invalid', { run_id: 3 }, 'src/bad.cpp:1: error: missing metadata');
    const warnings = [];
    const findings = collect(dir, 'https://github.com', repo, (message) => warnings.push(message));
    assert.equal(findings.length, 3);
    const shared = findings.find((item) => item.report.findings[0].message.includes('shared'));
    assert.equal(shared.meta.runId, 2);
    assert.equal(shared.meta.workflow, 'Build B');
    assert.equal(shared.meta.sha, 'sha2');
    assert.equal(shared.meta.branch, 'branch2');
    assert.equal(shared.meta.runUrl, 'https://github.com/example/project/actions/runs/2');
    assert.equal(shared.report.findings.length, 1);
    assert.ok(!shared.report.findings[0].excerpt.includes('error: new'));
    assert.ok(findings.slice(0, 2).every((item) => item.firstSeen === Date.parse('2026-12-01T00:00:00Z')));
    assert.equal(warnings.length, 1);
  });
});

test('existing issues all update, one new issue per run, and subsequent runs advance', async () => {
  const findings = withLogs((dir, write) => {
    write('logs', fixture(22, 'Build Evidence', '2026-12-02T00:00:00Z'),
      Array.from({ length: 12 }, (_, i) => `src/file${i}.cpp:1: error: failure${i}`).join('\n'));
    return collect(dir, 'https://github.com', repo);
  });
  const existing = [findings[1], findings[10]].map((item, index) => ({
    number: index + 10, state: 'open', body: `<!-- ci-failure:fingerprint:${item.report.primary_fingerprint} -->`,
    labels: [{ name: 'keep' }],
  }));
  const github = fakeGitHub(existing);
  const actions = await upsertFindings({ github, repo, findings });
  assert.equal(actions.filter((action) => action.operation === 'updated').length, 2);
  assert.equal(actions.filter((action) => action.operation === 'created').length, 1);
  assert.equal(github.writes.filter((write) => write.kind === 'update').length, 2);
  const created = github.writes.find((write) => write.kind === 'create');
  assert.match(created.body, /source_run: 22 \(https:\/\/github.com\/example\/project\/actions\/runs\/22\)/);
  assert.match(created.body, /source_sha: sha22/);
  assert.match(created.title, /Build Evidence/);
  assert.equal((created.body.match(/### 1\. compile/g) || []).length, 1);
  assert.equal((created.body.match(/<!-- ci-failure:fingerprint:/g) || []).length, 1);
  for (const other of findings) {
    if (created.body.includes(`<!-- ci-failure:fingerprint:${other.report.primary_fingerprint} -->`)) continue;
    assert.ok(!created.body.includes(other.report.findings[0].message), 'unrelated error leaked into excerpt');
  }
  const updated = github.writes.find((write) => write.kind === 'update');
  assert.ok(!('labels' in updated));
  assert.ok(!('assignees' in updated));
  assert.ok(github.writes.filter((write) => write.kind === 'addLabels').every(
    (write) => write.labels.every((label) => !label.startsWith('status/'))));
  existing.push({ number: 12, state: 'open', body: created.body, labels: [] });
  const next = fakeGitHub(existing);
  await upsertFindings({ github: next, repo, findings });
  assert.equal(next.writes.filter((write) => write.kind === 'update').length, 3);
  assert.notEqual(next.writes.find((write) => write.kind === 'create').body, created.body);
});

test('dry run is read-only and existing closed issue prevents a duplicate', async () => {
  const findings = withLogs((dir, write) => {
    write('logs', fixture(33, 'Build', '2026-12-02T00:00:00Z'),
      'src/a.cpp:1: error: a\nsrc/b.cpp:1: error: b');
    return collect(dir, 'https://github.com', repo);
  });
  const github = fakeGitHub([{ number: 1, state: 'closed',
    body: `<!-- ci-failure:fingerprint:${findings[0].report.primary_fingerprint} -->` }]);
  const actions = await upsertFindings({ github, repo, findings, dryRun: true });
  assert.equal(actions[0].operation, 'skipped-closed');
  assert.equal(actions[1].operation, 'created');
  assert.deepEqual(github.writes, []);
  assert.deepEqual(github.labelReads, []);
});

test('preserves bounded multiline evidence and stops before an independent diagnostic', () => {
  withLogs((dir, write) => {
    write('logs', fixture(23, 'Build', '2026-12-02T00:00:00Z'), [
      'CMake Error at CMakeLists.txt:12 (find_package):',
      '  The package Foo was not found.',
      '  Install its development files.',
      'src/next.cpp:4: error: unrelated',
      '  next error detail',
      '[  FAILED  ] Suite.Test',
      '  Expected true, got false',
      'CMake Error: Another independent problem',
      '  unrelated cmake detail',
    ].join('\n'));
    const findings = collect(dir, 'https://github.com', repo);
    const excerpt = (text) => findings.find((item) => item.report.findings[0].message.includes(text)).report.findings[0].excerpt;
    assert.match(excerpt('CMake Error at'), /The package Foo was not found\.\n  Install its development files\./);
    assert.doesNotMatch(excerpt('CMake Error at'), /next\.cpp|next error detail/);
    assert.match(excerpt('Suite.Test'), /Expected true, got false/);
    assert.doesNotMatch(excerpt('Suite.Test'), /Another independent problem|unrelated cmake detail/);
  });
});

test('selects substantive linker evidence ahead of generic summaries, even if summary is older', async () => {
  const findings = withLogs((dir, write) => {
    write('old', fixture(20, 'Build A', '2026-12-01T00:00:00Z'), 'collect2: error: ld returned 1 exit status');
    write('new', fixture(21, 'Build B', '2026-12-02T00:00:00Z'), [
      'collect2: error: ld returned 1 exit status',
      '/usr/bin/ld: foo.o: undefined reference to `missing_symbol`',
    ].join('\n'));
    return collect(dir, 'https://github.com', repo);
  });
  const github = fakeGitHub([]);
  await upsertFindings({ github, repo, findings });
  assert.match(github.writes.find((write) => write.kind === 'create').body, /undefined reference to `missing_symbol`/);
  const substantive = findings.find((item) => item.report.findings[0].message.includes('undefined reference'));
  const existing = fakeGitHub([{ number: 1, state: 'open', body: `<!-- ci-failure:fingerprint:${substantive.report.primary_fingerprint} -->`, labels: [] }]);
  const actions = await upsertFindings({ github: existing, repo, findings });
  assert.deepEqual(actions.map((action) => action.operation), ['updated']);
  const summaryOnly = fakeGitHub([]);
  await upsertFindings({ github: summaryOnly, repo, findings: findings.filter((item) => item !== substantive) });
  assert.equal(summaryOnly.writes.filter((write) => write.kind === 'create').length, 1);
});

test('closed issues are not modified; open issue status and assignees are preserved', async () => {
  const findings = withLogs((dir, write) => {
    write('logs', fixture(24, 'Build', '2026-12-02T00:00:00Z'),
      'src/a.cpp:1: error: a\nsrc/b.cpp:1: error: b');
    return collect(dir, 'https://github.com', repo);
  });
  const github = fakeGitHub(findings.map((item, index) => ({
    number: index + 1, state: index ? 'closed' : 'open',
    body: `<!-- ci-failure:fingerprint:${item.report.primary_fingerprint} -->`,
    labels: [{ name: 'status/in-progress' }, { name: 'user-label' }],
    assignees: [{ login: 'owner' }],
  })));
  const actions = await upsertFindings({ github, repo, findings });
  assert.deepEqual(actions.map((action) => action.operation), ['updated', 'skipped-closed']);
  const update = github.writes.find((write) => write.kind === 'update');
  assert.equal(update.issue_number, 1);
  assert.ok(!('assignees' in update) && !('labels' in update) && !('state' in update));
  const add = github.writes.find((write) => write.kind === 'addLabels');
  assert.deepEqual(add.labels, ['ci/failure', 'ci/compile']);
  assert.ok(github.writes.every((write) => write.issue_number !== 2));
});

test('chronic issue resolution prefers open issue over closed and ignores PRs', () => {
  const body = '<!-- ci-build:type:chronic-error-report -->';
  const issues = [
    { number: 1, state: 'closed', body },
    { number: 2, state: 'open', body, pull_request: {} },
    { number: 3, state: 'open', body },
  ];
  assert.equal(findChronicIssue(issues).number, 3);
  assert.equal(findChronicIssue(issues.slice(0, 2)), undefined);
  assert.equal(findChronicIssue([{ number: 4, state: 'open', title: '🔴 Chronic Build Failures — Error Report' }]).number, 4);
});

test('chronic issue validation cannot create and skips deleted, closed, and changed trackers', async () => {
  const warnings = [];
  const core = { warning: (message) => warnings.push(message) };
  let issue = { number: 8, state: 'open', body: '<!-- ci-build:type:chronic-error-report -->' };
  const github = { rest: { issues: { get: async () => {
    if (!issue) throw Object.assign(new Error('missing'), { status: 404 });
    return { data: issue };
  } } } };
  const resolve = () => resolveChronicIssueForUpdate({ github, repo, core, issueNumber: '8' });
  assert.equal(await resolve(), 8);
  issue = { ...issue, state: 'closed' };
  assert.equal(await resolve(), null);
  issue = { number: 8, state: 'open', body: 'not a digest' };
  assert.equal(await resolve(), null);
  issue = null;
  assert.equal(await resolve(), null);
  assert.equal(warnings.length, 3);
});

test('a chronic tracker containing a fingerprint cannot be overwritten as a fingerprint issue', async () => {
  const findings = withLogs((dir, write) => {
    write('logs', fixture(44, 'Build', '2026-12-02T00:00:00Z'), 'src/a.cpp:1: error: a');
    return collect(dir, 'https://github.com', repo);
  });
  const github = fakeGitHub([{ number: 5, state: 'open',
    body: `<!-- ci-build:type:chronic-error-report -->\n<!-- ci-failure:fingerprint:${findings[0].report.primary_fingerprint} -->` }]);
  const actions = await upsertFindings({ github, repo, findings });
  assert.equal(actions[0].operation, 'created');
  assert.equal(github.writes.filter((write) => write.kind === 'update').length, 0);
});

test('workflow passes paginated chronic resolution to its upsert and records source metadata', () => {
  const workflow = fs.readFileSync(path.join(process.cwd(), '.github/workflows/maintenance-build-issues.yml'), 'utf8');
  assert.match(workflow, /const issues = await github\.paginate\(github\.rest\.issues\.listForRepo/);
  const steps = workflow.split(/\n      - name: /);
  const resolve = steps.find((step) => step.startsWith('Resolve existing chronic build failure issue'));
  assert.match(resolve, /steps\.previous-state\.outputs\.issue_number != ''/);
  assert.match(resolve, /resolveChronicIssueForUpdate/);
  assert.doesNotMatch(resolve, /upsert_issue|issues\.create/);
  for (const name of ['Normalize chronic build issue labels', 'Append latest chronic build errors as issue comment']) {
    const step = steps.find((item) => item.startsWith(name));
    assert.match(step, /steps\.chronic-issue\.outputs\.issue_number != ''/, name);
  }
  for (const field of ['html_url', 'head_sha', 'head_branch']) {
    assert.equal((workflow.match(new RegExp(`${field}: run\\.${field}`, 'g')) || []).length, 2);
  }
  assert.match(workflow, /DRY_RUN: \$\{\{ github\.event_name == 'workflow_dispatch' && inputs\.dry_run == true \}\}/);
  assert.match(workflow, /concurrency:\s*\n\s*#[^\n]*\n\s*group: ci-maintenance-build-issues\s*\n\s*cancel-in-progress: false\s*\n\s*queue: max/);
});
