export function evaluateBoard(value) {
  const record = (v, keys, required) => {
    if (!v || typeof v !== 'object' || Array.isArray(v) ||
        Object.keys(v).some(k => !keys.includes(k)) ||
        required.some(k => !Object.hasOwn(v, k))) {
      throw new Error('Invalid board shape.');
    }
  };
  record(value, ['selection', 'evidence'], ['selection', 'evidence']);
  record(value.selection, ['issue', 'pullRequest'], []);
  const selection = {};
  for (const key of ['issue', 'pullRequest']) {
    if (Object.hasOwn(value.selection, key)) {
      const number = value.selection[key];
      if (!Number.isSafeInteger(number) || number < 1 || number > 2147483647) {
        throw new Error('Issue and PR numbers must be positive bounded integers.');
      }
      selection[key] = number;
    }
  }
  if (!Object.keys(selection).length) throw new Error('Select an issue or pull request.');
  if (!Array.isArray(value.evidence) || value.evidence.length > 20) {
    throw new Error('Evidence must be an array of at most 20 observations.');
  }
  const evidence = value.evidence.map(item => {
    record(item, ['kind', 'source', 'status'], ['kind', 'source', 'status']);
    if (!['issue', 'pull_request', 'link', 'files', 'commits', 'codeql'].includes(item.kind) ||
        !['github', 'devdb_snapshot', 'codeql_snapshot', 'manual_review'].includes(item.source) ||
        !['present', 'missing', 'unknown', 'truncated'].includes(item.status)) {
      throw new Error('Invalid observation value.');
    }
    return { kind: item.kind, source: item.source, status: item.status };
  });
  const expected = [
    ...(selection.issue ? ['issue'] : []),
    ...(selection.pullRequest ? ['pull_request', 'files', 'commits'] : []),
    ...(selection.issue && selection.pullRequest ? ['link'] : [])
  ];
  const gaps = expected.filter(kind => !evidence.some(item => item.kind === kind && item.status === 'present'));
  return {
    input: { selection, evidence },
    summary: {
      missingPresentEvidenceFor: gaps,
      incompleteObservations: evidence.filter(item => item.status !== 'present').length,
      notice: 'Caller-supplied observations are unverified. Missing evidence is not proof of absence. Repository identity, freshness and completeness are not verified.'
    }
  };
}
