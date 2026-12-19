from __future__ import annotations

from pathlib import Path

from tools.ci.analyze_workflows import WorkflowAnalyzer


ROOT = Path(__file__).resolve().parents[2]


def test_generated_workflow_inventory_covers_local_files(tmp_path: Path) -> None:
    analyzer = WorkflowAnalyzer(ROOT)
    workflows = analyzer.analyze_all()
    output = tmp_path / "workflows-inventory.md"
    analyzer.generate_inventory_markdown(output)

    text = output.read_text(encoding="utf-8")
    local_files = sorted((ROOT / ".github" / "workflows").glob("*.yml"))
    assert len(workflows) == len(local_files)
    assert f"**Total Workflows:** {len(local_files)}" in text
    for path in local_files:
        assert f"### {path.name}" in text
    assert "AI_Used: true" in text
    assert "Timeout:" in text
