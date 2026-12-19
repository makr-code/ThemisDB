#!/usr/bin/env python3
"""Report GitHub Actions cache size, age, and eviction-risk metrics."""

from __future__ import annotations

import argparse
import json
import subprocess
from collections import defaultdict
from datetime import datetime, timezone
from pathlib import Path
from typing import Any


DEFAULT_REPOSITORY = "makr-code/ThemisDB"
DEFAULT_LIMIT_GIB = 10
EVICTION_DAYS = 7


def load_caches(repository: str, limit: int) -> list[dict[str, Any]]:
    result = subprocess.run(
        [
            "gh",
            "cache",
            "list",
            "--repo",
            repository,
            "--limit",
            str(limit),
            "--json",
            "id,key,sizeInBytes,createdAt,lastAccessedAt,ref",
        ],
        check=False,
        capture_output=True,
        text=True,
    )
    if result.returncode:
        raise RuntimeError(result.stderr.strip() or "gh cache list failed")
    data = json.loads(result.stdout)
    if not isinstance(data, list):
        raise RuntimeError("gh cache list did not return a JSON array")
    return data


def summarize_caches(
    caches: list[dict[str, Any]],
    *,
    now: datetime | None = None,
) -> dict[str, Any]:
    now = now or datetime.now(timezone.utc)
    bytes_by_ref: dict[str, int] = defaultdict(int)
    largest: list[dict[str, Any]] = []
    stale: list[dict[str, Any]] = []
    total_bytes = 0

    for cache in caches:
        size = int(cache.get("sizeInBytes") or 0)
        total_bytes += size
        ref = str(cache.get("ref") or "unscoped")
        bytes_by_ref[ref] += size
        largest.append({
            "id": cache.get("id"),
            "key": cache.get("key"),
            "ref": ref,
            "size_bytes": size,
            "last_accessed_at": cache.get("lastAccessedAt"),
        })
        last_accessed = datetime.fromisoformat(
            str(cache.get("lastAccessedAt")).replace("Z", "+00:00")
        )
        age_days = (now - last_accessed).total_seconds() / 86400
        if age_days >= EVICTION_DAYS:
            stale.append({
                "key": cache.get("key"),
                "ref": ref,
                "age_days": round(age_days, 2),
                "size_bytes": size,
            })

    largest.sort(key=lambda item: item["size_bytes"], reverse=True)
    stale.sort(key=lambda item: item["age_days"], reverse=True)
    return {
        "generated_at": now.isoformat(),
        "cache_count": len(caches),
        "total_bytes": total_bytes,
        "total_gib": round(total_bytes / (1024 ** 3), 3),
        "by_ref": [
            {"ref": ref, "bytes": size}
            for ref, size in sorted(bytes_by_ref.items(), key=lambda item: item[1], reverse=True)
        ],
        "largest": largest[:20],
        "eviction_risk": stale,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo", default=DEFAULT_REPOSITORY)
    parser.add_argument("--limit", type=int, default=500)
    parser.add_argument("--budget-gib", type=float, default=DEFAULT_LIMIT_GIB)
    parser.add_argument("--output", type=Path)
    parser.add_argument(
        "--fail-on-budget",
        action="store_true",
        help="Return non-zero when reported caches exceed the configured budget.",
    )
    args = parser.parse_args()

    try:
        report = summarize_caches(load_caches(args.repo, args.limit))
    except (RuntimeError, ValueError, json.JSONDecodeError) as exc:
        parser.error(str(exc))
    report["repository"] = args.repo
    report["budget_gib"] = args.budget_gib
    report["budget_exceeded"] = report["total_gib"] > args.budget_gib

    rendered = json.dumps(report, indent=2)
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(rendered + "\n", encoding="utf-8")
    print(rendered)
    return 1 if args.fail_on_budget and report["budget_exceeded"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
