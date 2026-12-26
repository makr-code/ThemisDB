import importlib.util
from pathlib import Path
from unittest import mock

import yaml


ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "scripts/release/project_mainline_job_status.py"
SPEC = importlib.util.spec_from_file_location("project_mainline_job_status", SCRIPT)
PROJECTOR = importlib.util.module_from_spec(SPEC)
assert SPEC.loader is not None
SPEC.loader.exec_module(PROJECTOR)


def test_mainline_separates_push_cancellation_from_protected_evidence() -> None:
    workflow = yaml.load(
        (ROOT / ".github/workflows/build-mainline.yml").read_text(encoding="utf-8"),
        Loader=yaml.BaseLoader,
    )
    assert workflow["concurrency"] == {
        "group": (
            "ci-build-mainline-"
            "${{ github.event_name == 'push' && 'push' || 'protected' }}-"
            "${{ github.ref }}-matrix.mainline"
        ),
        "cancel-in-progress": "${{ github.event_name == 'push' }}",
    }
    assert "queue" not in workflow["concurrency"]


def test_mainline_projector_accepts_exact_successful_jobs() -> None:
    jobs = [
        {"name": "Build: Linux AMD64 Release / Reusable: Linux AMD64 Release", "conclusion": "success"},
        {"name": "Build: Linux ARM64 Release / Reusable: Linux ARM64 Release", "conclusion": "failure"},
    ]
    with mock.patch.object(PROJECTOR, "read_jobs", return_value=jobs):
        with mock.patch.dict(
            PROJECTOR.os.environ,
            {
                "GITHUB_REPOSITORY": "owner/repo",
            },
        ):
            with mock.patch(
                "sys.argv",
                [
                    str(SCRIPT),
                    "--repository", "owner/repo",
                    "--run-id", "123",
                    "--job-regex", "^Build: Linux AMD64 Release",
                    "--summary", "Linux AMD64",
                ],
            ):
                assert PROJECTOR.main() == 0


def test_mainline_projector_rejects_missing_skipped_or_failed_job() -> None:
    jobs = [
        {"name": "Build: Linux AMD64 Release", "conclusion": "success"},
        {"name": "Gate: Mainline Benchmarks", "conclusion": "failure"},
    ]
    with mock.patch.object(PROJECTOR, "read_jobs", return_value=jobs):
        with mock.patch(
            "sys.argv",
            [
                str(SCRIPT),
                "--repository", "owner/repo",
                "--run-id", "123",
                "--job-regex", "Gate: Mainline Benchmarks",
                "--summary", "Benchmarks",
            ],
        ):
            assert PROJECTOR.main() == 1
        with mock.patch(
            "sys.argv",
            [
                str(SCRIPT),
                "--repository", "owner/repo",
                "--run-id", "123",
                "--job-regex", "Gate: Mainline Linux CTest",
                "--summary", "CTest",
            ],
        ):
            assert PROJECTOR.main() == 1


def test_readme_exposes_distinct_platform_test_and_benchmark_badges() -> None:
    readme = (ROOT / "README.md").read_text(encoding="utf-8")
    expected = (
        "status-mainline-linux-amd64.yml",
        "status-mainline-linux-arm64.yml",
        "status-mainline-windows-amd64.yml",
        "status-mainline-ctest.yml",
        "status-mainline-benchmarks.yml",
    )
    for workflow in expected:
        assert workflow in readme
    assert "Build Workflow" not in readme
