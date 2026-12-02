#!/usr/bin/env python3

import re
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parent.parent
THREADING_DOC = REPO_ROOT / "src/llm/THREADING.md"
API_CONTRACT = REPO_ROOT / "include/llm/llm_api_contract.h"


class LLMConcurrencyClaimTests(unittest.TestCase):
    def test_unsupported_hardware_claim_is_absent(self) -> None:
        for path in (REPO_ROOT / "src/llm").glob("*.md"):
            with self.subTest(path=path.relative_to(REPO_ROOT)):
                text = path.read_text(encoding="utf-8")
                self.assertNotRegex(
                    text,
                    r"tested\s+up\s+to\s+1024\s+concurrent\s+requests",
                    "AI-08 prohibits an unverified hardware throughput claim",
                )

    def test_documented_limits_match_api_contract_boundaries(self) -> None:
        contract = API_CONTRACT.read_text(encoding="utf-8")
        threading = THREADING_DOC.read_text(encoding="utf-8")

        process_limit = self._constant(contract, "kMaxConcurrentInferenceRequests")
        model_limit = self._constant(contract, "kMaxConcurrentInferenceRequestsPerModel")

        self.assertEqual(process_limit, 8)
        self.assertEqual(model_limit, 4)
        self.assertIn("at most eight active calls process-wide", threading)
        self.assertRegex(
            threading,
            r"8\s+in-flight\s+requests\s+process-wide\s+and\s+at\s+most\s+4"
            r"\s+per\s+resolved\s+model",
        )
        self.assertIn("no benchmark measurements are asserted here", threading)

    @staticmethod
    def _constant(text: str, name: str) -> int:
        match = re.search(rf"\b{name}\s*=\s*(\d+)\b", text)
        if not match:
            raise AssertionError(f"missing concurrency contract constant: {name}")
        return int(match.group(1))


if __name__ == "__main__":
    unittest.main()
