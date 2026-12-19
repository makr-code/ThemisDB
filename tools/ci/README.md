---
Author: "ThemisDB Contributors"
Created: "2026-02-21"
Last Updated: "2026-12-19"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

> **Build:** `cmake --preset linux-ninja-release && cmake --build --preset linux-ninja-release`

# CI/CD Tools

This directory contains tools and scripts for analyzing and managing GitHub Actions workflows.

## Available Tools

### Workflow inventory generation

Generate the complete local workflow inventory with:

```bash
python tools/ci/analyze_workflows.py
```

The generated `docs/ci-cd/workflows-inventory.md` includes triggers, jobs,
runners, timeout budgets, actions, permissions, and concurrency. The canonical
registry remains the governance source for purpose and ownership; generated
inventory and registry must agree on the local file count.

### CMake reuse audit

Generate the complete local workflow classification with:

```bash
python tools/ci/generate_cmake_reuse_audit.py
```

The output `.github/workflows/cmake-reuse-audit.csv` covers every local YAML
workflow and distinguishes canonical reusable consumers, direct CMake/CTest
execution, and non-CMake/exceptions. The test
`tools/tests/test_generate_cmake_reuse_audit.py` verifies full inventory
coverage and that focused RAG lanes use the reusable build engine.

### Workflow timeout policy

Check that every directly executing job has a bounded runtime:

```bash
python tools/ci/check_workflow_timeouts.py
```

Use `--fix` only in a reviewed remediation batch; the tool classifies
summary/status jobs, normal gates/maintenance, release operations, and
heavy build/security lanes into explicit 15/60/180/360-minute budgets without
changing existing timeouts.

### Remote workflow cutover

After a CI refactor reaches the repository default branch, compare GitHub's
active workflow records with the local tree:

```bash
python tools/ci/check_remote_workflow_cutover.py --fail-on-active
```

The command is read-only. It reports active `.github/workflows/*` records whose
files are absent locally; administrators can then disable exactly those paths
after reviewing the merge. Dynamic Copilot/Dependabot workflows are excluded.

### Actions cache metrics

Inspect cache size, per-ref consumption, largest entries, and entries older
than GitHub's seven-day unused-cache eviction window:

```bash
python tools/ci/report_ci_cache_metrics.py --output cache-metrics.json
```

Use `--fail-on-budget` for an explicit 10 GiB default repository budget gate.

### Workflow security policy

Enforce read-only workflow-level permissions, read-only cache behavior for
privileged release consumers, and release-package attestation:

```bash
python tools/ci/check_workflow_security_policy.py
```

### parse_build_errors.py

Parses compiler output from build logs and generates structured error reports.

**Features:**
- Parses GCC, Clang, and MSVC compiler output
- Extracts errors and warnings with file locations
- Categorizes errors by type (linking, syntax, missing files, etc.)
- Generates JSON and Markdown reports
- Used by the nightly build workflow for automated issue creation

**Usage:**
```bash
# Parse a build log
python3 tools/ci/parse_build_errors.py build.log --compiler gcc \
  --json error_summary.json \
  --markdown error_summary.md

# Supported compilers: gcc, clang, msvc
```

**Requirements:**
- Python 3.7 or higher
- No external dependencies

**Output:**
- JSON file with structured error data
- Markdown file with formatted error summary
- Exit code 1 if errors found, 0 otherwise

**Error Categories:**
- `linking` - Undefined references, unresolved externals
- `syntax` - Syntax errors, missing semicolons
- `missing_file` - Missing headers or files
- `ambiguity` - Ambiguous calls, overload resolution
- `deprecated` - Deprecated features
- `other` - All other errors

See [Nightly Build documentation](../../docs/ci/NIGHTLY_BUILD.md) for more details.

## Installation

```bash
# Install dependencies
pip install -r requirements.txt

# Or install globally
pip install PyYAML>=6.0.1
```

## Development

### Adding a Workflow Inventory Generator

When implementing the replacement workflow inventory generator:

1. Parse workflow events, jobs, permissions, concurrency, and local call edges.
2. Detect missing local script/action/workflow references.
3. Keep local YAML facts separate from GitHub API runtime facts.
4. Generate a registry diff instead of overwriting canonical prose without review.

### Running Checks

```bash
python tools/ci/check_workflow_boundaries.py --all
python tools/ci/check_workflow_fail_open.py
```

Use the canonical workflow registry and optimization contract for inventory
review until a replacement generator is implemented and tested.

## Future Enhancements

Potential improvements for the tools:

- [ ] Add validation for workflow syntax
- [ ] Generate workflow dependency graphs
- [ ] Compare workflows for duplication detection
- [ ] Suggest consolidation opportunities automatically
- [ ] Generate workflow templates
- [ ] Integration with GitHub API for runtime metrics
- [ ] HTML report generation
- [ ] CI/CD cost estimation

## Contributing

When contributing to the CI/CD tools:

1. Maintain Python 3.7+ compatibility
2. Keep external dependencies minimal
3. Document new features in this README
4. Update requirements.txt if adding dependencies
5. Follow PEP 8 style guidelines

## Support

For questions or issues with these tools:

1. Check the [CI/CD documentation](../../docs/ci-cd/)
2. Review the [consolidation plan](../../docs/ci-cd/consolidation-plan.md)
3. Open an issue with details about the problem

---

*Last updated: 2026-02-10*
