#!/usr/bin/env python3
from __future__ import annotations

import json
import subprocess
import os
import tempfile
import unittest
from unittest.mock import patch
from pathlib import Path

from tools.ci.source_implementation_audit import (
    AuditError,
    create_report,
    function_body_analysis,
    load_baseline,
    redact_sensitive_paths,
    render_issue_body,
    render_markdown,
    resolve_source_sha,
    write_module_artifacts,
    promote_candidate,
    write_wiki_aggregate_artifacts,
)
from tools.ci.summarize_ctest_evidence import _summarize


class SourceImplementationAuditTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        (self.root / "src" / "alpha").mkdir(parents=True)
        (self.root / "tests" / "alpha").mkdir(parents=True)
        (self.root / "benchmarks" / "alpha").mkdir(parents=True)
        (self.root / "src" / "alpha" / "alpha.cpp").write_text(
            "#include <alpha.hpp>\n"
            "void alpha() { /* TODO: production handling */ }\n"
            "void empty_candidate() {\n  // intentionally blank candidate\n}\n",
            encoding="utf-8",
        )
        (self.root / "include").mkdir()
        (self.root / "include" / "alpha.hpp").write_text(
            "#pragma once\n", encoding="utf-8"
        )
        (self.root / "CMakeLists.txt").write_text(
            "add_library(alpha src/alpha/alpha.cpp)\n",
            encoding="utf-8",
        )
        (self.root / "tests" / "alpha" / "CMakeLists.txt").write_text(
            "add_executable(test_alpha test_alpha.cpp)\n",
            encoding="utf-8",
        )
        (self.root / "tests" / "alpha" / "test_alpha.cpp").write_text(
            "#include <gtest/gtest.h>\n",
            encoding="utf-8",
        )
        (self.root / "benchmarks" / "alpha" / "bench_alpha.cpp").write_text(
            "#include <benchmark/benchmark.h>\n",
            encoding="utf-8",
        )

    def tearDown(self) -> None:
        self.temp.cleanup()

    def test_function_body_analysis_handles_qualifiers_and_ignores_literals(self) -> None:
        content = (
            "void empty() {}\n"
            "void qualified() const {}\n"
            "void noexcept_empty() noexcept {}\n"
            "void nonempty() { return 1; }\n"
            'const char* text = "{ not a function }";\n'
            'const char* raw = R"tag({ also not a function })tag";\n'
            'const char* escaped = "quote: \\" { still a string";\n'
        )

        candidates, substantive_lines = function_body_analysis(content, "alpha.cpp")

        self.assertEqual(
            [candidate["symbol"] for candidate in candidates],
            ["empty", "qualified", "noexcept_empty"],
        )
        self.assertGreater(substantive_lines, 0)

    def test_report_contains_source_and_mapping_evidence(self) -> None:
        report = create_report(self.root, "develop", "a" * 40)
        module = report["modules"][0]

        self.assertEqual(report["source_sha"], "a" * 40)
        self.assertEqual(report["summary"]["module_count"], 1)
        self.assertEqual(module["name"], "alpha")
        self.assertEqual(module["implementation_state"], "candidate_partial")
        self.assertEqual(module["registration_state"], "static_candidate")
        self.assertEqual(
            module["evidence_states"],
            {
                "source": "candidate_partial",
                "registration": "static_candidate",
                "execution": "unavailable",
                "coverage": "unavailable",
                "acceptance": "pending",
                "human_signoff": "pending",
                "execution_by_domain": {
                    "tests": "unavailable",
                    "benchmarks": "unavailable",
                },
            },
        )
        self.assertEqual(module["provenance"]["source_sha"], "a" * 40)
        self.assertEqual(
            module["baseline_delta_identity"]["delta_state"], "new"
        )
        self.assertEqual(module["confidence"]["overall"], "medium")
        self.assertTrue(module["evidence_limits"])
        self.assertEqual(report["summary"]["public_header_file_count"], 1)
        self.assertTrue(
            any(
                record["path"] == "include/alpha.hpp"
                for record in module["files"]
            )
        )
        self.assertEqual(module["test_sources"]["count"], 1)
        self.assertEqual(module["benchmark_sources"]["count"], 1)
        self.assertEqual(module["marker_count"], 1)
        self.assertEqual(module["markers"][0]["marker"], "TODO")
        self.assertNotIn("text", module["markers"][0])
        self.assertEqual(module["cmake_reference_candidate_count"], 1)
        self.assertTrue(module["files"][0]["content_sha256"])
        self.assertIn(
            "empty_candidate",
            [item["symbol"] for item in module["empty_body_candidates"]],
        )
        markdown = render_markdown(report)
        self.assertIn("Human review state: `pending`", markdown)
        self.assertIn("## Module Evidence Identity", markdown)
        self.assertIn("## Evidence Limits", markdown)
        self.assertEqual(module["provider_consumer_anchor_count"], 1)
        self.assertEqual(
            module["provider_consumer_anchors"][0]["provider"],
            "include/alpha.hpp",
        )
        self.assertEqual(
            module["test_sources"]["cmake_registration_candidates"],
            ["tests/alpha/test_alpha.cpp"],
        )

    def test_same_source_has_no_material_delta_against_baseline(self) -> None:
        baseline = create_report(self.root, "develop", "a" * 40)
        report = create_report(self.root, "develop", "b" * 40, baseline)

        self.assertFalse(report["material_delta"])
        self.assertEqual(report["delta"]["changed_file_count"], 0)
        self.assertEqual(report["report_fingerprint"], baseline["report_fingerprint"])

    def test_parallel_module_scan_preserves_serial_fingerprint(self) -> None:
        serial = create_report(self.root, "develop", "a" * 40)
        with patch.dict(os.environ, {"THEMIS_AUDIT_WORKERS": "2"}):
            parallel = create_report(self.root, "develop", "a" * 40)

        self.assertEqual(
            parallel["report_fingerprint"],
            serial["report_fingerprint"],
        )
        self.assertEqual(parallel["modules"], serial["modules"])

    def test_initial_scan_is_a_bootstrap_when_no_baseline_exists(self) -> None:
        report = create_report(
            self.root,
            "develop",
            "a" * 40,
            baseline=None,
        )

        self.assertTrue(report["material_delta"])
        self.assertEqual(report["baseline_mode"], "bootstrap")
        self.assertIn("sot_documents", report["delta"]["raw_domains_changed"])
        self.assertGreaterEqual(report["delta"]["material_domain_count"], 1)

    def test_content_change_is_detected_even_without_line_count_change(self) -> None:
        baseline = create_report(self.root, "develop", "a" * 40)
        source = self.root / "src" / "alpha" / "alpha.cpp"
        source.write_text(
            "#include <alpha.hpp>\nvoid alpha() { /* TODO: release handling */ }\n",
            encoding="utf-8",
        )

        report = create_report(self.root, "develop", "b" * 40, baseline)

        self.assertTrue(report["material_delta"])
        self.assertEqual(report["delta"]["changed_modules"], ["alpha"])
        self.assertEqual(report["delta"]["changed_files"], ["src/alpha/alpha.cpp"])

    def test_removed_source_module_is_a_source_delta(self) -> None:
        baseline = create_report(self.root, "develop", "a" * 40)
        removed_paths = [
            record["path"]
            for record in next(
                module for module in baseline["modules"] if module["name"] == "alpha"
            )["files"]
        ]
        source = self.root / "src" / "alpha" / "alpha.cpp"
        source.unlink()
        (self.root / "include" / "alpha.hpp").unlink()

        report = create_report(self.root, "develop", "b" * 40, baseline)

        self.assertTrue(report["material_delta"])
        self.assertEqual(report["delta"]["removed_modules"], ["alpha"])
        self.assertEqual(report["delta"]["removed_files"], removed_paths)
        for removed_path in removed_paths:
            self.assertIn(removed_path, report["delta"]["changed_files"])
        self.assertEqual(report["delta"]["drifted_module_count"], 1)

    def test_execution_domain_delta_is_material(self) -> None:
        baseline = create_report(self.root, "develop", "a" * 40)
        evidence = json.loads(json.dumps(baseline["execution_evidence"]))
        evidence["evidence"]["tests"]["state"] = "fail"
        evidence["evidence"]["tests"]["semantic_fingerprint"] = "changed-test-state"

        report = create_report(
            self.root,
            "develop",
            "a" * 40,
            baseline,
            evidence,
        )

        self.assertTrue(report["material_delta"])
        self.assertEqual(report["delta"]["execution_domains_changed"], ["tests"])
        self.assertEqual(report["delta"]["material_domain_count"], 1)

    def test_raw_input_and_downstream_topology_are_reported(self) -> None:
        report = create_report(self.root, "develop", "a" * 40)

        self.assertIn("ai_working", report["raw_inputs"])
        self.assertEqual(
            set(report["downstream_domains"]),
            {"development_status", "documentation", "research"},
        )
        self.assertTrue(
            report["downstream_domains"]["development_status"]["material"]
        )
        self.assertIn("Doxygen/public API comments",
                      report["downstream_domains"]["documentation"]["targets"])

    def test_roadmap_only_claim_does_not_create_implementation_state(self) -> None:
        (self.root / "ROADMAP.md").write_text(
            "# Roadmap\n- beta is planned and will be production ready\n",
            encoding="utf-8",
        )

        report = create_report(self.root, "develop", "a" * 40)

        self.assertNotIn("beta", report["temporal_transitions"]["modules"])
        self.assertEqual(
            report["temporal_transitions"]["modules"]["alpha"]["current_state"],
            "planned",
        )
        self.assertFalse(
            report["temporal_transitions"]["modules"]["alpha"]["released_documented"]
        )
        self.assertFalse(
            report["temporal_transitions"]["modules"]["alpha"][
                "readme_changelog_eligibility"
            ]["readme_current_state"]
        )
        self.assertFalse(
            report["temporal_transitions"]["modules"]["alpha"][
                "readme_changelog_eligibility"
            ]["changelog_released_state"]
        )

    def test_sensitive_paths_are_redacted_from_contradiction_claims(self) -> None:
        (self.root / "ROADMAP.md").write_text(
            "# Roadmap\n"
            "- Alpha is planned in plugins/private/alpha-addon/ (Target: Q3).\n",
            encoding="utf-8",
        )

        report = create_report(self.root, "develop", "a" * 40)
        claims = [
            item["claim"]
            for item in report["contradiction_candidates"]
            if item["path"] == "ROADMAP.md" and item["module"] == "alpha"
        ]
        markdown = render_markdown(report)

        self.assertEqual(len(claims), 1)
        self.assertIn("[sensitive path redacted]", claims[0])
        self.assertNotIn("plugins/private", claims[0])
        self.assertNotIn("plugins/private", markdown)
        self.assertEqual(
            redact_sensitive_paths("credential-store/secrets/token.txt"),
            "[sensitive path redacted]",
        )

    def test_substantive_implementation_replaces_file_existence_classification(self) -> None:
        (self.root / "src" / "alpha" / "alpha.cpp").write_text(
            "#include <alpha.hpp>\n"
            "int alpha() { return 1; }\n",
            encoding="utf-8",
        )

        report = create_report(self.root, "develop", "a" * 40)
        module = report["modules"][0]

        self.assertEqual(module["implementation_state"], "implemented_in_source")
        self.assertEqual(
            report["temporal_transitions"]["modules"]["alpha"]["current_state"],
            "implemented_in_source",
        )

    def test_header_only_module_delta_is_source_present_unverified(self) -> None:
        baseline = create_report(self.root, "develop", "a" * 40)
        (self.root / "include" / "headers_only").mkdir()
        (self.root / "include" / "headers_only" / "contract.hpp").write_text(
            "#pragma once\nstruct Contract {};\n",
            encoding="utf-8",
        )

        report = create_report(self.root, "develop", "b" * 40, baseline)
        module = next(item for item in report["modules"] if item["name"] == "headers_only")

        self.assertIn("headers_only", report["delta"]["new_modules"])
        self.assertEqual(
            module["implementation_state"], "source_present_unverified"
        )
        self.assertEqual(
            report["temporal_transitions"]["modules"]["headers_only"][
                "current_state"
            ],
            "planned",
        )

    def test_registration_only_delta_is_material_without_source_file_change(
        self,
    ) -> None:
        baseline = create_report(self.root, "develop", "a" * 40)
        (self.root / "CMakeLists.txt").write_text(
            "add_library(alpha src/alpha/alpha.cpp)\n"
            "target_compile_definitions(alpha PRIVATE ALPHA_AUDITED=1)\n",
            encoding="utf-8",
        )

        report = create_report(self.root, "develop", "a" * 40, baseline)

        self.assertTrue(report["material_delta"])
        self.assertEqual(report["delta"]["changed_modules"], ["alpha"])
        self.assertEqual(report["delta"]["changed_files"], [])

    def test_sot_only_drift_routes_to_all_document_consumers(self) -> None:
        baseline = create_report(self.root, "develop", "a" * 40)
        (self.root / "AUDIT.md").write_text(
            "# Audit\nUpdated root navigation.\n",
            encoding="utf-8",
        )

        report = create_report(self.root, "develop", "a" * 40, baseline)

        for domain in (
            "development_status",
            "documentation",
            "research",
        ):
            self.assertTrue(report["downstream_domains"][domain]["material"])
            self.assertIn(
                "sot_documents",
                report["downstream_domains"][domain]["raw_inputs_changed"],
            )

    def test_generated_wiki_changes_do_not_retrigger_sot_drift(self) -> None:
        baseline = create_report(self.root, "develop", "a" * 40)
        wiki = self.root / "ai_context" / "developer_llm_wiki"
        wiki.mkdir(parents=True)
        (wiki / "INDEX.md").write_text(
            "# Generated index\n", encoding="utf-8"
        )

        report = create_report(self.root, "develop", "a" * 40, baseline)

        self.assertFalse(report["sot_comparison"]["state"] == "drift")
        self.assertFalse(report["material_delta"])

    def test_tracked_only_ai_working_inventory_ignores_untracked_and_submodule_files(
        self,
    ) -> None:
        subprocess.run(["git", "init", "-q"], cwd=self.root, check=True)
        ai_working = self.root / "ai_working"
        ai_working.mkdir()
        tracked = ai_working / "tracked.md"
        tracked.write_text("tracked\n", encoding="utf-8")
        subprocess.run(["git", "add", "ai_working/tracked.md"], cwd=self.root, check=True)
        (ai_working / "untracked.md").write_text("untracked\n", encoding="utf-8")
        subprocess.run(
            [
                "git",
                "update-index",
                "--add",
                "--cacheinfo",
                "160000",
                "a" * 40,
                "ai_working/submodule",
            ],
            cwd=self.root,
            check=True,
        )
        submodule = ai_working / "submodule"
        submodule.mkdir()
        (submodule / "local.txt").write_text("local submodule file\n", encoding="utf-8")

        report = create_report(self.root, "develop", "a" * 40)
        paths = [
            item["path"] for item in report["raw_inputs"]["ai_working"]["files"]
        ]

        self.assertEqual(paths, ["ai_working/tracked.md"])

    def test_source_inventory_ignores_untracked_ignored_and_submodule_files(
        self,
    ) -> None:
        subprocess.run(["git", "init", "-q"], cwd=self.root, check=True)
        tracked_source = self.root / "src" / "alpha" / "alpha.cpp"
        tracked_source.write_text(
            '#include <alpha.hpp>\n#include <untracked.hpp>\n'
            "int alpha() { return 1; }\n",
            encoding="utf-8",
        )
        (self.root / ".gitignore").write_text(
            "src/alpha/ignored.cpp\n", encoding="utf-8"
        )
        (self.root / "include" / "untracked.hpp").write_text(
            "#pragma once\n", encoding="utf-8"
        )
        (self.root / "src" / "alpha" / "untracked.cpp").write_text(
            "int untracked() { return 1; }\n", encoding="utf-8"
        )
        (self.root / "src" / "alpha" / "ignored.cpp").write_text(
            "int ignored() { return 1; }\n", encoding="utf-8"
        )
        untracked_private = self.root / "src" / "private"
        untracked_private.mkdir()
        (untracked_private / "untracked.cpp").write_text(
            "int private_code() { return 1; }\n", encoding="utf-8"
        )
        (self.root / "tests" / "alpha" / "untracked_test.cpp").write_text(
            "TEST(Alpha, Untracked) {}\n", encoding="utf-8"
        )
        submodule = self.root / "src" / "alpha" / "submodule"
        submodule.mkdir()
        (submodule / "local.cpp").write_text(
            "int local() { return 1; }\n", encoding="utf-8"
        )
        subprocess.run(
            [
                "git",
                "update-index",
                "--add",
                "--cacheinfo",
                "160000",
                "a" * 40,
                "src/alpha/submodule",
            ],
            cwd=self.root,
            check=True,
        )
        subprocess.run(
            [
                "git",
                "add",
                ".gitignore",
                "CMakeLists.txt",
                "include/alpha.hpp",
                "src/alpha/alpha.cpp",
                "tests/alpha/CMakeLists.txt",
                "tests/alpha/test_alpha.cpp",
            ],
            cwd=self.root,
            check=True,
        )

        report = create_report(self.root, "develop", "a" * 40)
        module = report["modules"][0]
        source_paths = [record["path"] for record in module["files"]]

        self.assertEqual(
            source_paths,
            ["include/alpha.hpp", "src/alpha/alpha.cpp"],
        )
        self.assertEqual(module["test_sources"]["files"], ["tests/alpha/test_alpha.cpp"])
        self.assertEqual(
            [anchor["provider"] for anchor in module["provider_consumer_anchors"]],
            ["include/alpha.hpp"],
        )

    def test_private_paths_fail_closed(self) -> None:
        private_source = self.root / "src" / "private"
        private_source.mkdir()
        (private_source / "internal.cpp").write_text(
            "int internal() { return 1; }\n", encoding="utf-8"
        )

        with self.assertRaisesRegex(AuditError, "sensitive path component"):
            create_report(self.root, "develop", "a" * 40)

    def test_credential_like_marker_text_fails_closed(self) -> None:
        source = self.root / "src" / "alpha" / "alpha.cpp"
        source.write_text(
            "// TODO: api_key='dummy-secret-value-1234'\n"
            "int alpha() { return 1; }\n",
            encoding="utf-8",
        )

        with self.assertRaisesRegex(AuditError, "credential-like marker text"):
            create_report(self.root, "develop", "a" * 40)

    def test_claim_candidates_keep_readme_changelog_and_roadmap_scopes_separate(
        self,
    ) -> None:
        (self.root / "README.md").write_text(
            "# ThemisDB\nAlpha is available for production use.\n",
            encoding="utf-8",
        )
        (self.root / "CHANGELOG.md").write_text(
            "# Changelog\n- Added alpha in release 1.0.\n",
            encoding="utf-8",
        )
        (self.root / "ROADMAP.md").write_text(
            "# Roadmap\n- Alpha is planned for expansion.\n",
            encoding="utf-8",
        )

        report = create_report(self.root, "develop", "a" * 40)
        candidates = {
            item["path"]: item for item in report["contradiction_candidates"]
        }

        self.assertEqual(
            candidates["README.md"]["claim_scope"], "current_availability"
        )
        self.assertTrue(candidates["README.md"]["contradiction"])
        self.assertEqual(
            candidates["CHANGELOG.md"]["claim_scope"], "historical_release"
        )
        self.assertFalse(candidates["CHANGELOG.md"]["contradiction"])
        self.assertEqual(
            candidates["ROADMAP.md"]["claim_scope"], "planned_target"
        )
        self.assertEqual(
            candidates["ROADMAP.md"]["candidate_classification"],
            "planned_target_never_implementation",
        )

    def test_issue_body_has_fingerprint_and_feedback_guard(self) -> None:
        report = create_report(self.root, "develop", "a" * 40)

        body = render_issue_body(report, "https://example.test/run/1", "python scan")

        self.assertIn(
            f"<!-- agentic-developer-doc-refresh-run:{report['report_fingerprint']} -->",
            body,
        )
        self.assertIn(
            "<!-- agentic-developer-doc-refresh:weekly -->` in the PR body",
            body,
        )
        self.assertIn("Empty function-body candidates", body)
        self.assertIn("Retained Evidence and Suppression Reasons", body)
        self.assertIn("Changed file paths:", body)
        self.assertIn(".github/pull_request_template.md", body)
        self.assertIn(".github/copilot/PR_AI_REPORT_TEMPLATE.md", body)

    def test_module_artifacts_are_review_only_and_separate_from_execution(self) -> None:
        report = create_report(self.root, "develop", "a" * 40)
        output = self.root / "wiki-modules"

        written = write_module_artifacts(report, output)

        self.assertEqual(written, ["alpha"])
        evidence = output / "alpha" / "module_evidence.json"
        summary = output / "alpha" / "module_summary.md"
        gaps = output / "alpha" / "module_gap_report.md"
        doxygen = output / "alpha" / "doxygen_evidence.json"
        self.assertTrue(evidence.is_file())
        self.assertTrue(summary.is_file())
        self.assertTrue(gaps.is_file())
        self.assertTrue(doxygen.is_file())
        evidence_json = json.loads(evidence.read_text(encoding="utf-8"))
        self.assertEqual(
            evidence_json["evidence_states"]["implementation"],
            "candidate-partial",
        )
        self.assertEqual(
            evidence_json["evidence_states"]["execution"],
            "execution-unavailable",
        )
        self.assertEqual(evidence_json["human_review"]["state"], "pending")
        self.assertIn("no release or execution claim", summary.read_text(encoding="utf-8"))
        self.assertIn("source_manifest_sha256", evidence_json["baseline"])
        self.assertIn("previous_source_sha", evidence_json["baseline"])
        self.assertIn("output_routes", evidence_json)

    def test_module_artifact_does_not_promote_unrelated_global_execution(
        self,
    ) -> None:
        evidence = create_report(self.root, "develop", "a" * 40)[
            "execution_evidence"
        ]
        evidence["evidence"]["tests"].update(
            {
                "state": "pass",
                "semantic_fingerprint": "global-tests-pass",
                "platforms": {
                    "linux": {
                        "state": "pass",
                        "metrics": {"test_names": ["module_beta_smoke"]},
                    }
                },
            }
        )
        report = create_report(
            self.root,
            "develop",
            "a" * 40,
            execution_evidence=evidence,
        )
        output = self.root / "wiki-modules"

        write_module_artifacts(report, output)

        module = json.loads(
            (output / "alpha" / "module_evidence.json").read_text(
                encoding="utf-8"
            )
        )
        self.assertEqual(
            module["evidence_states"]["execution"],
            "execution-unavailable",
        )

    def test_module_artifact_preserves_applicable_failed_execution(self) -> None:
        evidence = create_report(self.root, "develop", "a" * 40)[
            "execution_evidence"
        ]
        evidence["evidence"]["tests"].update(
            {
                "state": "fail",
                "semantic_fingerprint": "alpha-tests-fail",
                "platforms": {
                    "linux": {
                        "state": "fail",
                        "metrics": {"test_names": ["module_alpha_smoke"]},
                    }
                },
            }
        )
        report = create_report(
            self.root,
            "develop",
            "a" * 40,
            execution_evidence=evidence,
        )
        output = self.root / "wiki-modules"

        write_module_artifacts(report, output)

        module = json.loads(
            (output / "alpha" / "module_evidence.json").read_text(
                encoding="utf-8"
            )
        )
        self.assertEqual(module["evidence_states"]["execution"], "executed-fail")

    def test_module_artifact_preserves_global_stale_and_failed_domain_state(
        self,
    ) -> None:
        evidence = create_report(self.root, "develop", "a" * 40)[
            "execution_evidence"
        ]
        evidence["evidence"]["tests"]["state"] = "stale"
        evidence["evidence"]["coverage"]["state"] = "fail"
        report = create_report(
            self.root,
            "develop",
            "a" * 40,
            execution_evidence=evidence,
        )
        output = self.root / "wiki-modules"

        write_module_artifacts(report, output)

        module = json.loads(
            (output / "alpha" / "module_evidence.json").read_text(
                encoding="utf-8"
            )
        )
        self.assertEqual(module["evidence_states"]["execution"], "execution-stale")
        self.assertEqual(
            module["evidence_states"]["coverage"],
            "coverage-below-threshold",
        )
        self.assertEqual(
            module["evidence_attribution"]["execution"],
            "global-domain-state",
        )

    def test_tracked_symlink_is_rejected_from_source_inventory(self) -> None:
        target = self.root / "outside.cpp"
        target.write_text("int outside() { return 1; }\n", encoding="utf-8")
        link = self.root / "src" / "alpha" / "linked.cpp"
        try:
            link.symlink_to(target)
        except OSError as exc:
            self.skipTest(f"symlink creation unavailable: {exc}")

        with self.assertRaisesRegex(AuditError, "tracked symlink"):
            create_report(self.root, "develop", "a" * 40)

    def test_tracked_cmake_symlink_is_rejected(self) -> None:
        target = self.root / "outside.cmake"
        target.write_text("set(ALPHA_EXTERNAL ON)\n", encoding="utf-8")
        cmake_dir = self.root / "cmake"
        cmake_dir.mkdir()
        link = cmake_dir / "external.cmake"
        try:
            link.symlink_to(target)
        except OSError as exc:
            self.skipTest(f"symlink creation unavailable: {exc}")

        with patch.dict(os.environ, {"THEMIS_AUDIT_ALLOW_NON_GIT_FIXTURE": "1"}):
            with self.assertRaisesRegex(AuditError, "tracked symlink"):
                create_report(self.root, "develop", "a" * 40)

    def test_wiki_aggregates_are_review_only(self) -> None:
        report = create_report(self.root, "develop", "a" * 40)
        modules = self.root / "wiki-modules"
        aggregates = self.root / "wiki-aggregates"
        write_module_artifacts(report, modules)

        written = write_wiki_aggregate_artifacts(
            report,
            modules,
            aggregates,
        )

        self.assertIn("SOURCE_MANIFEST.json", written)
        self.assertIn("WIKI_STATUS.json", written)
        self.assertIn("WIKI_DELTA_REPORT.md", written)
        manifest = json.loads(
            (aggregates / "SOURCE_MANIFEST.json").read_text(encoding="utf-8")
        )
        status = json.loads(
            (aggregates / "WIKI_STATUS.json").read_text(encoding="utf-8")
        )
        self.assertEqual(manifest["source_sha"], "a" * 40)
        self.assertEqual(status["human_review"], "pending")

    def test_promotes_candidate_only_with_human_metadata(self) -> None:
        candidate = self.root / "candidate.json"
        canonical = self.root / "IMPLEMENTATION_AUDIT.json"
        candidate.write_text(
            json.dumps({
                "schema_version": 3,
                "baseline_mode": "bootstrap",
                "source_sha": "a" * 40,
                "target_branch": "develop",
                "human_review": {"state": "pending", "reviewer": None},
            }),
            encoding="utf-8",
        )

        promoted = promote_candidate(
            candidate,
            canonical,
            "maintainer",
            "2026-12-12T11:00:00Z",
            "makr-code/ThemisDB#123",
        )

        self.assertEqual(promoted["baseline_mode"], "approved")
        self.assertEqual(promoted["human_review"]["reviewer"], "maintainer")
        self.assertEqual(promoted["human_review"]["merged_pr"], "makr-code/ThemisDB#123")
        self.assertEqual(
            json.loads(canonical.read_text(encoding="utf-8"))["human_review"]["state"],
            "approved",
        )

    def test_promotes_successor_candidate_against_current_canonical(self) -> None:
        candidate = self.root / "candidate.json"
        canonical = self.root / "IMPLEMENTATION_AUDIT.json"
        canonical.write_text(
            json.dumps(
                {
                    "schema_version": 3,
                    "baseline_mode": "approved",
                    "source_sha": "a" * 40,
                    "target_branch": "develop",
                    "report_fingerprint": "baseline-1",
                    "human_review": {
                        "state": "approved",
                        "reviewer": "maintainer",
                        "approved_at": "2026-12-12T10:00:00Z",
                        "merged_pr": "makr-code/ThemisDB#100",
                    },
                }
            ),
            encoding="utf-8",
        )
        candidate.write_text(
            json.dumps(
                {
                    "schema_version": 3,
                    "baseline_mode": "approved",
                    "source_sha": "b" * 40,
                    "target_branch": "develop",
                    "previous_report_fingerprint": "baseline-1",
                    "human_review": {"state": "pending", "reviewer": None},
                }
            ),
            encoding="utf-8",
        )

        promote_candidate(
            candidate,
            canonical,
            "maintainer",
            "2026-12-12T11:00:00Z",
            "makr-code/ThemisDB#123",
        )

        self.assertEqual(
            json.loads(canonical.read_text(encoding="utf-8"))[
                "previous_report_fingerprint"
            ],
            "baseline-1",
        )

    def test_promotion_refreshes_reviewed_document_baseline(self) -> None:
        subprocess.run(["git", "init", "-q"], cwd=self.root, check=True)
        subprocess.run(
            ["git", "config", "user.email", "test@example.invalid"],
            cwd=self.root,
            check=True,
        )
        subprocess.run(
            ["git", "config", "user.name", "Test"],
            cwd=self.root,
            check=True,
        )
        subprocess.run(["git", "add", "."], cwd=self.root, check=True)
        subprocess.run(
            ["git", "commit", "-q", "-m", "fixture baseline"],
            cwd=self.root,
            check=True,
        )
        candidate = self.root / "candidate.json"
        canonical = self.root / "IMPLEMENTATION_AUDIT.json"
        report = create_report(self.root, "develop", "a" * 40)
        candidate.write_text(json.dumps(report), encoding="utf-8")
        docs = self.root / "docs"
        docs.mkdir()
        (docs / "current.md").write_text("# Current\n", encoding="utf-8")
        subprocess.run(["git", "add", "."], cwd=self.root, check=True)
        subprocess.run(
            ["git", "commit", "-q", "-m", "reviewed docs"],
            cwd=self.root,
            check=True,
        )

        promote_candidate(
            candidate,
            canonical,
            "maintainer",
            "2026-12-12T11:00:00Z",
            "makr-code/ThemisDB#123",
            self.root,
        )

        approved = load_baseline(canonical)
        refreshed = create_report(
            self.root,
            "develop",
            "a" * 40,
            approved,
        )
        self.assertFalse(refreshed["material_delta"])
        self.assertIn(
            "docs/current.md",
            [item["path"] for item in approved["sot_inventory"]["files"]],
        )

    def test_acceptance_uses_only_applicable_execution_domains(self) -> None:
        (self.root / "src" / "alpha" / "alpha.cpp").write_text(
            "#include <alpha.hpp>\nint alpha() { return 1; }\n",
            encoding="utf-8",
        )
        evidence = create_report(self.root, "develop", "a" * 40)[
            "execution_evidence"
        ]
        evidence["evidence"]["tests"].update(
            {
                "state": "pass",
                "claim_eligible": True,
                "semantic_fingerprint": "passing-alpha-tests",
                "platforms": {
                    "linux": {
                        "state": "pass",
                        "metrics": {"test_names": ["module_alpha_smoke"]},
                    }
                },
            }
        )
        baseline = create_report(
            self.root,
            "develop",
            "a" * 40,
            execution_evidence=evidence,
        )

        current = create_report(
            self.root,
            "develop",
            "a" * 40,
            baseline=baseline,
            execution_evidence=evidence,
        )

        transition = current["temporal_transitions"]["modules"]["alpha"]
        self.assertEqual(transition["current_state"], "accepted")
        self.assertEqual(transition["accepted_execution_domains"], ["tests"])

    def test_ctest_summary_producer_emits_consumer_contract(self) -> None:
        junit = self.root / "ctest-results.xml"
        junit.write_text(
            '<testsuites><testsuite><testcase name="module_alpha_smoke"/>'
            "</testsuite></testsuites>",
            encoding="utf-8",
        )

        summary, valid = _summarize(
            [{"name": "module_alpha_smoke", "properties": []}],
            junit,
            {"alpha"},
            platform="Gate: Mainline Linux CTest",
            commit_sha="a" * 40,
            workflow_run_url="https://github.example/actions/runs/1",
            run_attempt=2,
            build_profile={
                "CMAKE_GENERATOR": "Ninja",
                "THEMIS_BUILD_TESTS": "ON",
                "THEMIS_BUILD_BENCHMARKS": "OFF",
            },
        )

        self.assertTrue(valid)
        self.assertIn("- **Run attempt:** 2", summary)
        self.assertIn(
            "- **Target scope:** full enabled CTest inventory",
            summary,
        )
        self.assertIn(
            '"CMAKE_GENERATOR": "Ninja"',
            summary,
        )

    def test_baseline_requires_human_approval_and_merged_pr(self) -> None:
        baseline_path = self.root / "audit.json"
        baseline = {
            "schema_version": 3,
            "source_sha": "a" * 40,
            "target_branch": "develop",
            "human_review": {"state": "pending", "reviewer": None},
        }
        baseline_path.write_text(json.dumps(baseline), encoding="utf-8")

        with self.assertRaisesRegex(AuditError, "human approval"):
            load_baseline(baseline_path)

        baseline["human_review"] = {
            "state": "approved",
            "reviewer": "maintainer",
            "approved_at": "2026-12-12T09:00:00Z",
            "merged_pr": "makr-code/ThemisDB#123",
        }
        baseline_path.write_text(json.dumps(baseline), encoding="utf-8")

        self.assertEqual(load_baseline(baseline_path), baseline)

    def test_source_sha_must_be_full_length(self) -> None:
        with self.assertRaisesRegex(AuditError, "full 40-character SHA"):
            resolve_source_sha(self.root, "abcdef0")

    def test_supplied_source_sha_ignores_untracked_but_rejects_tracked_changes(
        self,
    ) -> None:
        subprocess.run(["git", "init", "-q"], cwd=self.root, check=True)
        subprocess.run(
            ["git", "config", "user.email", "test@example.invalid"],
            cwd=self.root,
            check=True,
        )
        subprocess.run(
            ["git", "config", "user.name", "Test"],
            cwd=self.root,
            check=True,
        )
        subprocess.run(["git", "add", "."], cwd=self.root, check=True)
        subprocess.run(
            ["git", "commit", "-q", "-m", "fixture"],
            cwd=self.root,
            check=True,
        )
        head = subprocess.run(
            ["git", "rev-parse", "HEAD"],
            cwd=self.root,
            check=True,
            capture_output=True,
            text=True,
        ).stdout.strip()

        with self.assertRaisesRegex(AuditError, "does not equal checked-out HEAD"):
            resolve_source_sha(self.root, "b" * 40)
        (self.root / "src" / "alpha" / "dirty.cpp").write_text(
            "int dirty() { return 1; }\n", encoding="utf-8"
        )
        self.assertEqual(resolve_source_sha(self.root, head), head)
        tracked_source = self.root / "src" / "alpha" / "alpha.cpp"
        tracked_source.write_text(
            tracked_source.read_text(encoding="utf-8") + "\n// changed\n",
            encoding="utf-8",
        )
        with self.assertRaisesRegex(
            AuditError, "tracked relevant worktree is dirty"
        ):
            resolve_source_sha(self.root, head)

        subprocess.run(
            ["git", "restore", "src/alpha/alpha.cpp"],
            cwd=self.root,
            check=True,
        )
        (self.root / "AUDIT.md").write_text("dirty navigation\n", encoding="utf-8")
        subprocess.run(["git", "add", "AUDIT.md"], cwd=self.root, check=True)
        subprocess.run(
            ["git", "commit", "-q", "-m", "add audit pointer"],
            cwd=self.root,
            check=True,
        )
        head_with_audit = subprocess.run(
            ["git", "rev-parse", "HEAD"],
            cwd=self.root,
            check=True,
            capture_output=True,
            text=True,
        ).stdout.strip()
        (self.root / "AUDIT.md").write_text(
            "dirty navigation changed\n", encoding="utf-8"
        )
        with self.assertRaisesRegex(AuditError, "tracked relevant worktree is dirty"):
            resolve_source_sha(self.root, head_with_audit)


if __name__ == "__main__":
    unittest.main()
