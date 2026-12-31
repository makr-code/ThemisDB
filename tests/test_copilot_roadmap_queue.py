from __future__ import annotations

import importlib.util
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location(
    "copilot_roadmap_queue",
    ROOT / "scripts" / "copilot_roadmap_queue.py",
)
queue = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = queue
SPEC.loader.exec_module(queue)

CONTRACT_BODY = """\
## Copilot Task Summary

- Objective: resolve the linked task
- Research: inspected repository evidence
- Plan: derive and execute the smallest change
- TODOs: [x] inspect, [x] implement, [x] verify
- Execution: TODOs completed
- Scope: listed module files
- Acceptance: task checkboxes complete
- Validation: focused tests passed
- Risks: human review required
Fixes #1
"""


def issue(number: int, **kwargs):
    result = {
        "number": number,
        "title": f"Issue {number}",
        "body": "Developer diary source key: diary:test",
        "author": {"login": "github-actions[bot]"},
        "authorAssociation": "CONTRIBUTOR",
        "labels": [{"name": queue.QUEUE_LABEL}],
        "assignees": [],
        "createdAt": f"2026-01-{number:02d}T00:00:00Z",
        "state": "OPEN",
        "url": f"https://example.test/issues/{number}",
    }
    result.update(kwargs)
    return result


class CopilotRoadmapQueueTests(unittest.TestCase):
    def setUp(self):
        self.temp_dir = tempfile.TemporaryDirectory()
        self.root = Path(self.temp_dir.name)
        self.pull_files_patcher = patch.object(
            queue,
            "_pull_request_files",
            return_value=[
                ".github/workflows/example.yml",
                "docs/example.md",
                "tests/example.py",
            ],
        )
        self.pull_files_patcher.start()
        self.comment_contract_patcher = patch.object(
            queue,
            "_copilot_comment_contract",
            return_value=None,
        )
        self.comment_contract_patcher.start()
        self.pull_comments_patcher = patch.object(
            queue,
            "_pull_request_comments",
            return_value=[],
        )
        self.pull_comments_patcher.start()

    def tearDown(self):
        self.pull_comments_patcher.stop()
        self.comment_contract_patcher.stop()
        self.pull_files_patcher.stop()
        self.temp_dir.cleanup()

    def test_dispatches_oldest_candidate_only(self):
        queued = [issue(2), issue(1)]
        with (
            patch.object(queue, "_list_queue", return_value=queued),
            patch.object(queue, "_create_copilot_task", return_value="task:1") as create,
            patch.object(queue, "_api"),
            patch.object(queue, "_linked_pull_requests", return_value=[]),
        ):
            result = queue.process_queue(self.root, "owner/repo", apply=True)

        self.assertEqual(result["action"], "assign")
        self.assertEqual(result["issue"], 1)
        create.assert_called_once_with(self.root, "owner/repo", queued[1])

    def test_dispatches_highest_priority_then_oldest_candidate(self):
        low = issue(
            1,
            labels=[{"name": queue.QUEUE_LABEL}, {"name": "priority:low"}],
        )
        critical = issue(
            2,
            labels=[{"name": queue.QUEUE_LABEL}, {"name": "priority:critical"}],
        )
        with (
            patch.object(queue, "_list_queue", return_value=[low, critical]),
            patch.object(queue, "_create_copilot_task", return_value="task:2") as create,
            patch.object(queue, "_api"),
            patch.object(queue, "_linked_pull_requests", return_value=[]),
        ):
            result = queue.process_queue(self.root, "owner/repo", apply=True)

        self.assertEqual(result["issue"], 2)
        create.assert_called_once_with(self.root, "owner/repo", critical)

    def test_copilot_task_prompt_carries_issue_contract_and_link(self):
        queued = issue(7, title="Fix queue dispatch")
        with (
            patch.dict(
                queue.os.environ,
                {
                    "COPILOT_OAUTH_TOKEN": "oauth-token",
                    "GITHUB_ACTIONS": "true",
                    "GH_CONFIG_DIR": "/tmp/gh-copilot-oauth",
                    "GH_TOKEN": "actions-token",
                },
            ),
            patch.object(queue, "_run", return_value="https://example.test/task/7") as run,
        ):
            output = queue._create_copilot_task(
                self.root,
                "owner/repo",
                queued,
            )

        self.assertEqual(output, "https://example.test/task/7")
        self.assertEqual(
            run.call_args.args[1],
            [
                "agent-task",
                "create",
                "-F",
                "-",
                "--repo",
                "owner/repo",
                "--base",
                "develop",
                "--custom-agent",
                queue.ROADMAP_COPILOT_AGENT,
            ],
        )
        self.assertIn("Fixes #7", run.call_args.kwargs["stdin"])
        self.assertIn(queued["url"], run.call_args.kwargs["stdin"])
        self.assertIn("Copilot Task Summary", run.call_args.kwargs["stdin"])
        self.assertIn("EXECUTION POLICY ONLY — NOT A DELIVERABLE", run.call_args.kwargs["stdin"])
        self.assertIn(
            "choose the smallest repository-consistent",
            run.call_args.kwargs["stdin"],
        )
        self.assertIn("Do not ask for approval", run.call_args.kwargs["stdin"])
        self.assertIn("- Objective: <one sentence", run.call_args.kwargs["stdin"])
        self.assertIn("- Validation: <exact build/test commands and outcomes>", run.call_args.kwargs["stdin"])
        self.assertIn(
            "Do not report the task as complete while Research, Plan, TODO",
            run.call_args.kwargs["stdin"],
        )
        self.assertLess(
            run.call_args.kwargs["stdin"].index("PRIMARY TASK — COMPLETE ISSUE"),
            run.call_args.kwargs["stdin"].index("EXECUTION POLICY ONLY"),
        )
        self.assertNotIn(
            "PRIMARY TASK — COMPLETE ISSUE #7: Fix queue dispatch\n\nEXECUTION POLICY",
            run.call_args.kwargs["stdin"],
        )
        self.assertIn("DERIVED WORK ORDER", run.call_args.kwargs["stdin"])
        self.assertIn("Research → Plan → TODO → Execute → Verify:", run.call_args.kwargs["stdin"])
        self.assertIn("Research the exact source", run.call_args.kwargs["stdin"])
        self.assertIn("Execute the TODOs without pausing", run.call_args.kwargs["stdin"])
        self.assertNotIn("GH_TOKEN", run.call_args.kwargs["env"])
        self.assertEqual(
            run.call_args.kwargs["env"]["GH_CONFIG_DIR"],
            "/tmp/gh-copilot-oauth",
        )

    def test_actions_dispatch_fails_explicitly_without_oauth_token(self):
        with (
            patch.dict(
                queue.os.environ,
                {"GITHUB_ACTIONS": "true", "GH_TOKEN": "actions-token"},
            ),
            patch.object(queue, "_run") as run,
        ):
            with self.assertRaisesRegex(
                RuntimeError,
                "COPILOT_OAUTH_TOKEN is required",
            ):
                queue._create_copilot_task(
                    self.root,
                    "owner/repo",
                    issue(7),
                )
        run.assert_not_called()

    def test_actions_dispatch_requires_oauth_config_directory(self):
        with (
            patch.dict(
                queue.os.environ,
                {
                    "GITHUB_ACTIONS": "true",
                    "GH_TOKEN": "actions-token",
                    "COPILOT_OAUTH_TOKEN": "oauth-token",
                },
                clear=True,
            ),
            patch.object(queue, "_run") as run,
        ):
            with self.assertRaisesRegex(RuntimeError, "GH_CONFIG_DIR is required"):
                queue._create_copilot_task(
                    self.root,
                    "owner/repo",
                    issue(7),
                )
        run.assert_not_called()

    def test_recovers_existing_copilot_pr_before_dispatching_new_task(self):
        queued = issue(7)
        pull = {
            "number": 70,
            "state": "open",
            "body": "Fixes #7",
            "head": {"ref": "copilot/fix-issue-7"},
        }
        with (
            patch.object(queue, "_list_queue", return_value=[queued]),
            patch.object(queue, "_linked_pull_requests", return_value=[70]),
            patch.object(queue, "_pull_request", return_value=pull),
            patch.object(queue, "_replace_labels") as replace_labels,
            patch.object(queue, "_create_copilot_task") as create_task,
        ):
            result = queue.process_queue(self.root, "owner/repo", apply=True)

        self.assertEqual(result["action"], "recovered_active_task")
        self.assertEqual(result["pull_request"], 70)
        replace_labels.assert_called_once_with(
            self.root,
            "owner/repo",
            queued,
            {queue.DELEGATED_LABEL, queue.WORKING_LABEL},
            {
                queue.NEEDS_REVIEW_LABEL,
                queue.READY_TO_MERGE_LABEL,
                queue.NEEDS_HUMAN_LABEL,
            },
        )
        create_task.assert_not_called()

    def test_work_order_extracts_issue_acceptance_and_validation(self):
        queued = issue(
            7,
            body="""\
Developer diary source key: diary:test
- Objective: verify retry exhaustion
- Scope: tests/acceleration/regression.cpp

## Validation
- Run the smallest focused build and test target.
- Record exact build/test commands and results.

## Acceptance criteria
- [ ] Resolve: verify retry exhaustion
""",
        )

        work_order = queue._work_order(queued)

        self.assertIn("Objective: verify retry exhaustion", work_order)
        self.assertIn("Scope: tests/acceleration/regression.cpp", work_order)
        self.assertIn("1. verify retry exhaustion", work_order)
        self.assertIn("Run the smallest focused build and test target.", work_order)

    def test_work_order_uses_refined_issue_sections(self):
        queued = issue(
            7,
            body="""\
## Task Packet
- Objective: prove retry exhaustion
- Scope: tests/acceleration/regression.cpp

## Non-goals
- No production retry policy change.

## External blockers
- Representative timeout hardware is not available.

## Validation
- Run the focused retry exhaustion CTest.
- Record the exact commit and result.

## Acceptance criteria
- [ ] A retry cap prevents an extra attempt.
- [ ] The final timeout error is preserved.
""",
        )

        work_order = queue._work_order(queued)

        self.assertIn("1. A retry cap prevents an extra attempt.", work_order)
        self.assertIn("2. The final timeout error is preserved.", work_order)
        self.assertIn("Run the focused retry exhaustion CTest.", work_order)
        self.assertIn("Representative timeout hardware is not available.", work_order)
        self.assertIn("No production retry policy change.", work_order)

    def test_copilot_comment_with_inline_summary_is_recoverable(self):
        body = (
            "**Objective:** verify retry outcomes. "
            "**Research:** inspected implementation and tests. "
            "**Plan:** add one focused regression. "
            "**TODOs:** inspect, implement, verify. "
            "**Execution:** all TODOs completed. "
            "**Scope:** one test file. "
            "**Acceptance:** test added. "
            "**Validation:** 7/7 passed. "
            "**Risks:** none."
        )

        summary = queue._summary_from_text(body)

        self.assertIsNotNone(summary)
        self.assertIn("- Objective: verify retry outcomes.", summary)
        self.assertIn("- Validation: 7/7 passed.", summary)
        self.assertIn("- Risks: none.", summary)

    def test_copilot_comment_with_phase_headings_is_recoverable(self):
        body = """\
## Research
- inspected implementation and tests

## Plan
Reuse the existing dispatcher.

## TODO
- [x] add focused cases
- [x] record evidence

## Execution
- completed the focused tests

## Copilot Task Summary
- **Objective:** verify retry outcomes.
- **Scope:** one test file.
- **Acceptance:** complete.
- **Validation:** 7/7 passed.
- **Risks:** none.
"""

        summary = queue._summary_from_text(body)

        self.assertIsNotNone(summary)
        self.assertIn("- Research:", summary)
        self.assertIn("- Plan: Reuse the existing dispatcher.", summary)
        self.assertIn("- TODOs:", summary)
        self.assertIn("- Execution:", summary)

    def test_only_canonical_copilot_comments_supply_contract(self):
        self.comment_contract_patcher.stop()
        summary = (
            "## Copilot Task Summary\n\n"
            "- Objective: done\n"
            "- Research: inspected\n"
            "- Plan: one change\n"
            "- TODOs: [x] inspect, [x] implement, [x] verify\n"
            "- Execution: complete\n"
            "- Scope: one file\n"
            "- Acceptance: complete\n"
            "- Validation: passed\n"
            "- Risks: none"
        )
        comments = [
            {"user": {"login": "copilot-contributor"}, "body": summary},
        ]
        with patch.object(queue, "_pull_request_comments", return_value=comments):
            self.assertIsNone(queue._copilot_comment_contract(self.root, "owner/repo", 9))

        comments[0]["user"]["login"] = "copilot-swe-agent"
        with patch.object(queue, "_pull_request_comments", return_value=comments):
            self.assertEqual(
                queue._copilot_comment_contract(self.root, "owner/repo", 9),
                summary,
            )

    def test_failed_task_creation_does_not_mark_issue_delegated(self):
        queued = issue(7)
        with (
            patch.object(queue, "_list_queue", return_value=[queued]),
            patch.object(
                queue,
                "_create_copilot_task",
                side_effect=RuntimeError("Copilot task creation failed"),
            ),
            patch.object(queue, "_linked_pull_requests", return_value=[]),
            patch.object(
                queue,
                "_checks",
                return_value=[
                    {
                        "name": workflow,
                        "workflow": workflow,
                        "bucket": "pass",
                    }
                    for workflow in sorted(queue.REQUIRED_REVIEW_WORKFLOWS)
                ],
            ),
            patch.object(queue, "_replace_labels") as replace,
        ):
            with self.assertRaisesRegex(RuntimeError, "task creation failed"):
                queue.process_queue(self.root, "owner/repo", apply=True)

        replace.assert_not_called()

    def test_multiple_active_issues_fail_closed(self):
        delegated = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        assigned = issue(2, assignees=[{"login": "Copilot"}])
        with patch.object(queue, "_list_queue", return_value=[delegated, assigned]):
            with self.assertRaisesRegex(RuntimeError, "multiple delegated issues"):
                queue.process_queue(self.root, "owner/repo")

    def test_multiple_active_reconciles_closed_merged_issues_without_dispatch(self):
        labels = [{"name": queue.QUEUE_LABEL}, {"name": queue.DELEGATED_LABEL},
                  {"name": queue.WORKING_LABEL}]
        active = issue(1, labels=labels)
        closed = [issue(2, state="CLOSED", labels=labels),
                  issue(3, state="CLOSED", labels=labels)]
        for apply in (False, True):
            with (
                self.subTest(apply=apply),
                patch.object(queue, "_list_queue", return_value=[active, *closed]),
                patch.object(queue, "_linked_pull_requests", side_effect=lambda _root, _repo, number: [number + 10]),
                patch.object(queue, "_pull_request", side_effect=lambda _root, _repo, number: {
                    "state": "closed", "merged": True, "body": f"Fixes #{number - 10}"
                }),
                patch.object(queue, "_replace_labels") as replace,
                patch.object(queue, "_dispatch") as dispatch,
            ):
                result = queue.process_queue(self.root, "owner/repo", apply=apply)

            self.assertEqual(result["action"], "reconciled_closed_issues" if apply else "would_reconcile_closed_issues")
            self.assertEqual(result["issues"], [2, 3])
            self.assertEqual(replace.call_count, 2 if apply else 0)
            if apply:
                for call, closed_issue in zip(replace.call_args_list, closed):
                    self.assertEqual(call.args[2], closed_issue)
                    self.assertEqual(call.args[3], {"status:ready"})
                    self.assertEqual(call.args[4], {queue.QUEUE_LABEL, queue.DELEGATED_LABEL, queue.WORKING_LABEL})
            dispatch.assert_not_called()

    def test_multiple_active_closed_issue_with_open_linked_pr_fails_closed(self):
        labels = [{"name": queue.QUEUE_LABEL}, {"name": queue.DELEGATED_LABEL}]
        active = issue(1, labels=labels)
        closed = issue(2, state="CLOSED", labels=labels)
        with (
            patch.object(queue, "_list_queue", return_value=[active, closed]),
            patch.object(queue, "_linked_pull_requests", return_value=[9, 10]),
            patch.object(queue, "_pull_request", side_effect=[
                {"state": "closed", "merged": True, "body": "Fixes #2"},
                {"state": "open", "merged": False, "body": "Fixes #2"},
            ]),
            patch.object(queue, "_replace_labels") as replace,
            patch.object(queue, "_dispatch") as dispatch,
        ):
            with self.assertRaisesRegex(RuntimeError, "multiple delegated issues"):
                queue.process_queue(self.root, "owner/repo", apply=True)
        replace.assert_not_called()
        dispatch.assert_not_called()

    def test_multiple_active_closed_issue_requires_linked_merged_pr(self):
        labels = [{"name": queue.QUEUE_LABEL}, {"name": queue.DELEGATED_LABEL}]
        active = issue(1, labels=labels)
        closed = issue(2, state="CLOSED", labels=labels)
        for pull in (
            {"state": "closed", "merged": False, "body": "Fixes #2"},
            {"state": "closed", "merged": True, "body": "Related to #2"},
        ):
            with (
                self.subTest(pull=pull),
                patch.object(queue, "_list_queue", return_value=[active, closed]),
                patch.object(queue, "_linked_pull_requests", return_value=[9]),
                patch.object(queue, "_pull_request", return_value=pull),
                patch.object(queue, "_replace_labels") as replace,
            ):
                with self.assertRaisesRegex(RuntimeError, "multiple delegated issues"):
                    queue.process_queue(self.root, "owner/repo", apply=True)
                replace.assert_not_called()

    def test_non_closing_mention_does_not_release_slot(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(
                queue,
                "_pull_request",
                return_value={
                    "state": "closed",
                    "merged": True,
                    "body": "Related to #1",
                },
            ),
        ):
            result = queue.process_queue(self.root, "owner/repo")

        self.assertEqual(result["action"], "waiting_for_copilot_pr")
        self.assertEqual(result["issue"], 1)

    def test_canonical_copilot_pr_is_linked_when_prompt_is_truncated(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9, 10]),
            patch.object(
                queue,
                "_pull_request",
                side_effect=[
                    {
                        "state": "open",
                        "draft": True,
                        "head": {"ref": "copilot/primary-task"},
                        "body": (
                            "PRIMARY TASK — COMPLETE ISSUE #1: focused task\n"
                            "Source issue: https://github.com/makr-code/ThemisDB/issues/1\n"
                            "<!-- truncated -->"
                        ),
                        "mergeable_state": "clean",
                    },
                    {
                        "state": "open",
                        "draft": True,
                        "head": {"ref": "ci/unrelated"},
                        "body": "Related active issue #1 while fixing CI.",
                        "mergeable_state": "clean",
                    },
                ],
            ),
            patch.object(queue, "_copilot_comment_contract", return_value=None),
            patch.object(queue, "_request_pr_work_order", return_value=False),
        ):
            result = queue.process_queue(self.root, "owner/repo")

        self.assertEqual(result["action"], "waiting_for_pr_contract")
        self.assertEqual(result["pull_request"], 9)

    def test_unrelated_copilot_queue_items_are_ignored(self):
        unrelated = issue(
            8,
            body="<!-- agentic-developer-doc-refresh:weekly -->",
        )
        with patch.object(queue, "_json", return_value=[unrelated]):
            queued = queue._list_queue(self.root, "owner/repo")

        self.assertEqual(queued, [])

    def test_untrusted_author_cannot_enter_queue(self):
        untrusted = issue(
            8,
            author={"login": "external-user"},
            authorAssociation="CONTRIBUTOR",
        )
        with patch.object(queue, "_json", return_value=[untrusted]):
            with self.assertRaisesRegex(
                RuntimeError,
                r"Untrusted issues carry queue/roadmap-copilot: #8 by external-user",
            ):
                queue._list_queue(self.root, "owner/repo")

    def test_queue_inventory_requests_only_supported_author_fields(self):
        with patch.object(queue, "_json", return_value=[]) as json_call:
            self.assertEqual(queue._list_queue(self.root, "owner/repo"), [])

        fields = json_call.call_args_list[0].args[1][-1].split(",")
        self.assertIn("author", fields)
        self.assertIn("state", fields)
        self.assertNotIn("authorAssociation", fields)
        self.assertEqual(
            [
                call.args[1][call.args[1].index("--state") + 1]
                for call in json_call.call_args_list
            ],
            ["open", "closed", "closed", "closed"],
        )
        self.assertEqual(
            [
                call.args[1][call.args[1].index("--limit") + 1]
                for call in json_call.call_args_list
            ],
            [str(queue.MAX_QUEUE_ISSUES + 1), "2", "2", "2"],
        )

    def test_closed_nondelegated_queue_items_are_not_loaded(self):
        open_issue = issue(1)
        closed_plain = issue(2, state="CLOSED")
        closed_active = issue(
            3,
            state="CLOSED",
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        with patch.object(
            queue,
            "_json",
            side_effect=[[open_issue], [closed_active], [], []],
        ):
            result = queue._list_queue(self.root, "owner/repo")

        self.assertEqual({item["number"] for item in result}, {1, 3})
        self.assertNotIn(closed_plain["number"], {item["number"] for item in result})

    def test_repository_owner_can_enter_queue(self):
        owner = issue(
            8,
            author={"login": "owner"},
            authorAssociation="OWNER",
        )
        with patch.object(queue, "_json", return_value=[owner]):
            self.assertEqual(
                queue._list_queue(self.root, "owner/repo"),
                [owner],
            )

    def test_github_actions_cli_author_can_enter_queue(self):
        workflow_issue = issue(
            8,
            author={"login": "app/github-actions", "is_bot": True},
        )
        with patch.object(queue, "_json", return_value=[workflow_issue]):
            self.assertEqual(
                queue._list_queue(self.root, "owner/repo"),
                [workflow_issue],
            )

    def test_queue_inventory_limit_fails_closed(self):
        with patch.object(
            queue,
            "_json",
            return_value=[issue(number) for number in range(queue.MAX_QUEUE_ISSUES + 1)],
        ):
            with self.assertRaisesRegex(RuntimeError, "exceeds the bounded"):
                queue._list_queue(self.root, "owner/repo")

    def test_waits_for_copilot_pr_without_dispatching_another_issue(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        with (
            patch.object(queue, "_list_queue", return_value=[active, issue(2)]),
            patch.object(queue, "_linked_pull_requests", return_value=[]),
        ):
            result = queue.process_queue(self.root, "owner/repo")

        self.assertEqual(result["action"], "waiting_for_copilot_pr")
        self.assertEqual(result["issue"], 1)

    def test_multiple_waiting_issues_keep_single_active_slot(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        with (
            patch.object(
                queue,
                "_list_queue",
                return_value=[active, *[issue(number) for number in range(2, 8)]],
            ),
            patch.object(queue, "_linked_pull_requests", return_value=[]),
            patch.object(queue, "_api") as api,
        ):
            result = queue.process_queue(self.root, "owner/repo", apply=True)

        self.assertEqual(result["action"], "waiting_for_copilot_pr")
        self.assertEqual(result["issue"], 1)
        api.assert_not_called()

    def test_ready_pr_releases_active_slot_for_next_issue(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
                {"name": queue.WORKING_LABEL},
            ],
        )
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(
                queue,
                "_pull_request",
                return_value={
                    "state": "open",
                    "draft": False,
                    "body": CONTRACT_BODY,
                    "changed_files": 1,
                    "mergeable_state": "clean",
                },
            ),
            patch.object(
                queue,
                "_checks",
                return_value=[
                    {
                        "name": workflow,
                        "workflow": workflow,
                        "bucket": "pass",
                    }
                    for workflow in sorted(queue.REQUIRED_REVIEW_WORKFLOWS)
                ],
            ),
            patch.object(queue, "_replace_labels") as replace,
        ):
            result = queue.process_queue(self.root, "owner/repo", apply=True)

        self.assertEqual(result["action"], "ready_for_human_review")
        replace.assert_called_once()
        self.assertIn(queue.QUEUE_LABEL, replace.call_args.args[4])
        self.assertIn(queue.DELEGATED_LABEL, replace.call_args.args[4])
        self.assertIn(queue.NEEDS_REVIEW_LABEL, replace.call_args.args[3])
        self.assertIn(queue.READY_TO_MERGE_LABEL, replace.call_args.args[3])
        self.assertNotIn(queue.QUEUE_LABEL, replace.call_args.args[3])
        self.assertNotIn(queue.DELEGATED_LABEL, replace.call_args.args[3])
        self.assertNotIn(queue.WORKING_LABEL, replace.call_args.args[3])

    def test_ready_pr_dispatches_next_issue_in_same_run(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
                {"name": queue.WORKING_LABEL},
            ],
        )
        candidate = issue(2, labels=[{"name": queue.QUEUE_LABEL}])
        with (
            patch.object(queue, "_list_queue", return_value=[active, candidate]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(
                queue,
                "_pull_request",
                return_value={
                    "state": "open",
                    "draft": False,
                    "body": CONTRACT_BODY,
                    "changed_files": 1,
                    "mergeable_state": "clean",
                },
            ),
            patch.object(
                queue,
                "_checks",
                return_value=[
                    {
                        "name": workflow,
                        "workflow": workflow,
                        "bucket": "pass",
                    }
                    for workflow in sorted(queue.REQUIRED_REVIEW_WORKFLOWS)
                ],
            ),
            patch.object(queue, "_replace_labels") as replace,
            patch.object(queue, "_create_copilot_task", return_value="task:2") as create,
        ):
            result = queue.process_queue(self.root, "owner/repo", apply=True)

        self.assertEqual(result["action"], "ready_for_human_review")
        self.assertEqual(result["next"]["action"], "assign")
        self.assertEqual(result["next"]["issue"], 2)
        create.assert_called_once_with(self.root, "owner/repo", candidate)
        self.assertEqual(replace.call_count, 2)

    def test_draft_pr_is_not_ready_while_required_check_is_pending(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        pull = {
            "state": "open",
            "draft": True,
            "body": CONTRACT_BODY,
            "changed_files": 1,
            "mergeable_state": "clean",
        }
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(queue, "_pull_request", return_value=pull),
            patch.object(
                queue,
                "_checks",
                return_value=[{"name": "build", "bucket": "pending"}],
            ),
            patch.object(queue, "_run") as run,
        ):
            result = queue.process_queue(self.root, "owner/repo", apply=True)

        self.assertEqual(result["action"], "waiting_for_checks")
        run.assert_not_called()

    def test_pr_with_open_todos_is_not_complete(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        body = CONTRACT_BODY.replace(
            "- TODOs: [x] inspect, [x] implement, [x] verify",
            "- TODOs: [x] inspect, [ ] implement, [ ] verify",
        )
        pull = {
            "state": "open",
            "draft": True,
            "body": body,
            "changed_files": 1,
            "mergeable_state": "clean",
        }
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(queue, "_pull_request", return_value=pull),
        ):
            result = queue.process_queue(self.root, "owner/repo")

        self.assertEqual(result["action"], "would_request_completion_recovery")
        self.assertIn("open checkboxes", " ".join(result["missing"]))

    def test_bold_task_summary_is_parsed_for_completion(self):
        summary = """\
## Copilot Task Summary

- **Research:** inspected implementation and tests.
- **Plan:** add one focused regression.
- **TODOs:** [x] inspect, [x] implement, [x] verify
- **Execution:** all TODOs completed.
"""

        self.assertEqual(queue._pr_contract_issues(summary), [])

    def test_pr_without_changed_files_is_not_complete(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        pull = {
            "state": "open",
            "draft": True,
            "body": CONTRACT_BODY,
            "changed_files": 0,
            "mergeable_state": "clean",
        }
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(queue, "_pull_request", return_value=pull),
        ):
            result = queue.process_queue(self.root, "owner/repo")

        self.assertEqual(result["action"], "would_request_implementation")
        self.assertEqual(result["reason"], "pull_request_has_no_changed_files")

    def test_actions_steering_comment_uses_owner_oauth_identity(self):
        pull = {
            "head": {"sha": "abc123"},
        }
        with (
            patch.dict(
                queue.os.environ,
                {
                    "GITHUB_ACTIONS": "true",
                    "COPILOT_OAUTH_TOKEN": "oauth-token",
                    "GH_CONFIG_DIR": "/tmp/gh-copilot-oauth",
                    "GH_TOKEN": "actions-token",
                },
                clear=True,
            ),
            patch.object(queue, "_pull_request_comments", return_value=[]),
            patch.object(queue, "_api", return_value={}) as api,
        ):
            self.assertTrue(
                queue._request_pr_work_order(
                    self.root,
                    "owner/repo",
                    issue(7),
                    9,
                    pull,
                    apply=True,
                )
            )

        self.assertNotIn("GH_TOKEN", api.call_args.kwargs["env"])
        self.assertEqual(
            api.call_args.kwargs["env"]["GH_CONFIG_DIR"],
            "/tmp/gh-copilot-oauth",
        )
        self.assertIn(
            "@copilot Continue this existing pull request",
            api.call_args.kwargs["fields"]["body"],
        )

    def test_failed_check_requests_one_copilot_recovery(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        pull = {
            "state": "open",
            "draft": True,
            "body": CONTRACT_BODY,
            "changed_files": 1,
            "mergeable_state": "clean",
            "head": {"sha": "head-sha"},
            "base": {"sha": "base-sha"},
        }
        checks = [
            {
                "name": workflow,
                "workflow": workflow,
                "bucket": "fail" if workflow == "Gate: PR Core" else "pass",
            }
            for workflow in sorted(queue.REQUIRED_REVIEW_WORKFLOWS)
        ]
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(queue, "_pull_request", return_value=pull),
            patch.object(queue, "_checks", return_value=checks),
            patch.object(
                queue,
                "_request_pr_check_recovery",
                return_value=True,
            ) as recover,
        ):
            result = queue.process_queue(self.root, "owner/repo")

        self.assertEqual(result["action"], "would_request_check_recovery")
        self.assertEqual(result["failed_checks"], ["Gate: PR Core"])
        recover.assert_called_once_with(
            self.root,
            "owner/repo",
            active,
            9,
            pull,
            ["Gate: PR Core"],
            apply=False,
        )

    def test_failed_check_recovery_posts_with_maintainer_identity(self):
        pull = {
            "head": {"sha": "head-sha"},
            "base": {"sha": "base-sha"},
        }
        with (
            patch.dict(
                queue.os.environ,
                {
                    "GITHUB_ACTIONS": "true",
                    "COPILOT_OAUTH_TOKEN": "oauth-token",
                    "GH_CONFIG_DIR": "/tmp/gh-copilot-oauth",
                    "GH_TOKEN": "actions-token",
                },
                clear=True,
            ),
            patch.object(queue, "_pull_request_comments", return_value=[]),
            patch.object(queue, "_api", return_value={}) as api,
        ):
            self.assertTrue(
                queue._request_pr_check_recovery(
                    self.root,
                    "owner/repo",
                    issue(7),
                    9,
                    pull,
                    ["Gate: PR Core"],
                    apply=True,
                )
            )

        self.assertNotIn("GH_TOKEN", api.call_args.kwargs["env"])
        self.assertIn("@copilot Fix the failed checks", api.call_args.kwargs["fields"]["body"])
        self.assertIn("Gate: PR Core", api.call_args.kwargs["fields"]["body"])

    def test_merge_conflict_requests_copilot_recovery(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        pull = {
            "state": "open",
            "draft": True,
            "body": CONTRACT_BODY,
            "changed_files": 1,
            "mergeable_state": "dirty",
            "head": {"sha": "head-sha"},
            "base": {"sha": "base-sha"},
        }
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(queue, "_pull_request", return_value=pull),
            patch.object(
                queue,
                "_checks",
                return_value=[
                    {
                        "name": workflow,
                        "workflow": workflow,
                        "bucket": "pass",
                    }
                    for workflow in sorted(queue.REQUIRED_REVIEW_WORKFLOWS)
                ],
            ),
            patch.object(
                queue,
                "_request_pr_conflict_recovery",
                return_value=True,
            ) as recover,
        ):
            result = queue.process_queue(self.root, "owner/repo")

        self.assertEqual(result["action"], "would_request_conflict_recovery")
        recover.assert_called_once_with(
            self.root,
            "owner/repo",
            active,
            9,
            pull,
            apply=False,
        )

    def test_non_draft_pr_still_waits_for_required_checks(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        pull = {
            "state": "open",
            "draft": False,
            "body": CONTRACT_BODY,
            "changed_files": 1,
            "mergeable_state": "clean",
        }
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(queue, "_pull_request", return_value=pull),
            patch.object(queue, "_checks", return_value=[]),
        ):
            result = queue.process_queue(self.root, "owner/repo", apply=True)

        self.assertEqual(result["action"], "waiting_for_checks")

    def test_draft_pr_waits_until_contract_workflows_are_visible(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        pull = {
            "state": "open",
            "draft": True,
            "body": CONTRACT_BODY,
            "changed_files": 1,
            "mergeable_state": "clean",
        }
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(queue, "_pull_request", return_value=pull),
            patch.object(
                queue,
                "_checks",
                return_value=[{"name": "CodeQL", "workflow": "CodeQL", "bucket": "pass"}],
            ),
        ):
            result = queue.process_queue(self.root, "owner/repo")

        self.assertEqual(result["action"], "waiting_for_checks")
        self.assertGreater(len(result["missing_workflows"]), 0)

    def test_fresh_draft_pr_waits_until_required_checks_exist(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        pull = {
            "state": "open",
            "draft": True,
            "body": CONTRACT_BODY,
            "changed_files": 1,
            "mergeable_state": "clean",
        }
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(queue, "_pull_request", return_value=pull),
            patch.object(queue, "_checks", return_value=[]),
            patch.object(queue, "_run") as run,
        ):
            result = queue.process_queue(self.root, "owner/repo", apply=True)

        self.assertEqual(result["action"], "waiting_for_checks")
        self.assertEqual(result["reason"], "required_checks_not_reported")
        run.assert_not_called()

    def test_pr_without_compact_task_packet_requests_explicit_work_order(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        pull = {
            "state": "open",
            "draft": True,
            "body": "## Pull Request\n\nFixes #1",
            "mergeable_state": "clean",
        }
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(queue, "_pull_request", return_value=pull),
            patch.object(queue, "_checks") as checks,
        ):
            result = queue.process_queue(self.root, "owner/repo")

        self.assertEqual(result["action"], "would_request_pr_work_order")
        self.assertIn(queue.PR_CONTRACT_HEADING, result["missing"])
        checks.assert_not_called()

    def test_original_prompt_summary_inside_details_is_not_completion_evidence(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        body = (
            "## Pull Request\n\n"
            "<details>\n"
            "<summary>Original prompt</summary>\n"
            + CONTRACT_BODY
            + "\n</details>\n\nFixes #1"
        )
        pull = {
            "state": "open",
            "draft": True,
            "body": body,
            "mergeable_state": "clean",
        }
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(queue, "_pull_request", return_value=pull),
            patch.object(queue, "_checks") as checks,
        ):
            result = queue.process_queue(self.root, "owner/repo")

        self.assertEqual(result["action"], "would_request_pr_work_order")
        self.assertIn(queue.PR_CONTRACT_HEADING, result["missing"])
        checks.assert_not_called()

    def test_hidden_stale_summary_does_not_override_visible_completion(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        stale_summary = CONTRACT_BODY.replace(
            "- TODOs: [x] inspect, [x] implement, [x] verify",
            "- TODOs: [x] inspect, [ ] implement, [ ] verify",
        ).replace(
            "- Research: inspected repository evidence",
            "- Research: pending",
        )
        body = (
            CONTRACT_BODY
            + "\n\n<!-- START COPILOT CODING AGENT SUFFIX -->\n"
            "<details>\n<summary>Original prompt</summary>\n"
            + stale_summary
            + "\n</details>\n\nFixes #1"
        )
        pull = {
            "state": "open",
            "draft": True,
            "body": body,
            "changed_files": 1,
            "mergeable_state": "clean",
            "head": {"sha": "head-sha"},
            "base": {"sha": "base-sha"},
        }
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(queue, "_pull_request", return_value=pull),
            patch.object(
                queue,
                "_checks",
                return_value=[
                    {"workflow": "Gate: PR Core", "result": "success"},
                ],
            ),
            patch.object(queue, "_copilot_comment_contract", return_value=None),
            patch.object(queue, "_request_pr_completion_recovery") as recover,
            patch.object(queue, "_pull_request_files", return_value=["src/query/a.cpp"]),
        ):
            result = queue.process_queue(self.root, "owner/repo")

        self.assertNotEqual(result["action"], "would_request_completion_recovery")
        recover.assert_not_called()

    def test_existing_work_order_marker_prevents_repeated_requests(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        pull = {
            "number": 9,
            "state": "open",
            "draft": True,
            "body": "## Pull Request\n\nFixes #1",
            "head": {"sha": "abc123"},
            "mergeable_state": "clean",
        }
        marker = (
            "<!-- copilot-roadmap-work-order:"
            "1:abc123 -->"
        )
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(queue, "_pull_request", return_value=pull),
            patch.object(
                queue,
                "_pull_request_comments",
                return_value=[{"body": marker}],
            ),
            patch.object(queue, "_api") as api,
        ):
            result = queue.process_queue(self.root, "owner/repo", apply=True)

        self.assertEqual(result["action"], "waiting_for_pr_contract")
        api.assert_not_called()

    def test_missing_pr_contract_posts_one_explicit_work_order(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        pull = {
            "number": 9,
            "state": "open",
            "draft": True,
            "body": "## Pull Request\n\nFixes #1",
            "head": {"sha": "abc123"},
            "mergeable_state": "clean",
        }
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(queue, "_pull_request", return_value=pull),
            patch.object(queue, "_api") as api,
        ):
            result = queue.process_queue(self.root, "owner/repo", apply=True)

        self.assertEqual(result["action"], "requested_pr_work_order")
        api.assert_called_once()
        self.assertEqual(api.call_args.args[1], "owner/repo/issues/9/comments")
        body = api.call_args.kwargs["fields"]["body"]
        self.assertIn("@copilot Continue this existing pull request", body)
        self.assertIn("DERIVED WORK ORDER", body)
        self.assertIn("copilot-roadmap-work-order:1:abc123", body)

    def test_pr_contract_is_materialized_from_copilot_comment(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        comment_contract = (
            "## Copilot Task Summary\n\n"
            "- Objective: task completed\n"
            "- Research: repository evidence inspected\n"
            "- Plan: one focused change\n"
            "- TODOs: [x] inspect, [x] implement, [x] verify\n"
            "- Execution: all TODOs completed\n"
            "- Scope: one focused file\n"
            "- Acceptance: single checkbox resolved\n"
            "- Validation: focused test passed\n"
            "- Risks: none"
        )
        pull = {
            "state": "open",
            "draft": True,
            "body": (
                "## Pull Request\n\nFixes #1\n\n"
                "## Copilot Task Summary\n\n"
                "- Objective: stale partial summary\n"
                "- Scope: stale scope"
            ),
            "changed_files": 1,
            "mergeable_state": "clean",
        }
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(queue, "_pull_request", return_value=pull),
            patch.object(queue, "_copilot_comment_contract", return_value=comment_contract),
            patch.object(queue, "_api") as api,
            patch.object(queue, "_checks", return_value=[]),
        ):
            result = queue.process_queue(self.root, "owner/repo", apply=True)

        self.assertEqual(result["action"], "waiting_for_checks")
        api.assert_called_once()
        self.assertEqual(api.call_args.args[1], "owner/repo/pulls/9")
        self.assertEqual(api.call_args.kwargs["method"], "PATCH")
        self.assertIn(comment_contract, api.call_args.kwargs["fields"]["body"])
        self.assertEqual(
            api.call_args.kwargs["fields"]["body"].count(
                queue.PR_CONTRACT_HEADING
            ),
            1,
        )
        self.assertNotIn(
            "stale partial summary",
            api.call_args.kwargs["fields"]["body"],
        )

    def test_new_pr_without_checks_is_not_a_queue_error(self):
        with patch.object(queue, "_json", return_value=[]):
            self.assertEqual(queue._checks(self.root, "owner/repo", 9), [])

    def test_checks_keep_only_latest_run_for_each_name(self):
        checks = [
            {
                "name": "Validate",
                "workflow": "Gate: PR Core",
                "bucket": "fail",
                "startedAt": "2026-12-25T05:00:00Z",
                "completedAt": "2026-12-25T05:01:00Z",
            },
            {
                "name": "Validate",
                "workflow": "Gate: PR Core",
                "bucket": "pass",
                "startedAt": "2026-12-25T05:02:00Z",
                "completedAt": "2026-12-25T05:03:00Z",
            },
            {
                "name": "Analyze",
                "workflow": "CodeQL",
                "bucket": "pass",
                "startedAt": "2026-12-25T05:00:00Z",
                "completedAt": "2026-12-25T05:04:00Z",
            },
        ]
        with patch.object(queue, "_json", return_value=checks):
            result = queue._checks(self.root, "owner/repo", 9)

        self.assertEqual(len(result), 2)
        latest = next(check for check in result if check["name"] == "Validate")
        self.assertEqual(latest["bucket"], "pass")

    def test_required_workflows_are_path_scoped(self):
        self.assertEqual(
            queue._required_review_workflows(
                ["tests/ai/test_eval.cpp", "src/ai/ROADMAP.md"]
            ),
            {
                "Gate: PR File Size",
                "Gate: PR Core",
                "CodeQL",
            },
        )
        self.assertEqual(
            queue._required_review_workflows(
                [
                    ".github/workflows/example.yml",
                    "docs/operations/example.md",
                    "tests/example.py",
                ]
            ),
            {
                "Gate: PR File Size",
                "Gate: PR Core",
                "Gate: PR Doc Metadata",
                "Gate: Workflow Guidelines Compliance",
                "CodeQL",
            },
        )

    def test_pull_request_files_fail_closed_when_empty(self):
        self.pull_files_patcher.stop()
        try:
            with patch.object(queue, "_json", return_value=[]):
                with self.assertRaisesRegex(RuntimeError, "no changed-file inventory"):
                    queue._pull_request_files(self.root, "owner/repo", 9)
        finally:
            self.pull_files_patcher.start()

    def test_incomplete_non_draft_pr_is_returned_to_draft_and_resumed(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        pull = {
            "state": "open",
            "draft": False,
            "body": CONTRACT_BODY.replace(
                "- TODOs: [x] inspect, [x] implement, [x] verify",
                "- TODOs: [x] inspect, [ ] implement, [ ] verify",
            ),
            "changed_files": 1,
            "mergeable_state": "clean",
            "head": {"sha": "head-sha"},
        }
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(queue, "_pull_request", return_value=pull),
            patch.object(
                queue,
                "_request_pr_completion_recovery",
                return_value=True,
            ) as recover,
        ):
            result = queue.process_queue(self.root, "owner/repo", apply=True)

        self.assertEqual(result["action"], "requested_completion_recovery")
        self.assertTrue(result["returned_to_draft"])
        recover.assert_called_once_with(
            self.root,
            "owner/repo",
            active,
            9,
            pull,
            ["TODOs contain open checkboxes"],
            apply=True,
        )

    def test_completion_recovery_undoes_ready_state_before_steering(self):
        pull = {
            "draft": False,
            "head": {"sha": "head-sha"},
        }
        with (
            patch.object(queue, "_pull_request_comments", return_value=[]),
            patch.object(queue, "_run") as run,
            patch.object(queue, "_api") as api,
        ):
            self.assertTrue(
                queue._request_pr_completion_recovery(
                    self.root,
                    "owner/repo",
                    issue(7),
                    9,
                    pull,
                    ["TODOs contain open checkboxes"],
                    apply=True,
                )
            )

        run.assert_called_once_with(
            self.root,
            ["pr", "ready", "--undo", "9", "--repo", "owner/repo"],
        )
        self.assertIn(
            "@copilot Continue this existing pull request through completion",
            api.call_args.kwargs["fields"]["body"],
        )

    def test_draft_pr_with_passing_required_checks_becomes_ready(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        pull = {
            "state": "open",
            "draft": True,
            "body": CONTRACT_BODY,
            "changed_files": 1,
            "mergeable_state": "clean",
        }
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(queue, "_pull_request", return_value=pull),
            patch.object(
                queue,
                "_checks",
                return_value=[
                    {"name": "build", "bucket": "pass"},
                    *[
                        {
                            "name": workflow,
                            "workflow": workflow,
                            "bucket": "pass",
                        }
                        for workflow in sorted(queue.REQUIRED_REVIEW_WORKFLOWS)
                    ],
                    {"name": "optional", "bucket": "skipping"},
                ],
            ),
            patch.object(queue, "_run") as run,
            patch.object(queue, "_replace_labels") as replace,
        ):
            result = queue.process_queue(self.root, "owner/repo", apply=True)

        self.assertEqual(result["action"], "marked_ready")
        run.assert_called_once_with(
            self.root,
            ["pr", "ready", "9", "--repo", "owner/repo"],
        )
        replace.assert_called_once()
        self.assertIn(queue.NEEDS_REVIEW_LABEL, replace.call_args.args[3])
        self.assertIn(queue.READY_TO_MERGE_LABEL, replace.call_args.args[3])
        self.assertIn(queue.QUEUE_LABEL, replace.call_args.args[4])
        self.assertIn(queue.DELEGATED_LABEL, replace.call_args.args[4])
        self.assertEqual(result["next"]["action"], "idle")

    def test_draft_code_only_pr_does_not_wait_for_inapplicable_doc_workflows(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        pull = {
            "state": "open",
            "draft": True,
            "body": CONTRACT_BODY,
            "changed_files": 1,
            "mergeable_state": "clean",
        }
        applicable = {
            "Gate: PR File Size",
            "Gate: PR Core",
            "CodeQL",
        }
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(queue, "_pull_request", return_value=pull),
            patch.object(
                queue,
                "_pull_request_files",
                return_value=["tests/ai/test_eval.cpp"],
            ),
            patch.object(
                queue,
                "_checks",
                return_value=[
                    {
                        "name": workflow,
                        "workflow": workflow,
                        "bucket": "pass",
                    }
                    for workflow in sorted(applicable)
                ],
            ),
            patch.object(queue, "_run"),
            patch.object(queue, "_replace_labels"),
        ):
            result = queue.process_queue(self.root, "owner/repo", apply=True)

        self.assertEqual(result["action"], "marked_ready")
        self.assertEqual(result["next"]["action"], "idle")

    def test_closed_unmerged_pr_requires_human(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(
                queue,
                "_pull_request",
                return_value={
                    "state": "closed",
                    "merged": False,
                    "body": CONTRACT_BODY,
                },
            ),
            patch.object(queue, "_replace_labels") as replace,
        ):
            result = queue.process_queue(self.root, "owner/repo", apply=True)

        self.assertEqual(result["action"], "needs_human")
        self.assertIn(queue.NEEDS_HUMAN_LABEL, replace.call_args.args[3])
        self.assertIn(queue.QUEUE_LABEL, replace.call_args.args[4])

    def test_closed_issue_without_linked_pr_requires_human(self):
        active = issue(
            1,
            state="CLOSED",
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[]),
            patch.object(queue, "_replace_labels") as replace,
        ):
            result = queue.process_queue(self.root, "owner/repo", apply=True)

        self.assertEqual(result["action"], "needs_human")
        self.assertEqual(result["reason"], "closed_issue_without_linked_pr")
        self.assertIn(queue.NEEDS_HUMAN_LABEL, replace.call_args.args[3])

    def test_merged_pr_releases_slot_without_merge_operation(self):
        active = issue(
            1,
            labels=[
                {"name": queue.QUEUE_LABEL},
                {"name": queue.DELEGATED_LABEL},
            ],
        )
        with (
            patch.object(queue, "_list_queue", return_value=[active]),
            patch.object(queue, "_linked_pull_requests", return_value=[9]),
            patch.object(
                queue,
                "_pull_request",
                return_value={
                    "state": "closed",
                    "merged": True,
                    "body": CONTRACT_BODY,
                },
            ),
            patch.object(queue, "_replace_labels") as replace,
        ):
            result = queue.process_queue(self.root, "owner/repo", apply=True)

        self.assertEqual(result["action"], "released_slot")
        self.assertIn("status:ready", replace.call_args.args[3])


if __name__ == "__main__":
    unittest.main()
