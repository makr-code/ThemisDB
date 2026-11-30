from __future__ import annotations

import fnmatch
import unittest
from pathlib import Path

import yaml
from tools.ci.sanitizer_targets import (
    FULL_BUILD_TARGETS,
    MODULE_TARGETS,
    affected_modules,
    selected_modules,
    selected_targets,
)


class SanitizerTargetSelectionTests(unittest.TestCase):
    def test_core_module_changes_select_only_the_affected_tests(self):
        paths = [
            "src/storage/wal_storage.cpp",
            "include/transaction/transaction.h",
            "src/network/network_manager.cpp",
            "src/query/query_engine.cpp",
            "src/auth/auth_manager.cpp",
        ]
        self.assertEqual(
            selected_modules(paths),
            ["storage", "transaction", "query", "auth", "network"],
        )
        targets, test_regex = selected_targets(paths)
        self.assertEqual(
            targets,
            [
                MODULE_TARGETS[module][0]
                for module in ("storage", "transaction", "query", "auth", "network")
            ]
            + ["test_wal_process_crash_worker"],
        )
        self.assertEqual(
            test_regex,
            "|".join(
                MODULE_TARGETS[module][1]
                for module in ("storage", "transaction", "query", "auth", "network")
            ),
        )

    def test_module_paths_select_only_the_matching_sanitizer_test(self):
        cases = {
            "src/storage/wal_storage.cpp": ["storage"],
            "include/transaction/transaction.h": ["transaction"],
            "tests/query/test_query_engine.cpp": ["query"],
            "tests/test_query_engine.cpp": ["query"],
            "tests/test_transaction_auditor.cpp": ["transaction"],
            "src/query/aql_parser.cpp": ["aql"],
            "src/server/http_server.cpp": ["server"],
            "tests/auth/test_auth.cpp": ["auth"],
            "src/network/wire_protocol_server_ws.cpp": [
                "network",
                "wire_protocol",
            ],
            "src/network/websocket_binary_frame_parser.cpp": [
                "network",
                "wire_protocol",
            ],
            "tests/test_themis_wire_protocol_server.cpp": [
                "network",
                "wire_protocol",
            ],
            "src/sharding/shard_router.cpp": ["sharding"],
            "tests/test_shard_router_focused.cpp": ["sharding"],
        }
        for path, expected in cases.items():
            with self.subTest(path=path):
                self.assertEqual(affected_modules([path]), expected)

    def test_unrelated_paths_select_no_sanitizer_tests(self):
        for path in (
            "README.md",
            "src/graph/traversal.cpp",
            "tests/integration/test_graph_query.cpp",
        ):
            with self.subTest(path=path):
                self.assertEqual(affected_modules([path]), [])

    def test_top_level_build_configuration_selects_all_modules(self):
        self.assertEqual(
            affected_modules(["CMakeLists.txt"]),
            list(MODULE_TARGETS),
        )
        targets, _ = selected_targets(["CMakeLists.txt"])
        self.assertEqual(targets, list(FULL_BUILD_TARGETS))

    def test_workflow_only_change_uses_a_small_sanitizer_smoke(self):
        for path in (
            ".github/workflows/build-sanitizer-nightly.yml",
            ".github/workflows/reusable-cmake-build.yml",
            "tools/ci/sanitizer_targets.py",
            "tools/tests/test_sanitizer_targets.py",
        ):
            with self.subTest(path=path):
                targets, test_regex = selected_targets([path])
                self.assertEqual(targets, [MODULE_TARGETS["wire_protocol"][0]])
                self.assertEqual(test_regex, MODULE_TARGETS["wire_protocol"][1])

    def test_pr_workflow_paths_cover_the_scoped_core_modules(self):
        workflow_path = (
            Path(__file__).resolve().parents[2]
            / ".github"
            / "workflows"
            / "build-sanitizer-nightly.yml"
        )
        workflow = yaml.safe_load(workflow_path.read_text(encoding="utf-8"))
        triggers = workflow.get("on", workflow.get(True))
        pull_request = triggers["pull_request"]
        self.assertEqual(pull_request["branches"], ["develop", "community"])

        paths = pull_request["paths"]
        for changed_path in (
            "src/storage/wal_storage.cpp",
            "include/transaction/transaction.h",
            "src/network/network_manager.cpp",
            "src/query/query_engine.cpp",
            "src/auth/auth_manager.cpp",
        ):
            with self.subTest(path=changed_path):
                self.assertTrue(
                    any(fnmatch.fnmatchcase(changed_path, pattern) for pattern in paths)
                )
        self.assertNotIn("src/**", paths)
        self.assertNotIn("include/**", paths)
        self.assertNotIn("tests/**", paths)

    def test_nightly_selection_keeps_the_complete_sanitizer_suite(self):
        targets, test_regex = selected_targets([], all_targets=True)
        self.assertEqual(targets, list(FULL_BUILD_TARGETS))
        self.assertEqual(selected_modules([], all_targets=True), list(MODULE_TARGETS))
        self.assertEqual(
            test_regex,
            "|".join(targets[1] for targets in MODULE_TARGETS.values()),
        )
