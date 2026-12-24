from __future__ import annotations

import unittest
from pathlib import Path

import yaml


ROOT = Path(__file__).resolve().parents[1]
WORKFLOWS = ROOT / ".github" / "workflows"


def workflow_events(name: str) -> set[str]:
    data = yaml.load(
        (WORKFLOWS / name).read_text(encoding="utf-8"),
        Loader=yaml.BaseLoader,
    )
    events = data.get("on") or data.get(True)
    return set(events)


class WorkflowTriggerOptimizationTests(unittest.TestCase):
    def test_validation_lanes_do_not_repeat_on_push_and_pull_request(self) -> None:
        workflows = (
            "benchmark-gate.yml",
            "build-ollama-router.yml",
            "copilot-setup-steps.yml",
            "gate-distributed-knowledge.yml",
            "gate-pr-core.yml",
            "gate-pr-doc-metadata.yml",
            "gate-wave-closure.yml",
        )
        for name in workflows:
            with self.subTest(workflow=name):
                events = workflow_events(name)
                self.assertIn("pull_request", events)
                self.assertNotIn("push", events)

    def test_housekeeping_separates_safe_pr_target_reads_from_post_merge_writes(self) -> None:
        events = workflow_events("maintenance-housekeeping.yml")
        self.assertEqual(events, {"schedule", "workflow_dispatch"})
        self.assertIn(
            "schedule",
            workflow_events("maintenance-labels-canonical.yml"),
        )
        self.assertIn(
            "schedule",
            workflow_events("maintenance-milestones-canonical.yml"),
        )


if __name__ == "__main__":
    unittest.main()
