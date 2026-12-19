from __future__ import annotations

from tools.ci.check_remote_workflow_cutover import remote_only_active


def test_remote_cutover_ignores_dynamic_and_local_active_workflows() -> None:
    remote = [
        {"id": 1, "path": ".github/workflows/current.yml", "state": "active"},
        {"id": 2, "path": ".github/workflows/retired.yml", "state": "active"},
        {"id": 3, "path": ".github/workflows/already-disabled.yml", "state": "disabled_manually"},
        {"id": 4, "path": "dynamic/copilot/reviewer", "state": "active"},
    ]

    assert remote_only_active({"current.yml"}, remote) == [
        {"id": 2, "path": ".github/workflows/retired.yml", "state": "active"}
    ]
