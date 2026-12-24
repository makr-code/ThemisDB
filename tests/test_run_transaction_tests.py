import importlib.util
from pathlib import Path
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/ci"))
SPEC = importlib.util.spec_from_file_location(
    "run_transaction_tests",
    ROOT / "tools/ci/run_transaction_tests.py",
)
RUNNER = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(RUNNER)


class RunTransactionTestsMetadataTests(unittest.TestCase):
    def test_reads_manifest_backed_binary_metadata(self):
        with tempfile.TemporaryDirectory() as temp:
            binary = Path(temp) / "transaction-tests.exe"
            manifest = Path(temp) / "target-file.txt"
            manifest.write_text(f"{binary}\n", encoding="utf-8")
            target, resolved = RUNNER.target_metadata(
                {
                    "name": "TransactionSavepointTests",
                    "command": [
                        "-DTARGET_NAME=test_savepoints_focused",
                        f"-DTARGET_FILE_MANIFEST={manifest}",
                    ],
                }
            )
            self.assertEqual(target, "test_savepoints_focused")
            self.assertEqual(resolved, binary)

    def test_rejects_ambiguous_direct_and_manifest_metadata(self):
        with self.assertRaisesRegex(ValueError, "unambiguous"):
            RUNNER.target_metadata(
                {
                    "name": "ambiguous",
                    "command": [
                        "-DTARGET_NAME=target",
                        "-DTARGET_FILE=a.exe",
                        "-DTARGET_FILE_MANIFEST=target.txt",
                    ],
                }
            )


if __name__ == "__main__":
    unittest.main()
