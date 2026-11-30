import contextlib
import io
import json
import sys
import threading
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from unittest.mock import patch


TOOLS = Path(__file__).resolve().parents[1] / "tools" / "themisdb-devdb-mcp"
sys.path.insert(0, str(TOOLS))
import import_reviewed_chat as importer


def input_bytes(**changes):
    data = {"reviewed_id": "review-001", "summary": "Reviewed summary",
            "created_at": "2026-11-27T09:00:00Z",
            "refs": ["issue:12", "pr:7", "file:src/example.cpp"]}
    data.update(changes)
    return json.dumps(data).encode("utf-8")


def load(raw):
    with patch.object(Path, "open", return_value=io.BytesIO(raw)):
        return importer.load_document("explicit.json")


class ReviewedChatTests(unittest.TestCase):
    def test_selected_summary_has_stable_key_and_explicit_references(self):
        first = load(input_bytes())
        second = load(input_bytes(summary="Updated summary"))
        self.assertEqual(first["id"], second["id"])
        self.assertNotEqual(first["id"], load(input_bytes(reviewed_id="review-002"))["id"])
        self.assertEqual(first["refs"], ["issue:12", "pr:7", "file:src/example.cpp"])
        self.assertEqual(set(first), {"id", "summary", "created_at", "refs"})

    def test_schema_rejects_unreviewed_fields_and_invalid_values(self):
        invalid = [
            input_bytes(transcript="private"),
            input_bytes(reviewed_id="../unsafe"),
            input_bytes(summary=""),
            input_bytes(summary="x" * (importer.MAX_SUMMARY_BYTES + 1)),
            input_bytes(summary="\ud800"),
            input_bytes(created_at="2026-11-27"),
            input_bytes(refs=["file:../private"]),
            input_bytes(refs=["issue:01"]),
            input_bytes(refs=["issue:1", "issue:1"]),
            input_bytes(refs=["issue:1"] * (importer.MAX_REFS + 1)),
            b'{"reviewed_id":"a","reviewed_id":"b"}',
            b"x" * (importer.MAX_INPUT_BYTES + 1),
            b"\xff",
        ]
        for raw in invalid:
            with self.subTest(case=raw[:50]), self.assertRaises(importer.ImportError):
                load(raw)

    def test_dry_run_and_confirmation_do_not_write_or_disclose(self):
        stdout, stderr = io.StringIO(), io.StringIO()
        with patch.object(Path, "open", return_value=io.BytesIO(input_bytes())), \
                patch.object(importer, "write_document") as write, \
                contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            self.assertEqual(importer.main(["--input", "explicit.json"]), 0)
            with self.assertRaises(SystemExit):
                importer.main(["--input", "explicit.json", "--apply"])
        write.assert_not_called()
        self.assertNotIn("Reviewed summary", stdout.getvalue() + stderr.getvalue())

    def test_unsafe_targets_rejected_before_network(self):
        for target in ("http://example.com", "http://127.0.0.1.evil",
                       "https://user:pass@example.com", "https://example.com/path",
                       "https://example.com?token=secret", "http://localhost\n.evil"):
            with self.subTest(target=target), self.assertRaises(importer.ImportError):
                importer._target_url(target)

    def test_http_write_confirms_and_no_redirects_or_response_leak(self):
        captured = []
        class Handler(BaseHTTPRequestHandler):
            def do_POST(self):
                captured.append((self.path, json.loads(
                    self.rfile.read(int(self.headers["Content-Length"])))))
                self.server.authorization = self.headers.get("Authorization")
                if self.server.mode == "redirect":
                    self.send_response(307)
                    self.send_header("Location", "/redirected")
                    self.end_headers()
                    return
                self.send_response(200)
                self.end_headers()
                self.wfile.write(self.server.reply)

            def log_message(self, *_):
                pass

        server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        server.mode = "normal"
        server.reply = b'{"success":true,"succeeded":1,"failed":0}'
        worker = threading.Thread(target=server.serve_forever)
        worker.start()
        target = f"http://127.0.0.1:{server.server_port}"
        try:
            document = load(input_bytes())
            with patch.object(importer.adapter, "BEARER_TOKEN", ""):
                importer.write_document(target, document)
                self.assertEqual(captured[0][0], "/entities/batch")
                operation = captured[0][1]["operations"][0]
                self.assertEqual(operation["key"], "chats:" + document["id"][5:])
                self.assertEqual(json.loads(operation["blob"]), document)
                for response in (b'{"success":true,"succeeded":0,"failed":1}',
                                 b'{"success":true,"succeeded":true,"failed":0}',
                                 b'{"success":true,"success":true,"succeeded":1,"failed":0}',
                                 b"private server error", b"x" * (importer.MAX_RESPONSE_BYTES + 1)):
                    server.reply = response
                    with self.assertRaises(importer.ImportError) as error:
                        importer.write_document(target, document)
                    self.assertNotIn("private server error", str(error.exception))
                server.mode = "redirect"
                before = len(captured)
                with self.assertRaises(importer.ImportError):
                    importer.write_document(target, document)
                self.assertEqual(len(captured), before + 1)
            server.mode = "normal"
            server.reply = b'{"success":true,"succeeded":1,"failed":0}'
            stdout = io.StringIO()
            with patch.object(importer.adapter, "BEARER_TOKEN", "test-token"), \
                    patch.object(Path, "open", return_value=io.BytesIO(input_bytes())), \
                    contextlib.redirect_stdout(stdout):
                result = importer.main(["--input", "explicit.json", "--target", target,
                                        "--apply", "--confirm-reviewed-redacted"])
            self.assertEqual(result, 0)
            self.assertEqual(server.authorization, "Bearer test-token")
            self.assertNotIn("Reviewed summary", stdout.getvalue())
        finally:
            server.shutdown()
            worker.join()
            server.server_close()


if __name__ == "__main__":
    unittest.main()
