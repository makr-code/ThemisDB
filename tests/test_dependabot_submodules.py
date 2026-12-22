import subprocess
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


class DependabotSubmoduleTests(unittest.TestCase):
    def test_declared_submodules_have_gitlinks(self):
        declarations = subprocess.check_output(
            ["git", "config", "-f", ".gitmodules", "--get-regexp", r"^submodule\..*\.path$"],
            cwd=ROOT,
            text=True,
        )
        for line in declarations.splitlines():
            path = line.split(maxsplit=1)[1]
            with self.subTest(path=path):
                entries = subprocess.check_output(
                    ["git", "ls-files", "--stage", "-z", "--", path], cwd=ROOT, text=True
                ).split("\0")
                self.assertTrue(
                    any(entry.partition("\t")[0].startswith("160000 ")
                        and entry.partition("\t")[2] == path for entry in entries),
                    f"{path} is declared in .gitmodules but is not a tracked gitlink",
                )


if __name__ == "__main__":
    unittest.main()
