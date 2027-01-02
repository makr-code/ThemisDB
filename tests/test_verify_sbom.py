import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
VERIFY_SBOM = ROOT / "scripts" / "verify-sbom.sh"
if os.name == "nt":
    git_bash = Path("C:/Program Files/Git/bin/bash.exe")
    BASH = str(git_bash) if git_bash.is_file() else shutil.which("bash")
else:
    BASH = shutil.which("bash")


@unittest.skipUnless(BASH, "bash is required to exercise scripts/verify-sbom.sh")
class VerifySbomTests(unittest.TestCase):
    def _run(self, components):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "vcpkg.json").write_text(
                json.dumps({"dependencies": ["zlib"]}), encoding="utf-8"
            )
            sbom = root / "source.cyclonedx.json"
            sbom.write_text(
                json.dumps({"components": components}), encoding="utf-8"
            )
            return subprocess.run(
                [BASH, VERIFY_SBOM.as_posix(), sbom.as_posix()],
                cwd=root,
                env={**os.environ, "PYTHON": Path(sys.executable).as_posix()},
                text=True,
                capture_output=True,
                check=False,
            )

    def test_skips_non_cpp_component_without_purl_using_syft_language(self):
        result = self._run(
            [
                {
                    "type": "library",
                    "name": "themisdb-client",
                    "properties": [
                        {
                            "name": "syft:package:language",
                            "value": "rust",
                        },
                        {
                            "name": "syft:package:type",
                            "value": "rust-crate",
                        },
                    ],
                }
            ]
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_rejects_unknown_cpp_library(self):
        result = self._run(
            [{"type": "library", "name": "unregistered-native"}]
        )
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("unregistered-native", result.stdout)


if __name__ == "__main__":
    unittest.main()
