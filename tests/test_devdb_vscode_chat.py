import contextlib
import io
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch


TOOLS = Path(__file__).resolve().parents[1] / "tools" / "themisdb-devdb-mcp"
sys.path.insert(0, str(TOOLS))
import import_reviewed_chat as reviewed
import prepare_vscode_chat as prepare


def export(requests):
    return json.dumps({"responderUsername": "Copilot", "requests": requests}).encode()


class VscodeChatPreparationTests(unittest.TestCase):
    def test_selected_export_finds_only_explicit_same_repository_urls(self):
        data = export([{
            "message": {"text": "PRIVATE https://github.com/makr-code/ThemisDB/issues/66 "
                                "https://github.com/other/repo/issues/1"},
            "response": [{"value": "https://github.com/makr-code/ThemisDB/pull/67"},
                         {"kind": "toolInvocation", "text": "https://github.com/makr-code/ThemisDB/pull/68"}]
        }])
        with patch.object(Path, "open", return_value=io.BytesIO(data)):
            count, refs, truncated = prepare.inspect_export("selected.json")
        self.assertEqual((count, refs, truncated), (1, ["issue:66", "pr:67"], False))

    def test_rejects_malformed_or_ambiguous_input(self):
        invalid = [
            b'{"responderUsername":"x","requests":[],"requests":[]}',
            b"\xff",
            b"x" * (prepare.MAX_EXPORT_BYTES + 1),
            export([{"message": {"text": 12}}]),
            export([{"message": "hello", "response": {}}]),
            json.dumps({"requests": []}).encode(),
        ]
        for raw in invalid:
            with self.subTest(case=raw[:60]), patch.object(Path, "open", return_value=io.BytesIO(raw)):
                with self.assertRaises(reviewed.ImportError):
                    prepare.inspect_export("selected.json")

    def test_suggestions_are_bounded_and_do_not_create_verified_links(self):
        text = " ".join(
            f"https://github.com/makr-code/ThemisDB/issues/{n}"
            for n in range(1, prepare.MAX_SUGGESTIONS + 3)
        )
        with patch.object(Path, "open", return_value=io.BytesIO(export([{"message": text}]))):
            _, refs, truncated = prepare.inspect_export("selected.json")
        self.assertEqual(len(refs), prepare.MAX_SUGGESTIONS)
        self.assertTrue(truncated)

    def test_draft_requires_review_and_existing_files_are_never_overwritten(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "chat.json"
            target = Path(directory) / "review.json"
            source.write_bytes(export([{"message": {"text":
                "SECRET https://github.com/makr-code/ThemisDB/issues/66"}}]))
            args = ["--input", str(source), "--output", str(target),
                    "--reviewed-id", "selected-1", "--created-at", "2026-11-28T15:00:00Z"]
            output, errors = io.StringIO(), io.StringIO()
            with contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors), \
                    patch("urllib.request.urlopen", side_effect=AssertionError("network used")):
                self.assertEqual(prepare.main(args), 0)
                self.assertEqual(prepare.main(args), 1)
            self.assertNotIn("SECRET", output.getvalue() + errors.getvalue())
            draft = json.loads(target.read_text(encoding="utf-8"))
            self.assertEqual(draft["summary"], "")
            self.assertEqual(draft["refs"], [])
            with self.assertRaises(reviewed.ImportError):
                reviewed.load_document(str(target))
            draft["summary"] = "Human-reviewed and redacted summary."
            draft["refs"] = ["issue:66"]
            target.write_text(json.dumps(draft), encoding="utf-8")
            self.assertEqual(reviewed.load_document(str(target))["refs"], ["issue:66"])

    def test_invalid_identity_does_not_create_draft(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "chat.json"
            target = Path(directory) / "review.json"
            source.write_bytes(export([]))
            with contextlib.redirect_stderr(io.StringIO()):
                code = prepare.main(["--input", str(source), "--output", str(target),
                                     "--reviewed-id", "../unsafe", "--created-at", "invalid"])
            self.assertEqual(code, 1)
            self.assertFalse(target.exists())

    def test_command_line_draft_then_reviewed_import_dry_run(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "chat.json"
            target = Path(directory) / "review.json"
            source.write_bytes(export([{"message": {"text":
                "SECRET https://github.com/makr-code/ThemisDB/issues/66"}}]))
            result = subprocess.run(
                [sys.executable, str(TOOLS / "prepare_vscode_chat.py"), "--input", str(source),
                 "--output", str(target), "--reviewed-id", "selected-1",
                 "--created-at", "2026-11-28T15:00:00Z"],
                capture_output=True, text=True, check=True,
            )
            self.assertIn("issue:66", result.stdout)
            self.assertNotIn("SECRET", result.stdout + result.stderr)
            draft = json.loads(target.read_text(encoding="utf-8"))
            draft["summary"] = "Human-reviewed and redacted."
            draft["refs"] = ["issue:66"]
            target.write_text(json.dumps(draft), encoding="utf-8")
            result = subprocess.run(
                [sys.executable, str(TOOLS / "import_reviewed_chat.py"),
                 "--input", str(target)],
                capture_output=True, text=True, check=True,
            )
            self.assertIn("DRY RUN", result.stdout)


if __name__ == "__main__":
    unittest.main()
