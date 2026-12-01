#!/usr/bin/env python3
"""Tests for the auth/security non-cryptographic RNG source check."""

from __future__ import annotations

import importlib.util
import tempfile
import unittest
from pathlib import Path


REPOSITORY_ROOT = Path(__file__).resolve().parents[2]
CHECKER_PATH = REPOSITORY_ROOT / "tools/ci/check_auth_security_randomness.py"
SPEC = importlib.util.spec_from_file_location("auth_security_randomness_lint", CHECKER_PATH)
if SPEC is None or SPEC.loader is None:
    raise RuntimeError(f"Unable to load lint checker at {CHECKER_PATH}")
CHECKER = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(CHECKER)


class AuthSecurityRandomnessLintTest(unittest.TestCase):
    def test_detects_weak_random_apis(self) -> None:
        source = """
std::mt19937 generator;
std::mt19937_64 secure_generator;
std::random_device device;
std::rand();
rand();
random();
random_r(&state, &value);
srandom(1);
drand48();
"""
        findings = CHECKER.find_weak_prng_calls(source)
        self.assertEqual(len(findings), 9)

    def test_ignores_comments_and_string_literals(self) -> None:
        source = r'''
// std::mt19937 and rand()
const char* example = "std::random_device and std::rand()";
/* std::default_random_engine */
auto bytes = RAND_bytes(output, size);
'''
        self.assertEqual(CHECKER.find_weak_prng_calls(source), [])

    def test_scans_auth_and_security_production_sources(self) -> None:
        with tempfile.TemporaryDirectory() as temporary_directory:
            root = Path(temporary_directory)
            auth_source = root / "src/auth/nested/unsafe.cpp"
            security_source = root / "src/security/unsafe.hpp"
            public_header = root / "include/security/unsafe.h"
            unrelated_source = root / "src/other/ignored.cpp"
            for path in (auth_source, security_source, public_header, unrelated_source):
                path.parent.mkdir(parents=True, exist_ok=True)
            auth_source.write_text("std::mt19937 generator;\n", encoding="utf-8")
            security_source.write_text("rand();\n", encoding="utf-8")
            public_header.write_text("std::random_device device;\n", encoding="utf-8")
            unrelated_source.write_text("std::mt19937 ignored;\n", encoding="utf-8")

            findings = CHECKER.scan_source_tree(root)

        self.assertEqual(
            {path.name for path, _, _ in findings},
            {"unsafe.cpp", "unsafe.hpp", "unsafe.h"},
        )

    def test_repository_has_no_weak_random_apis_in_scoped_sources(self) -> None:
        self.assertEqual(CHECKER.scan_source_tree(REPOSITORY_ROOT), [])


if __name__ == "__main__":
    unittest.main()
