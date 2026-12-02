import importlib.util
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parent.parent


def _load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"Unable to load module from {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


generator = _load_module(
    "themis_architecture_generator",
    REPO_ROOT / "tools" / "architecture-generator" / "generate_architecture.py",
)
validator = _load_module(
    "themis_architecture_validator",
    REPO_ROOT / "tools" / "architecture-generator" / "validate_architecture.py",
)


class ArchitectureGeneratorSchemaTests(unittest.TestCase):
    def test_ai_working_inventory_excludes_untracked_artifacts_and_hashes(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            repo_root = Path(temp_dir)
            working_dir = repo_root / "ai_working"
            working_dir.mkdir()
            tracked_file = working_dir / "WAVE_TRACKED.md"
            untracked_file = working_dir / "LOCAL_PRIVATE_NOTE.md"
            tracked_file.write_text("tracked evidence", encoding="utf-8")
            untracked_file.write_text("local-only content", encoding="utf-8")
            subprocess.run(
                ["git", "-C", str(repo_root), "init", "-q"],
                check=True,
                capture_output=True,
            )
            subprocess.run(
                ["git", "-C", str(repo_root), "add", "--", "ai_working/WAVE_TRACKED.md"],
                check=True,
                capture_output=True,
            )

            artifacts = generator._parse_ai_working(repo_root)
            hash_before = generator._compute_source_hashes(repo_root)["ai_working/"]
            untracked_file.write_text("changed local-only content", encoding="utf-8")
            hash_after = generator._compute_source_hashes(repo_root)["ai_working/"]

        self.assertEqual([artifact["name"] for artifact in artifacts], ["WAVE_TRACKED.md"])
        self.assertEqual(hash_before, hash_after)

    def test_generated_model_separates_developer_wiki_from_runtime_module(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            repo_root = Path(temp_dir)
            wiki_dir = repo_root / "ai_context" / "developer_llm_wiki"
            wiki_dir.mkdir(parents=True)
            (repo_root / "ai_context" / "MODULES_AND_NAMESPACES.md").write_text(
                "| **llm** | `themis::llm` | **T3** | Inference | — | |\n"
                "| **llm_wiki** | `themis::plugins::llm_wiki` | **T3** | "
                "Runtime knowledge module | — | 🔒 |\n",
                encoding="utf-8",
            )
            (wiki_dir / "WIKI_STATUS.json").write_text(
                json.dumps(
                    {
                        "source_count": 7,
                        "generated_at": "2026-12-02T00:00:00+00:00",
                        "source_hash": "wiki-hash",
                    }
                ),
                encoding="utf-8",
            )
            (wiki_dir / "MODULES_AND_APIS.md").write_text(
                "## include/llm/\n## src/llm/\n",
                encoding="utf-8",
            )
            (wiki_dir / "GOVERNANCE_AND_ROADMAP.md").write_text(
                "# Developer Wiki\n\n## Governance\n",
                encoding="utf-8",
            )

            model = generator.build_architecture_model(repo_root)
            markdown = generator.render_markdown(model)

        self.assertEqual(model["schema_version"], "2.0.0")
        self.assertEqual(model["developer_wiki"]["source_count"], 7)
        self.assertEqual(model["developer_wiki"]["module_api_count"], 2)
        self.assertNotIn("llm_wiki", model)
        self.assertIn(
            "llm_wiki",
            {module["name"] for module in model["modules"]},
        )
        self.assertIn("### Developer Wiki", markdown)
        self.assertIn("| Developer Wiki source files | 7 |", markdown)
        self.assertNotIn("| LLM Wiki source files |", markdown)

    def test_validator_rejects_v1_llm_wiki_metadata_shape(self):
        model = {
            "schema_version": "2.0.0",
            "generated_at": "2026-12-02T00:00:00+00:00",
            "generator": "tools/architecture-generator/generate_architecture.py",
            "source_hashes": {"ROADMAP.md": "sha256"},
            "modules": [
                {
                    "name": "core",
                    "namespace": "themis::core",
                    "tier": "T0",
                    "purpose": "Core",
                    "src_path": "src/core/",
                }
            ],
            "tier_summary": {"T0": ["core"]},
            "relationships": [
                {
                    "from": "core",
                    "to": "base",
                    "label": "uses",
                    "type": "dependency",
                }
            ],
            "developer_wiki": {},
            "ai_working_artifacts": [],
            "documentation_sources": [],
            "statistics": {"total_modules": 1, "total_relationships": 1},
        }

        with tempfile.TemporaryDirectory() as temp_dir:
            model_path = Path(temp_dir) / "architecture.json"
            model_path.write_text(json.dumps(model), encoding="utf-8")
            self.assertEqual(validator.validate_json(model_path), [])

            model["schema_version"] = "1.0.0"
            model["llm_wiki"] = model.pop("developer_wiki")
            model_path.write_text(json.dumps(model), encoding="utf-8")
            errors = validator.validate_json(model_path)

        self.assertIn("Missing top-level key: 'developer_wiki'", errors)
        self.assertTrue(any("Unsupported schema_version" in error for error in errors))


if __name__ == "__main__":
    unittest.main()
