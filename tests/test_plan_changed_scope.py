#!/usr/bin/env python3

from __future__ import annotations

import json
from pathlib import Path

import pytest

from tools.ci.plan_changed_scope import (
    build_plan,
    ctest_labels,
    ctest_target,
    module_for,
)


def _write_inventory(build_dir: Path, repository_root: Path) -> None:
    build_dir.mkdir(parents=True)
    (build_dir / "compile_commands.json").write_text(
        json.dumps(
            [
                {
                    "directory": str(build_dir / "cmake"),
                    "command": "cl.exe /c",
                    "file": str(repository_root / "src/index/vector_index.cpp"),
                    "output": (
                        "cmake/CMakeFiles/themis_index.dir/"
                        "__/src/index/vector_index.cpp.obj"
                    ),
                },
                {
                    "directory": str(build_dir / "cmake"),
                    "command": "cl.exe /c",
                    "file": str(
                        repository_root / "tests/index/test_vector_write.cpp"
                    ),
                    "output": (
                        "cmake/tests/index/CMakeFiles/"
                        "module_index_test_vector_write_focused.dir/"
                        "test_vector_write.cpp.obj"
                    ),
                },
            ]
        ),
        encoding="utf-8",
    )
    (build_dir / "CTestTestfile.cmake").write_text("", encoding="utf-8")
    (build_dir / "build.ninja").write_text(
        "build themis_index: phony\n"
        "build module_index_test_vector_write_focused: phony\n",
        encoding="utf-8",
    )


def test_module_for_owned_paths() -> None:
    assert module_for("src/storage/rocksdb_wrapper.cpp") == "storage"
    assert module_for("include/index/vector_index.h") == "index"
    assert module_for("tests/server/test_api_integration.cpp") == "server"
    assert module_for("tests/test_plan_changed_scope.py") is None
    assert module_for(".github/copilot-instructions.md") is None


def test_ctest_command_and_labels_are_explicit() -> None:
    test = {
        "name": "vector_focus",
        "command": [
            "cmake",
            "-DTARGET_NAME=module_index_test_vector_write_focused",
            "-P",
            "RunRegisteredTest.cmake",
        ],
        "properties": [
            {"name": "LABELS", "value": ["focus", "kind:focused", "module:index"]}
        ],
    }
    assert ctest_target(test) == "module_index_test_vector_write_focused"
    assert ctest_labels(test) == {"focus", "kind:focused", "module:index"}


def test_changed_test_source_selects_exact_target_and_ctest(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    repo = tmp_path / "repo"
    build = tmp_path / "build"
    repo.mkdir()
    (repo / "tests/index").mkdir(parents=True)
    (repo / "tests/index/test_vector_write.cpp").write_text("", encoding="utf-8")
    _write_inventory(build, repo)

    monkeypatch.setattr(
        "tools.ci.plan_changed_scope.available_targets",
        lambda _build: {
            "themis_index",
            "module_index_test_vector_write_focused",
        },
    )
    monkeypatch.setattr(
        "tools.ci.plan_changed_scope.ctest_inventory",
        lambda _build: [
            {
                "name": "test_vector_write_IndexFocusedTests",
                "command": [
                    "-DTARGET_NAME=module_index_test_vector_write_focused"
                ],
                "properties": [
                    {
                        "name": "LABELS",
                        "value": ["focus", "kind:focused", "module:index"],
                    }
                ],
            },
            {
                "name": "test_other_IndexFocusedTests",
                "command": ["-DTARGET_NAME=module_index_test_other_focused"],
                "properties": [
                    {
                        "name": "LABELS",
                        "value": ["focus", "kind:focused", "module:index"],
                    }
                ],
            },
        ],
    )

    plan = build_plan(
        repo,
        build,
        ["tests/index/test_vector_write.cpp"],
        max_tests=20,
    )
    assert plan.modules == ["index"]
    assert plan.build_targets == ["module_index_test_vector_write_focused"]
    assert plan.ctest_names == ["test_vector_write_IndexFocusedTests"]


def test_production_source_uses_module_focused_ctests(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    repo = tmp_path / "repo"
    build = tmp_path / "build"
    repo.mkdir()
    (repo / "src/index").mkdir(parents=True)
    (repo / "src/index/vector_index.cpp").write_text("", encoding="utf-8")
    _write_inventory(build, repo)

    monkeypatch.setattr(
        "tools.ci.plan_changed_scope.available_targets",
        lambda _build: {
            "themis_index",
            "module_index_test_vector_write_focused",
        },
    )
    monkeypatch.setattr(
        "tools.ci.plan_changed_scope.ctest_inventory",
        lambda _build: [
            {
                "name": "test_vector_write_IndexFocusedTests",
                "command": [
                    "-DTARGET_NAME=module_index_test_vector_write_focused"
                ],
                "properties": [
                    {
                        "name": "LABELS",
                        "value": ["focus", "kind:focused", "module:index"],
                    }
                ],
            }
        ],
    )

    plan = build_plan(
        repo, build, ["src/index/vector_index.cpp"], max_tests=20
    )
    assert plan.build_targets == ["themis_index"]
    assert plan.ctest_names == ["test_vector_write_IndexFocusedTests"]


def test_scope_limit_fails_instead_of_silently_omitting_tests(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    repo = tmp_path / "repo"
    build = tmp_path / "build"
    repo.mkdir()
    _write_inventory(build, repo)
    monkeypatch.setattr(
        "tools.ci.plan_changed_scope.available_targets",
        lambda _build: set(),
    )
    monkeypatch.setattr(
        "tools.ci.plan_changed_scope.ctest_inventory",
        lambda _build: [
            {
                "name": f"test_{index}_IndexFocusedTests",
                "command": [f"-DTARGET_NAME=module_index_{index}"],
                "properties": [
                    {
                        "name": "LABELS",
                        "value": ["kind:focused", "module:index"],
                    }
                ],
            }
            for index in range(3)
        ],
    )

    with pytest.raises(ValueError, match="split the change batch"):
        build_plan(repo, build, ["src/index/vector_index.cpp"], max_tests=2)


def test_governance_changes_require_docs_wiki_and_release_gate(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    repo = tmp_path / "repo"
    build = tmp_path / "build"
    repo.mkdir()
    _write_inventory(build, repo)
    monkeypatch.setattr(
        "tools.ci.plan_changed_scope.available_targets",
        lambda _build: set(),
    )
    monkeypatch.setattr(
        "tools.ci.plan_changed_scope.ctest_inventory",
        lambda _build: [],
    )

    plan = build_plan(
        repo,
        build,
        [".github/copilot-instructions.md", "CMakeLists.txt"],
        max_tests=20,
    )
    assert plan.documentation_checks == [
        "doc-metadata",
        "primary-doc-structure",
        "wiki-sync",
    ]
    assert plan.requires_configure is True
    assert plan.release_gate_required is True
