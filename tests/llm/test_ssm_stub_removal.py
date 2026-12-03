"""Regression checks for the removal of the disabled SSM inference stub."""

from __future__ import annotations

import unittest
from pathlib import Path


REPOSITORY_ROOT = Path(__file__).resolve().parents[2]


class SSMStubRemovalTest(unittest.TestCase):
    def test_removed_stub_artifacts_are_absent(self) -> None:
        for relative_path in (
            "src/llm/ssm_stub_plugin.cpp",
            "include/llm/ssm_stub_plugin.h",
        ):
            with self.subTest(path=relative_path):
                self.assertFalse(
                    (REPOSITORY_ROOT / relative_path).exists(),
                    f"disabled SSM stub artifact must remain removed: {relative_path}",
                )

    def test_active_build_definitions_do_not_reference_removed_stub(self) -> None:
        forbidden = (
            "ssm_stub_plugin",
            "SyntheticSSMStub",
            "THEMIS_SSM_STUB_MODE",
        )
        build_definitions = [
            *REPOSITORY_ROOT.rglob("CMakeLists.txt"),
            *REPOSITORY_ROOT.rglob("*.cmake"),
        ]

        for path in build_definitions:
            contents = path.read_text(encoding="utf-8", errors="replace")
            for marker in forbidden:
                with self.subTest(path=path.relative_to(REPOSITORY_ROOT), marker=marker):
                    self.assertNotIn(marker, contents)

    def test_supported_ssm_interfaces_remain_after_stub_removal(self) -> None:
        for relative_path in (
            "include/llm/i_ssm_plugin.h",
            "include/llm/ssm_state_store.h",
            "src/llm/ssm_state_store.cpp",
            "tests/llm/test_ssm_plugin_interface.cpp",
        ):
            with self.subTest(path=relative_path):
                self.assertTrue(
                    (REPOSITORY_ROOT / relative_path).is_file(),
                    f"supported SSM boundary was unexpectedly removed: {relative_path}",
                )


if __name__ == "__main__":
    unittest.main()
