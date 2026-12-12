import importlib.util
import json
import sys
import tempfile
import unittest
from pathlib import Path


_SCRIPT = Path(__file__).parent.parent / "scripts" / "ai-dev-llm-wiki-sync.py"


def _load_module():
    spec = importlib.util.spec_from_file_location("ai_dev_llm_wiki_sync", _SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec and spec.loader
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


class CuratedModuleIndexTests(unittest.TestCase):
    def test_curated_module_contexts_are_kept_in_generated_indexes(self):
        wiki_sync = _load_module()

        index = wiki_sync.render_index([], "2026-10-31T00:00:00+00:00", False, "digest")
        modules = wiki_sync.render_modules_and_apis(Path(__file__).parent.parent, [])

        self.assertIn("[IMPORTERS.md](IMPORTERS.md)", index)
        self.assertIn(
            "[DEVELOPER_DOC_REFRESH_CONTRACT.md](DEVELOPER_DOC_REFRESH_CONTRACT.md)",
            index,
        )
        self.assertIn("[Analytics module context](ANALYTICS.md)", index)
        self.assertIn("[UPDATES.md](UPDATES.md)", index)
        self.assertIn("[PROCESS.md](PROCESS.md)", index)
        self.assertIn("[AQL module context](AQL.md)", index)
        self.assertIn(
            "[Provider/Consumer Wiring Gaps](../../src/PROVIDER_CONSUMER_WIRING_GAPS.md)",
            index,
        )
        self.assertIn("[VECTOR_WRITE_VALIDATION.md](VECTOR_WRITE_VALIDATION.md)", index)
        self.assertIn("[Graph module context](GRAPH.md)", index)
        self.assertIn("[Ethics AI module context](ETHICS_AI.md)", index)
        self.assertIn("[LLM Agent Skills context](LLM_SKILLS.md)", index)
        self.assertIn("[LLM-L-Wiki context](LLM_L_WIKI.md)", index)
        self.assertIn("[Excerpt module context](EXCERPT.md)", index)
        self.assertIn("must not redefine project status", index)
        self.assertIn("[AQL module context](AQL.md)", modules)
        self.assertIn("[Analytics module context](ANALYTICS.md)", modules)
        self.assertIn(
            "[Provider/Consumer Wiring Gaps](../../src/PROVIDER_CONSUMER_WIRING_GAPS.md)",
            modules,
        )
        self.assertIn("[Graph module context](GRAPH.md)", modules)
        self.assertIn("[Ethics AI module context](ETHICS_AI.md)", modules)
        self.assertIn("[LLM Agent Skills context](LLM_SKILLS.md)", modules)
        self.assertIn("[LLM-L-Wiki context](LLM_L_WIKI.md)", modules)
        self.assertIn("[Excerpt module context](EXCERPT.md)", modules)
        self.assertIn("[Importer module context](IMPORTERS.md)", modules)
        self.assertIn("[Updates module context](UPDATES.md)", modules)
        self.assertIn("[Process module context](PROCESS.md)", modules)
        self.assertIn("[Ethics AI module context](ETHICS_AI.md)", modules)
        self.assertIn("[DISTRIBUTED_TENSOR.md](DISTRIBUTED_TENSOR.md)", index)
        self.assertIn("[TENSOR_DREAM_MODE.md](TENSOR_DREAM_MODE.md)", index)
        self.assertIn("[MAINTENANCE.md](MAINTENANCE.md)", index)
        self.assertIn("[AI_WORKING.md](AI_WORKING.md)", index)
        self.assertIn("[Maintenance module context](MAINTENANCE.md)", modules)
        self.assertIn("[ai_working module context](AI_WORKING.md)", modules)
        self.assertIn("[Vector write validation](VECTOR_WRITE_VALIDATION.md)", modules)
        self.assertIn("AI_Used: true", index)
        self.assertIn("[Distributed tensor module context](DISTRIBUTED_TENSOR.md)", modules)
        self.assertIn(
            "[Tensor Dream-Mode context](TENSOR_DREAM_MODE.md) — candidate provenance and backend persistence, atomic duplicate rejection, logical isolation, and evidence limits.",
            modules,
        )
        self.assertIn("[Temporal module context](TEMPORAL.md)", modules)
        self.assertIn("[Storage module context](STORAGE.md)", modules)
        self.assertIn("[Encrypted user storage module context](USER_STORAGE_ENCRYPTED.md)", modules)
        self.assertIn("AI_Used: true", modules)

    def test_ops_render_preserves_curated_sections_around_generated_inventory(self):
        wiki_sync = _load_module()

        with tempfile.TemporaryDirectory() as temp_dir:
            repo_root = Path(temp_dir)
            ops_path = repo_root / wiki_sync.OPS_MD
            ops_path.parent.mkdir(parents=True)
            ops_path.write_text(
                "\n".join(
                    [
                        "---",
                        'Last Updated: "2026-11-11"',
                        "---",
                        "# Developer LLM Wiki — Build/Test/CI/Operations",
                        "",
                        "Datum: 2026-11-11",
                        "Status: Active",
                        "",
                        "## Curated operational contract",
                        "",
                        "Manual guidance before generated inventory.",
                        "",
                        "## .github/workflows/example.yml",
                        "- Kategorie: build_test_ci",
                        "- Hash: `old-hash`",
                        "",
                        "## Curated follow-up evidence",
                        "",
                        "Manual guidance after generated inventory.",
                        "",
                    ]
                ),
                encoding="utf-8",
            )
            entry = wiki_sync.SourceEntry(
                path=".github/workflows/example.yml",
                category="build_test_ci",
                size=1,
                sha256="current-hash",
                modified_utc="2026-11-12T00:00:00+00:00",
            )

            rendered = wiki_sync.render_ops(repo_root, [entry])

        self.assertIn("## Curated operational contract", rendered)
        self.assertIn("Manual guidance before generated inventory.", rendered)
        self.assertIn("## Curated follow-up evidence", rendered)
        self.assertIn("Manual guidance after generated inventory.", rendered)
        self.assertIn("## .github/workflows/example.yml", rendered)
        self.assertIn("`current-hash`", rendered)
        self.assertLess(
            rendered.index("## Curated operational contract"),
            rendered.index("## .github/workflows/example.yml"),
        )
        self.assertLess(
            rendered.index("## Curated follow-up evidence"),
            rendered.index("## .github/workflows/example.yml"),
        )

    def test_module_render_preserves_curated_grpc_and_mcp_contexts(self):
        wiki_sync = _load_module()

        with tempfile.TemporaryDirectory() as temp_dir:
            repo_root = Path(temp_dir)
            modules_path = repo_root / wiki_sync.MODULES_MD
            modules_path.parent.mkdir(parents=True)
            modules_path.write_text(
                "\n".join(
                    [
                        "# Developer LLM Wiki — Modules and APIs",
                        "",
                        "## Curated module contexts",
                        "",
                        "### Built-in gRPC query/search authorization",
                        "",
                        "Current gRPC evidence must survive regeneration.",
                        "Read-only inventory keeps all owner claims unresolved.",
                        "",
                        "### MCP runtime and interoperability",
                        "",
                        "Current MCP evidence must survive regeneration.",
                        "",
                        "## include/example.h",
                        "- Kategorie: modules_and_api",
                        "- Stale generated content must not be copied as curated context.",
                        "",
                    ]
                ),
                encoding="utf-8",
            )
            entry = wiki_sync.SourceEntry(
                path="include/example.h",
                category="modules_and_api",
                size=1,
                sha256="current-hash",
                modified_utc="2026-11-27T00:00:00+00:00",
            )

            rendered = wiki_sync.render_modules_and_apis(repo_root, [entry])
            modules_path.write_text(rendered, encoding="utf-8")
            rerendered = wiki_sync.render_modules_and_apis(repo_root, [entry])

        self.assertIn("### MCP runtime and interoperability", rendered)
        self.assertIn("Current MCP evidence must survive regeneration.", rendered)
        self.assertIn(
            "### Built-in gRPC query/search authorization", rendered
        )
        self.assertIn(
            "Current gRPC evidence must survive regeneration.", rendered
        )
        self.assertIn(
            "Read-only inventory keeps all owner claims unresolved.", rendered
        )
        self.assertLess(
            rendered.index("Current MCP evidence must survive regeneration."),
            rendered.index("## include/example.h"),
        )
        self.assertLess(
            rendered.index("Current gRPC evidence must survive regeneration."),
            rendered.index("## include/example.h"),
        )
        self.assertEqual(rendered.count("## include/example.h"), 1)
        self.assertNotIn(
            "Stale generated content must not be copied as curated context.",
            rendered,
        )
        self.assertEqual(rendered.count("### MCP runtime and interoperability"), 1)
        self.assertEqual(rendered, rerendered)

    def test_output_link_validation_ignores_markdown_fragments(self):
        wiki_sync = _load_module()

        with tempfile.TemporaryDirectory() as temp_dir:
            repo_root = Path(temp_dir)
            wiki_dir = repo_root / "ai_context" / "developer_llm_wiki"
            wiki_dir.mkdir(parents=True)
            target = repo_root / "docs" / "operations" / "runbook.md"
            target.parent.mkdir(parents=True)
            target.write_text("# Runbook\n\n## Troubleshooting\n", encoding="utf-8")
            output = wiki_dir / "BUILD_TEST_CI_AND_OPERATIONS.md"
            output.write_text(
                "[Valid link](../../docs/operations/runbook.md#troubleshooting)\n",
                encoding="utf-8",
            )

            findings = wiki_sync.validate_outputs(repo_root, [output], [])

        self.assertEqual(findings, [])

    def test_previous_source_manifest_is_used_for_delta(self):
        wiki_sync = _load_module()

        with tempfile.TemporaryDirectory() as temp_dir:
            status_path = Path(temp_dir) / "WIKI_STATUS.json"
            status_path.write_text('{"source_count": 1}', encoding="utf-8")
            (Path(temp_dir) / "SOURCE_MANIFEST.json").write_text(
                json.dumps(
                    {
                        "sources": [
                            {"path": "src/updates/README.md", "sha256": "old-hash"}
                        ]
                    }
                ),
                encoding="utf-8",
            )

            previous = wiki_sync.load_previous_status(status_path)
            delta = wiki_sync.build_delta(
                previous,
                [
                    wiki_sync.SourceEntry(
                        path="src/updates/README.md",
                        category="modules_and_api",
                        size=1,
                        sha256="new-hash",
                        modified_utc="2026-10-31T00:00:00+00:00",
                    ),
                    wiki_sync.SourceEntry(
                        path="src/updates/API.md",
                        category="modules_and_api",
                        size=1,
                        sha256="added-hash",
                        modified_utc="2026-10-31T00:00:00+00:00",
                    ),
                ],
            )

        self.assertEqual(delta["added"], ["src/updates/API.md"])
        self.assertEqual(delta["removed"], [])
        self.assertEqual(delta["changed"], ["src/updates/README.md"])

    def test_source_scan_excludes_generated_wiki_but_keeps_curated_pages(self):
        wiki_sync = _load_module()

        with tempfile.TemporaryDirectory() as temp_dir:
            repo_root = Path(temp_dir)
            wiki_dir = repo_root / "ai_context" / "developer_llm_wiki"
            wiki_dir.mkdir(parents=True)
            for name in (
                "INDEX.md",
                "MODULES_AND_APIS.md",
                "BUILD_TEST_CI_AND_OPERATIONS.md",
                "GOVERNANCE_AND_ROADMAP.md",
                "WIKI_DELTA_REPORT.md",
                "LLM_SKILLS.md",
                "LLM_L_WIKI.md",
                "AQL.md",
                "GRAPH.md",
                "ETHICS_AI.md",
                "IMPORTERS.md",
                "UPDATES.md",
                "DISTRIBUTED_TENSOR.md",
                "PROCESS.md",
                "MAINTENANCE.md",
                "AI_WORKING.md",
                "TEMPORAL.md",
                "STORAGE.md",
                "USER_STORAGE_ENCRYPTED.md",
                "VECTOR_WRITE_VALIDATION.md",
                "ANALYTICS.md",
                ".tmp_issue_example.md",
            ):
                (wiki_dir / name).write_text(f"# {name}\n", encoding="utf-8")

            sources = wiki_sync.collect_sources(repo_root, full_sync=True)

        source_paths = {source.path for source in sources}
        self.assertEqual(
            source_paths,
            {
                "ai_context/developer_llm_wiki/IMPORTERS.md",
                "ai_context/developer_llm_wiki/AQL.md",
                "ai_context/developer_llm_wiki/GRAPH.md",
                "ai_context/developer_llm_wiki/ETHICS_AI.md",
                "ai_context/developer_llm_wiki/UPDATES.md",
                "ai_context/developer_llm_wiki/DISTRIBUTED_TENSOR.md",
                "ai_context/developer_llm_wiki/PROCESS.md",
                "ai_context/developer_llm_wiki/MAINTENANCE.md",
                "ai_context/developer_llm_wiki/AI_WORKING.md",
                "ai_context/developer_llm_wiki/TEMPORAL.md",
                "ai_context/developer_llm_wiki/STORAGE.md",
                "ai_context/developer_llm_wiki/USER_STORAGE_ENCRYPTED.md",
                "ai_context/developer_llm_wiki/VECTOR_WRITE_VALIDATION.md",
                "ai_context/developer_llm_wiki/ANALYTICS.md",
                "ai_context/developer_llm_wiki/LLM_SKILLS.md",
                "ai_context/developer_llm_wiki/LLM_L_WIKI.md",
            },
        )

    def test_full_and_incremental_scans_use_the_same_source_set(self):
        wiki_sync = _load_module()

        with tempfile.TemporaryDirectory() as temp_dir:
            repo_root = Path(temp_dir)
            (repo_root / "src" / "module" / "nested").mkdir(parents=True)
            (repo_root / "src" / "module" / "API.md").write_text(
                "# API\n", encoding="utf-8"
            )
            (repo_root / "src" / "module" / "nested" / "ARCHITECTURE.md").write_text(
                "# Architecture\n", encoding="utf-8"
            )
            (repo_root / "src" / "module" / "source.cpp").write_text(
                "// Not a wiki source\n", encoding="utf-8"
            )

            full_sources = wiki_sync.collect_sources(repo_root, full_sync=True)
            incremental_sources = wiki_sync.collect_sources(
                repo_root, full_sync=False
            )

        full_paths = {source.path for source in full_sources}
        incremental_paths = {source.path for source in incremental_sources}
        self.assertEqual(full_paths, incremental_paths)
        self.assertEqual(
            full_paths,
            {
                "src/module/API.md",
                "src/module/nested/ARCHITECTURE.md",
            },
        )

    def test_source_scan_preserves_timestamp_for_unchanged_content(self):
        wiki_sync = _load_module()

        with tempfile.TemporaryDirectory() as temp_dir:
            repo_root = Path(temp_dir)
            source = repo_root / "ai_context" / "maintenance.md"
            source.parent.mkdir(parents=True)
            source.write_text("# Maintenance\n", encoding="utf-8")
            content_hash = wiki_sync.hashlib.sha256(source.read_bytes()).hexdigest()
            manifest_path = repo_root / wiki_sync.SOURCES_JSON
            manifest_path.parent.mkdir(parents=True)
            manifest_path.write_text(
                json.dumps(
                    {
                        "sources": [
                            {
                                "path": "ai_context/maintenance.md",
                                "size": source.stat().st_size,
                                "sha256": content_hash,
                                "modified_utc": "2026-10-30T12:00:00+00:00",
                            }
                        ]
                    }
                ),
                encoding="utf-8",
            )

            unchanged = wiki_sync.collect_sources(repo_root, full_sync=False)
            self.assertEqual(
                unchanged[0].modified_utc, "2026-10-30T12:00:00+00:00"
            )

            source.write_text("# Maintenance updated\n", encoding="utf-8")
            changed = wiki_sync.collect_sources(repo_root, full_sync=False)
            self.assertNotEqual(
                changed[0].modified_utc, "2026-10-30T12:00:00+00:00"
            )


if __name__ == "__main__":
    unittest.main()
