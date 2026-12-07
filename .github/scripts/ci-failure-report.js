#!/usr/bin/env node

/**
 * CI Failure Report — turns raw CI logs into an actionable issue/PR-comment body.
 *
 * Unlike aggregate-build-errors.js (src/-only compiler diagnostics) this extractor
 * also recognizes linker, CMake, test, packaging, container and deploy failures,
 * and refuses to produce a report when no concrete error evidence exists.
 *
 * The rendered body follows .github/ISSUE_TEMPLATE/ci_failure.md so humans and the
 * Copilot Coding Agent read the same structure. See .github/AUTOMATED_ISSUES_AND_PRS.md.
 *
 * Env (CLI mode): LOG_DIR, OUT_MD, OUT_JSON, WORKFLOW, RUN_URL, SHA, BRANCH,
 *   MAX_FINDINGS (default 8), MAX_CONTEXT_LINES (default 6)
 */

const fs = require('fs');
const path = require('path');
const crypto = require('crypto');

const ANSI_RE = /\x1b\[[0-9;]*[A-Za-z]/g;
const TS_RE = /^\d{4}-\d{2}-\d{2}T[\d:.]+Z\s?/;

// Order matters: first match wins. `actionable` categories can be fixed from a repo change.
const RULES = [
  { category: 'link', re: /undefined reference to|multiple definition of|ld returned \d+ exit status|linker command failed with exit code|cannot find -l\S+|\bLNK\d{4}\b|ld: symbol\(s\) not found|lld: error:|collect2: error/ },
  { category: 'compile', re: /:\d+(:\d+)?: (fatal )?error:|\(\d+(,\d+)?\): (fatal )?error C\d+|\bfatal error: .+: No such file/ },
  { category: 'cmake', re: /CMake Error|Could NOT find|CMake Generate step failed|Configuring incomplete/ },
  { category: 'test', re: /\[\s+FAILED\s+\]|\*\*\*(Failed|Exception|Timeout)|The following tests FAILED|\b[1-9]\d* tests? failed\b|^\s*(?:FAILED|ERROR)\s+\S+\.py(?:::\S+)?(?:\s|$)|^\s*(?:FAIL|ERROR):\s+test\S*(?:\s|$)|^\s*=+.*\b[1-9]\d* (?:failed|errors?)\b.*=+\s*$/i },
  { category: 'package', re: /CPack Error|dpkg-deb: error|rpmbuild: error|\b(candle|light)\.exe\s*:\s*error|\bWiX(?:\s+Toolset)?\s*(?::\s*)?error\b|helm.*\bError:|Error: INSTALLATION FAILED|wingetcreate.*(error|failed)/i },
  { category: 'container', re: /ERROR: failed to (solve|build)|docker: Error|manifest unknown|denied: |unauthorized: |buildx failed/ },
  { category: 'deploy', re: /Error from server|rollout .*(failed|timed out)|deployment .*(failed|exceeded)|Unable to deploy/i },
  { category: 'infra', re: /ECONNRESET|ETIMEDOUT|Connection timed out|API rate limit exceeded|No space left on device|runner has received a shutdown signal|Could not resolve host|HTTP (429|502|503|504)/ },
];

const FIXABLE = new Set(['compile', 'link', 'cmake', 'test', 'package', 'container']);
const PRIORITY = ['link', 'compile', 'cmake', 'test', 'package', 'container', 'deploy', 'infra'];

const REPRO = {
  compile: 'cmake -S . -B build && cmake --build build --target <failing-target> 2>&1 | tail -n 200',
  link: 'cmake -S . -B build && cmake --build build --target <failing-target> 2>&1 | tail -n 200',
  cmake: 'cmake -S . -B build 2>&1 | tail -n 200',
  test: 'ctest --test-dir build -R "<failing-test>" --output-on-failure',
  package: 'cmake --build build --target package   # or the packaging step named in the context',
  container: 'docker build -f <Dockerfile from failing step> .',
  deploy: '# Not reproducible locally without target environment — see run logs',
  infra: '# Likely transient. Re-run the failed job before changing code.',
};

function clean(line) {
  return line.replace(ANSI_RE, '').replace(TS_RE, '').replace(/\r$/, '');
}

function normalizeForFingerprint(message) {
  return message
    .replace(/\/(home|__w|github)\/[^\s:]*\/(?=src\/|include\/|tests?\/|CMake)/g, '')
    .replace(/0x[0-9a-fA-F]+/g, '0x#')
    .replace(/:\d+(:\d+)?/g, ':#')
    .replace(/\(\d+(,\d+)?\)/g, '(#)')
    .replace(/\d{4}-\d{2}-\d{2}T[\d:.]+Z/g, '')
    .replace(/\s+/g, ' ')
    .trim()
    .slice(0, 240);
}

function fingerprint(category, message) {
  return crypto.createHash('sha1').update(`${category}|${normalizeForFingerprint(message)}`).digest('hex').slice(0, 12);
}

function extractLocation(message) {
  const gcc = message.match(/([^\s:()]+\.(?:c|cc|cpp|cxx|h|hh|hpp|cu|cuh|cmake|txt|yml|yaml|py)):(\d+)(?::\d+)?:/);
  if (gcc) return { file: gcc[1], line: Number(gcc[2]) };
  const msvc = message.match(/([^\s()]+\.(?:c|cc|cpp|cxx|h|hh|hpp|cu|cuh))\((\d+)(?:,\d+)?\)/);
  if (msvc) return { file: msvc[1], line: Number(msvc[2]) };
  const cmake = message.match(/CMake Error at ([^\s:]+):(\d+)/);
  if (cmake) return { file: cmake[1], line: Number(cmake[2]) };
  return { file: null, line: null };
}

function relativizeFile(file) {
  if (!file) return file;
  const norm = file.replace(/\\/g, '/');
  const m = norm.match(/(?:^|\/)((?:src|include|tests?|cmake|helm|docker|\.github)\/.+)$/);
  return m ? m[1] : norm;
}

function extractFindings(text, source, opts = {}) {
  const contextLines = opts.contextLines ?? 6;
  const lines = text.split('\n').map(clean);
  const found = [];
  for (let i = 0; i < lines.length; i++) {
    const line = lines[i];
    if (!line.trim()) continue;
    const rule = RULES.find((r) => r.re.test(line));
    if (!rule) continue;
    const excerpt = lines.slice(i, i + 1 + contextLines).filter((l) => l.trim()).join('\n');
    const loc = extractLocation(line);
    found.push({
      category: rule.category,
      message: line.trim().slice(0, 400),
      file: relativizeFile(loc.file),
      line: loc.line,
      excerpt,
      source,
    });
  }
  return found;
}

function walkLogFiles(dir) {
  const out = [];
  const stack = [dir];
  while (stack.length) {
    const cur = stack.pop();
    let entries;
    try {
      entries = fs.readdirSync(cur, { withFileTypes: true });
    } catch {
      continue;
    }
    for (const e of entries) {
      const full = path.join(cur, e.name);
      if (e.isDirectory()) stack.push(full);
      else if (/\.(log|txt)$/.test(e.name)) out.push(full);
    }
  }
  return out.sort();
}

function dedupe(findings) {
  const map = new Map();
  for (const f of findings) {
    const fp = fingerprint(f.category, f.message);
    const existing = map.get(fp);
    if (existing) {
      existing.count += 1;
    } else {
      map.set(fp, { ...f, fingerprint: fp, count: 1 });
    }
  }
  return Array.from(map.values()).sort((a, b) => {
    const pa = PRIORITY.indexOf(a.category);
    const pb = PRIORITY.indexOf(b.category);
    const linkSummary = (f) => f.category === 'link' && /ld returned \d+ exit status|linker command failed with exit code|\bLNK1120\b.*\bunresolved externals?\b/i.test(f.message);
    return pa - pb || Number(linkSummary(a)) - Number(linkSummary(b)) || b.count - a.count;
  });
}

function buildReport(findings, meta = {}) {
  const maxFindings = meta.maxFindings ?? 8;
  const unique = dedupe(findings);
  const top = unique.slice(0, maxFindings);
  const byCategory = {};
  for (const f of unique) byCategory[f.category] = (byCategory[f.category] || 0) + f.count;
  const primary = top[0] || null;
  const infraOnly = unique.length > 0 && unique.every((f) => f.category === 'infra');
  return {
    actionable: unique.length > 0,
    // Copilot gets work only with concrete, fixable evidence and a code location or named test.
    copilot_ready: top.some((f) => FIXABLE.has(f.category) && (f.file || f.category === 'test')),
    infra_only: infraOnly,
    primary_category: primary ? primary.category : '',
    primary_fingerprint: primary ? primary.fingerprint : '',
    total_unique: unique.length,
    by_category: byCategory,
    findings: top,
  };
}

function fence(text) {
  return '```text\n' + text.replace(/```/g, "'''") + '\n```';
}

function renderMarkdown(report, meta = {}) {
  const f = report.findings;
  const primary = f[0];
  const files = Array.from(new Set(f.map((x) => x.file).filter(Boolean))).slice(0, 10);
  const categories = Object.entries(report.by_category).map(([k, v]) => `${k}: ${v}`).join(', ');
  const out = [];
  out.push(`<!-- ci-failure:fingerprint:${report.primary_fingerprint} -->`);
  out.push('## Summary');
  out.push('');
  out.push(`**${primary.category.toUpperCase()}** failure in \`${meta.workflow || 'unknown workflow'}\`: ${primary.message.slice(0, 200)}`);
  out.push('');
  out.push(`Categories seen: ${categories}. Unique problems: ${report.total_unique}.`);
  out.push('');
  out.push('## Error Evidence');
  out.push('');
  out.push('<!-- Verbatim log excerpts, most relevant first. Do not paraphrase. -->');
  out.push('');
  f.forEach((x, i) => {
    const loc = x.file ? ` — \`${x.file}${x.line ? ':' + x.line : ''}\`` : '';
    out.push(`### ${i + 1}. ${x.category}${loc} (×${x.count}, \`${x.fingerprint}\`)`);
    out.push(`Source: \`${x.source}\``);
    out.push('');
    out.push(fence(x.excerpt));
    out.push('');
  });
  out.push('## Reproduction');
  out.push('');
  out.push(fence(REPRO[primary.category] || '# see run logs'));
  out.push('');
  out.push('Adapt target/preset to the failing job named in the source path above.');
  out.push('');
  out.push('## Acceptance Criteria');
  out.push('');
  out.push('<!-- Checkboxes are the work items. Keep only applicable ones. -->');
  out.push('');
  if (report.infra_only) {
    out.push('- [ ] Re-run the failed job; if it passes, close as transient infrastructure');
    out.push('- [ ] If it recurs, identify the unstable dependency/runner and add a retry or cache');
  } else {
    out.push(`- [ ] The failing step reproduces locally or the cause is identified from the log excerpt`);
    out.push(`- [ ] Root cause fixed with the smallest change (no unrelated refactoring)`);
    out.push(`- [ ] The original failing job/step (${meta.workflow || 'see run'}) passes on the PR`);
    out.push('- [ ] Regression test or CI check added where practical');
  }
  out.push('');
  out.push('## Context');
  out.push('');
  out.push(`- Workflow: ${meta.workflow || 'n/a'}`);
  if (meta.runUrl) out.push(`- Run: ${meta.runUrl}`);
  if (meta.sha) out.push(`- Commit: \`${String(meta.sha).slice(0, 12)}\``);
  if (meta.branch) out.push(`- Branch: \`${meta.branch}\``);
  if (files.length) out.push(`- Affected files: ${files.map((x) => `\`${x}\``).join(', ')}`);
  out.push('');
  out.push('## Agent Instructions');
  out.push('');
  out.push('- Scope: fix only the errors under "Error Evidence". Do not touch unrelated code or workflows.');
  out.push('- Read `.github/copilot-instructions.md` and the relevant `src/<module>/` docs first.');
  out.push('- Verify by running the reproduction command; include its output in the PR description.');
  out.push('- If the cause is infrastructure, credentials or missing external access, stop and comment instead of guessing.');
  out.push('- Open a **draft** PR using `.github/PULL_REQUEST_TEMPLATE/ci-fix.md`, with `Fixes #<this issue>`.');
  out.push('');
  out.push('## Human Triage');
  out.push('');
  out.push(`Automation state: ${report.copilot_ready ? '`copilot-ready` (concrete, fixable evidence)' : '`needs-human-triage` (no code location/test identified or infra-only)'}.`);
  out.push('Add the `queue/copilot` label to delegate to the Copilot Coding Agent (`blocked` pauses delegation); close as `not planned` if this is a known flake.');
  out.push('');
  return out.join('\n');
}

function analyzeLogDir(dir, meta = {}) {
  const all = [];
  for (const file of walkLogFiles(dir)) {
    let text;
    try {
      text = fs.readFileSync(file, 'utf8');
    } catch {
      continue;
    }
    all.push(...extractFindings(text, path.relative(dir, file), meta));
  }
  return buildReport(all, meta);
}

function main() {
  const meta = {
    workflow: process.env.WORKFLOW || '',
    runUrl: process.env.RUN_URL || '',
    sha: process.env.SHA || '',
    branch: process.env.BRANCH || '',
    maxFindings: Number.parseInt(process.env.MAX_FINDINGS || '8', 10) || 8,
    contextLines: Number.parseInt(process.env.MAX_CONTEXT_LINES || '6', 10) || 6,
  };
  const report = analyzeLogDir(process.env.LOG_DIR || '.', meta);
  const outMd = process.env.OUT_MD || '/tmp/ci-failure-issue.md';
  const outJson = process.env.OUT_JSON || '/tmp/ci-failure-report.json';
  fs.writeFileSync(outJson, JSON.stringify(report, null, 2));
  if (report.actionable) fs.writeFileSync(outMd, renderMarkdown(report, meta));
  if (process.env.GITHUB_OUTPUT) {
    fs.appendFileSync(process.env.GITHUB_OUTPUT, [
      `actionable=${report.actionable}`,
      `copilot_ready=${report.copilot_ready}`,
      `infra_only=${report.infra_only}`,
      `primary_category=${report.primary_category}`,
      `primary_fingerprint=${report.primary_fingerprint}`,
      `total_unique=${report.total_unique}`,
      `report_md=${report.actionable ? outMd : ''}`,
    ].join('\n') + '\n');
  }
  console.log(`ci-failure-report: actionable=${report.actionable} copilot_ready=${report.copilot_ready} unique=${report.total_unique}`);
}

if (require.main === module) {
  main();
}

module.exports = { extractFindings, buildReport, renderMarkdown, analyzeLogDir, fingerprint };
