from __future__ import annotations

from datetime import datetime, timezone

from tools.ci.report_ci_cache_metrics import summarize_caches


def test_cache_metrics_report_budget_and_eviction_risk() -> None:
    now = datetime(2026, 12, 19, tzinfo=timezone.utc)
    report = summarize_caches(
        [
            {
                "id": 1,
                "key": "cmake-linux",
                "ref": "refs/heads/develop",
                "sizeInBytes": 1024,
                "lastAccessedAt": "2026-12-10T00:00:00Z",
            },
            {
                "id": 2,
                "key": "cmake-pr",
                "ref": "refs/pull/1/merge",
                "sizeInBytes": 2048,
                "lastAccessedAt": "2026-12-18T00:00:00Z",
            },
        ],
        now=now,
    )

    assert report["cache_count"] == 2
    assert report["total_bytes"] == 3072
    assert len(report["eviction_risk"]) == 1
    assert report["eviction_risk"][0]["key"] == "cmake-linux"
    assert report["largest"][0]["key"] == "cmake-pr"
