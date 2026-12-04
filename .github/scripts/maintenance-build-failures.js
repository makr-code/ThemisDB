'use strict';

const fs = require('fs');
const path = require('path');
const { analyzeLogDir, buildReport, extractFindings, renderMarkdown } = require('./ci-failure-report.js');

const marker = (fingerprint) => `<!-- ci-failure:fingerprint:${fingerprint} -->`;
const isLinkSummary = (finding) => finding.category === 'link' &&
  /ld returned \d+ exit status|linker command failed with exit code|\bLNK1120\b.*\bunresolved externals?\b/i.test(finding.message);

function scopedExcerpt(excerpt) {
  const lines = excerpt.split('\n');
  const next = lines.findIndex((line, index) => index > 0 && extractFindings(line, '', { contextLines: 0 }).length);
  return lines.slice(0, next < 0 ? lines.length : next).join('\n');
}

function findChronicIssue(issues) {
  const eligible = issues.filter((issue) => !issue.pull_request);
  const matches = eligible.filter((issue) => (issue.body || '').includes('<!-- ci-build:type:chronic-error-report -->'));
  const byTitle = eligible.filter((issue) => issue.title === '🔴 Chronic Build Failures — Error Report');
  return matches.find((issue) => issue.state === 'open') ||
    byTitle.find((issue) => issue.state === 'open');
}

async function resolveChronicIssueForUpdate({ github, repo, core, issueNumber }) {
  let issue;
  try {
    ({ data: issue } = await github.rest.issues.get({ ...repo, issue_number: Number(issueNumber) }));
  } catch (error) {
    if (error.status !== 404) throw error;
    core.warning(`Chronic issue #${issueNumber} no longer exists; skipping digest updates.`);
    return null;
  }
  if (issue.state !== 'open' || !findChronicIssue([issue])) {
    core.warning(`Chronic issue #${issueNumber} is closed or no longer a digest; skipping updates.`);
    return null;
  }
  return issue.number;
}

function collect(logDir, serverUrl, repo, warn = () => {}) {
  const bundles = [];
  for (const entry of fs.readdirSync(logDir, { withFileTypes: true })) {
    if (!entry.isDirectory()) continue;
    const dir = path.join(logDir, entry.name);
    let meta;
    try {
      meta = JSON.parse(fs.readFileSync(path.join(dir, '_metadata.json'), 'utf8'));
    } catch (error) {
      warn(`Skipping ${entry.name}: missing or invalid source metadata (${error.message})`);
      continue;
    }
    if (!Number.isSafeInteger(meta.run_id) || meta.run_id <= 0 ||
        !meta.workflow || !meta.head_sha || !meta.created_at || !Number.isFinite(Date.parse(meta.created_at))) {
      warn(`Skipping ${entry.name}: incomplete source run metadata`);
      continue;
    }
    const report = analyzeLogDir(dir, { maxFindings: Number.MAX_SAFE_INTEGER, contextLines: 6 });
    bundles.push({ meta, dir: entry.name, report });
  }
  bundles.sort((a, b) => Date.parse(b.meta.created_at) - Date.parse(a.meta.created_at) ||
    b.meta.run_id - a.meta.run_id || a.dir.localeCompare(b.dir));
  const byFingerprint = new Map();
  for (const { meta, dir, report } of bundles) {
    for (const [rank, finding] of report.findings.entries()) {
      if (byFingerprint.has(finding.fingerprint)) {
        byFingerprint.get(finding.fingerprint).firstSeen = Date.parse(meta.created_at);
        continue;
      }
      const scoped = buildReport([finding]);
      scoped.findings[0] = { ...finding, excerpt: scopedExcerpt(finding.excerpt), source: `${dir}/${finding.source}` };
      scoped.by_category = { [finding.category]: finding.count };
      byFingerprint.set(finding.fingerprint, {
        report: scoped,
        rank,
        firstSeen: Date.parse(meta.created_at),
        meta: {
          workflow: meta.workflow,
          runUrl: meta.html_url || `${serverUrl}/${repo.owner}/${repo.repo}/actions/runs/${meta.run_id}`,
          sha: meta.head_sha,
          branch: meta.head_branch || '',
          runId: meta.run_id,
        },
      });
    }
  }
  return [...byFingerprint.values()].sort((a, b) =>
    Number(isLinkSummary(a.report.findings[0])) - Number(isLinkSummary(b.report.findings[0])) ||
    a.firstSeen - b.firstSeen ||
    a.rank - b.rank ||
    a.report.primary_fingerprint.localeCompare(b.report.primary_fingerprint));
}

async function ensureLabel(github, repo, name) {
  try {
    await github.rest.issues.getLabel({ ...repo, name });
  } catch (error) {
    if (error.status !== 404) throw error;
    const colors = { 'ci/failure': 'D93F0B', 'status/needs-attention': 'FBCA04', 'status/needs-approval': 'FBCA04' };
    let hash = 0;
    for (const char of name.toLowerCase()) hash = char.charCodeAt(0) + ((hash << 5) - hash);
    const color = colors[name] || (hash >>> 0).toString(16).slice(-6).padStart(6, '0').toUpperCase();
    await github.rest.issues.createLabel({ ...repo, name, color, description: `Auto-created by workflow status interface for ${name}` });
  }
}

async function upsertFindings({ github, repo, findings, dryRun = false }) {
  const issues = await github.paginate(github.rest.issues.listForRepo, { ...repo, state: 'all', per_page: 100 });
  const pending = [];
  const actions = [];
  const substantiveAvailable = findings.some(({ report }) =>
    !report.infra_only && !isLinkSummary(report.findings[0]));
  for (const { report, meta } of findings) {
    if (report.infra_only) continue;
    const matches = issues.filter((issue) => !issue.pull_request &&
      !(issue.body || '').includes('<!-- ci-build:type:chronic-error-report -->') &&
      issue.title !== '🔴 Chronic Build Failures — Error Report' &&
      (issue.body || '').includes(marker(report.primary_fingerprint)));
    const existing = matches.find((issue) => issue.state === 'open') || matches[0];
    if (!existing) {
      if (!substantiveAvailable || !isLinkSummary(report.findings[0])) pending.push({ report, meta });
      continue;
    }
    actions.push({ report, meta, existing });
  }
  if (pending.length) actions.push(pending[0]);
  const result = [];
  for (const { report, meta, existing } of actions) {
    if (existing && existing.state !== 'open') {
      result.push({ fingerprint: report.primary_fingerprint, operation: 'skipped-closed', issueNumber: existing.number });
      continue;
    }
    const title = `[CI][${report.primary_category}] ${meta.workflow}: ${report.findings[0].message.replace(/[\r\n]/g, ' ').slice(0, 90)}`;
    const body = `${renderMarkdown(report, meta)}\n\n---\nsource_workflow: ${meta.workflow}\nsource_run: ${meta.runId} (${meta.runUrl})\nsource_sha: ${meta.sha.slice(0, 7)}`;
    const labels = ['ci/failure', `ci/${report.primary_category}`];
    if (!existing) labels.push(report.copilot_ready ? 'status/needs-attention' : 'status/needs-approval');
    result.push({ fingerprint: report.primary_fingerprint, operation: existing ? 'updated' : 'created', issueNumber: existing?.number });
    if (dryRun) continue;
    for (const label of labels) await ensureLabel(github, repo, label);
    if (existing) {
      const currentLabels = new Set((existing.labels || []).map((label) => label.name));
      const missing = labels.filter((label) => !currentLabels.has(label));
      if (missing.length) await github.rest.issues.addLabels({ ...repo, issue_number: existing.number, labels: missing });
      await github.rest.issues.update({ ...repo, issue_number: existing.number, title, body });
    } else {
      await github.rest.issues.create({ ...repo, title, body, labels });
    }
  }
  return result;
}

async function run({ github, context, core, logDir, outMd, outJson, dryRun }) {
  const findings = collect(logDir, context.serverUrl, context.repo, core.warning);
  fs.writeFileSync(outJson, JSON.stringify(findings, null, 2));
  if (findings.length) fs.writeFileSync(outMd, renderMarkdown(findings[0].report, findings[0].meta));
  const actions = await upsertFindings({ github, repo: context.repo, findings, dryRun });
  core.setOutput('actionable', String(findings.length > 0));
  core.info(`${dryRun ? 'Would process' : 'Processed'} ${actions.length} fingerprint issue(s); at most one new issue per run.`);
}

module.exports = { collect, findChronicIssue, resolveChronicIssueForUpdate, upsertFindings, run };
