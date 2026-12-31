from __future__ import annotations

from collections import defaultdict
from pathlib import Path

import yaml


ROOT = Path(__file__).resolve().parents[1]
WORKFLOWS = ROOT / ".github" / "workflows"


def scheduled_workflows() -> dict[str, list[tuple[str, Path]]]:
    schedules: dict[str, list[tuple[str, Path]]] = defaultdict(list)
    for path in sorted(WORKFLOWS.glob("*.yml")):
        document = yaml.load(path.read_text(encoding="utf-8"), Loader=yaml.BaseLoader) or {}
        events = document.get("on") or {}
        for entry in events.get("schedule") or []:
            cron = entry.get("cron") if isinstance(entry, dict) else None
            if cron:
                schedules[cron].append((document.get("name", path.name), path))
    return schedules


def test_scheduled_workflows_do_not_share_exact_cron_slots() -> None:
    collisions = {
        cron: paths
        for cron, paths in scheduled_workflows().items()
        if len(paths) > 1
    }
    assert not collisions


def test_scheduled_workflows_avoid_top_of_hour_starts() -> None:
    minute_zero = []
    for cron, workflows in scheduled_workflows().items():
        if cron.split()[0] == "0":
            minute_zero.extend(f"{workflow.name}:{cron}" for _, workflow in workflows)
    assert minute_zero == []


def test_wiki_owner_approval_replaces_issue_gate() -> None:
    workflow_dir = WORKFLOWS
    assert not (workflow_dir / "wiki-pr-gate.yml").exists()
    assert not (workflow_dir / "wiki-publish-from-issue.yml").exists()
    workflow = yaml.load(
        (workflow_dir / "publish-wiki.yml").read_text(encoding="utf-8"),
        Loader=yaml.BaseLoader,
    )
    assert "workflow_dispatch" in workflow["on"]
    assert "schedule" in workflow["on"]
    assert workflow["on"]["workflow_run"]["workflows"] == [
        "Maintenance: Docs",
        "Maintenance: AI Working Cleanup - LLM Wiki",
    ]
    assert workflow["jobs"]["publish-wiki"]["environment"] == {"name": "wiki-production"}


def test_every_workflow_has_a_concurrency_contract() -> None:
    missing = []
    for path in sorted(WORKFLOWS.glob("*.yml")):
        workflow = yaml.load(path.read_text(encoding="utf-8"), Loader=yaml.BaseLoader) or {}
        if "concurrency" not in workflow:
            missing.append(path.name)
    assert missing == []


def test_housekeeping_uses_one_schedule_for_all_weekly_jobs() -> None:
    workflow = yaml.load(
        (WORKFLOWS / "maintenance-housekeeping.yml").read_text(encoding="utf-8"),
        Loader=yaml.BaseLoader,
    )
    assert workflow["on"]["schedule"] == [{"cron": "5 5 * * 1"}]
    for job_name in ("sync-labels", "sync-milestones", "recommend-closures"):
        assert "github.event_name == 'schedule'" in workflow["jobs"][job_name]["if"]


def test_multi_schedule_security_and_governance_jobs_are_event_routed() -> None:
    security = yaml.load(
        (WORKFLOWS / "security-consolidated.yml").read_text(encoding="utf-8"),
        Loader=yaml.BaseLoader,
    )
    assert "21 11 * * 1" in security["jobs"]["trivy"]["if"]
    assert "21 11 * * 1" in security["jobs"]["gitleaks"]["if"]
    assert "5 13 * * 0" in security["jobs"]["kubesec"]["if"]

    governance = yaml.load(
        (WORKFLOWS / "compliance-governance-gates.yml").read_text(encoding="utf-8"),
        Loader=yaml.BaseLoader,
    )
    assert "30 3 * * *" in governance["jobs"]["maturity-verification"]["if"]
    assert "30 3 * * *" in governance["jobs"]["waiver-expiration-check"]["if"]
    assert "5 8 * * MON" in governance["jobs"]["gate-audit-summary"]["if"]
    assert "5 8 1 1,4,7,10 *" in governance["jobs"]["branch-protection-drift"]["if"]
