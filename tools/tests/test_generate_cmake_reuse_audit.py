from __future__ import annotations

import csv
from pathlib import Path

from tools.ci.generate_cmake_reuse_audit import generate_audit


ROOT = Path(__file__).resolve().parents[2]


def test_cmake_reuse_audit_covers_every_local_workflow(tmp_path: Path) -> None:
    workflows = ROOT / ".github" / "workflows"
    output = tmp_path / "cmake-reuse-audit.csv"

    count = generate_audit(workflows, output)
    with output.open(encoding="utf-8") as stream:
        rows = list(csv.DictReader(stream))

    assert count == len(list(workflows.glob("*.yml")))
    assert len(rows) == count
    assert {row["workflow"] for row in rows} == {
        path.name for path in workflows.glob("*.yml")
    }
    by_name = {row["workflow"]: row for row in rows}
    for name in ("gate-pr-rag-security.yml", "gate-pr-rag-version.yml"):
        assert by_name[name]["uses_reusable_cmake_build"] == "yes"
        assert by_name[name]["classification"] == "uses reusable-cmake-build.yml"
