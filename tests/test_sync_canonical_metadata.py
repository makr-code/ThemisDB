from __future__ import annotations

import importlib.util
import json
from pathlib import Path
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location(
    "sync_canonical_metadata",
    ROOT / "scripts" / "ci" / "sync_canonical_metadata.py",
)
sync = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(sync)


def test_label_sync_reports_non_canonical_without_deleting(tmp_path: Path) -> None:
    with patch.object(
        sync,
        "_run",
        return_value=[
            {"name": "canonical", "color": "BFD4F2", "description": "known"},
            {"name": "legacy", "color": "000000", "description": "unknown"},
        ],
    ), patch("subprocess.run") as run:
        result = sync._labels(
            [{"name": "canonical", "color": "BFD4F2", "description": "known"}],
            repo="owner/repo",
            repo_root=tmp_path,
            apply=True,
        )

    assert result["unknown"] == ["legacy"]
    assert result["changed"] == []
    run.assert_not_called()


def test_label_sync_updates_with_edit_command(tmp_path: Path) -> None:
    with patch.object(
        sync,
        "_run",
        return_value=[
            {"name": "canonical", "color": "111111", "description": "old"},
        ],
    ), patch("subprocess.run") as run:
        sync._labels(
            [{"name": "canonical", "color": "222222", "description": "new"}],
            repo="owner/repo",
            repo_root=tmp_path,
            apply=True,
        )

    assert run.call_args.args[0][2] == "edit"


def test_assignment_preserves_existing_and_uses_only_trusted_labels(tmp_path: Path) -> None:
    issues = [
        {
            "number": 1,
            "labels": [{"name": "priority:critical"}],
            "milestone": {"title": "Human choice"},
        },
        {
            "number": 2,
            "labels": [{"name": "ci/failure"}],
            "milestone": None,
        },
        {
            "number": 3,
            "labels": [{"name": "unknown-label"}],
            "milestone": None,
        },
    ]
    milestones = [[{"title": "HOTPATCH", "number": 1}, {"title": "CI-RECOVERY", "number": 2}, {"title": "Backlog", "number": 3}]]
    config = {
        "settings": {"default_milestone": "Backlog"},
        "assignment_rules": [
            {"labels_any": ["priority:critical"], "milestone": "HOTPATCH"},
            {"labels_any": ["ci/failure"], "milestone": "CI-RECOVERY"},
        ],
    }
    with patch.object(sync, "_run", side_effect=[issues, milestones]), patch(
        "subprocess.run"
    ) as run:
        result = sync._assign_milestones(
            config,
            repo="owner/repo",
            repo_root=tmp_path,
            apply=True,
            limit=100,
        )

    assert result["updates"] == [
        {"issue": 2, "milestone": "CI-RECOVERY"},
        {"issue": 3, "milestone": "Backlog"},
    ]
    assert run.call_count == 2


def test_label_alias_migration_preserves_non_alias_labels(tmp_path: Path) -> None:
    issues = [
        {
            "number": 1,
            "state": "open",
            "labels": [
                {"name": "priority:P1"},
                {"name": "status:in_progress"},
                {"name": "human-label"},
            ],
        }
    ]
    pulls = [
        {
            "number": 2,
            "state": "closed",
            "labels": [{"name": "pr/copilot"}, {"name": "copilot-pr"}],
        }
    ]
    with patch.object(sync, "_run", side_effect=[issues, pulls]), patch(
        "subprocess.run"
    ) as run:
        result = sync._migrate_label_aliases(
            {
                "priority:P1": "priority:high",
                "status:in_progress": "status:in-progress",
                "copilot-pr": "pr/copilot",
            },
            repo="owner/repo",
            repo_root=tmp_path,
            apply=True,
            limit=100,
        )

    assert result["migration_count"] == 2
    assert result["migrations"][0]["replace"] == {
        "priority:P1": "priority:high",
        "status:in_progress": "status:in-progress",
    }
    assert run.call_count == 2
    first_command = run.call_args_list[0].args[0]
    assert "--add-label" in first_command
    assert "--remove-label" in first_command
    assert "human-label" not in first_command


def test_alias_pruning_requires_zero_usage(tmp_path: Path) -> None:
    with patch.object(
        sync,
        "_run",
        side_effect=[
            [{"name": "old-empty"}, {"name": "old-used"}, {"name": "new"}],
            [],
            [{"number": 1}],
        ],
    ), patch("subprocess.run") as run:
        result = sync._prune_label_aliases(
            {"old-empty": "new", "old-used": "new"},
            repo="owner/repo",
            repo_root=tmp_path,
            apply=True,
        )

    assert result["delete_candidates"] == ["old-empty"]
    assert result["blocked"] == [{"label": "old-used", "remaining_items": True}]
    run.assert_called_once()
    assert run.call_args.args[0][2] == "delete"
