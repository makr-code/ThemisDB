#!/usr/bin/env python3
"""Validate the bounded, unexecuted MAP-Bench contract."""

from __future__ import annotations

import hashlib
import json
import sys
from pathlib import Path
from typing import Any


HERE = Path(__file__).resolve().parent
DEFAULT_CONTRACT = HERE / "mapbench_contract.json"
EXPECTED_PATTERNS = {
    "H": "hybrid-lookup",
    "A": "attribute-aggregation",
    "V": "vector-similarity",
    "G": "graph-traversal",
}
EXPECTED_IDS = {
    *(f"H{index}" for index in range(1, 6)),
    *(f"A{index}" for index in range(1, 7)),
    *(f"V{index}" for index in range(1, 5)),
    *(f"G{index}" for index in range(1, 5)),
}
MODELS = {"R", "D", "G", "V"}


class ContractError(RuntimeError):
    """Raised when the MAP-Bench contract is incomplete or unsafe."""


def load_contract(path: Path) -> dict[str, Any]:
    try:
        payload = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise ContractError(f"Cannot read MAP-Bench contract {path}: {exc}") from exc
    return payload


def validate_contract(payload: dict[str, Any]) -> None:
    if payload.get("schema_version") != 1:
        raise ContractError("Unsupported MAP-Bench contract schema")

    dataset = payload.get("dataset")
    if not isinstance(dataset, dict):
        raise ContractError("dataset manifest is required")
    if dataset.get("source") != "OpenAlex":
        raise ContractError("MAP-Bench contract requires the OpenAlex source")
    if (
        dataset.get("manifest_required") is not True
        or dataset.get("cross_model_global_id_validation") is not True
    ):
        raise ContractError("Dataset manifest and global-ID validation are required")

    measurement = payload.get("measurement", {})
    if measurement.get("query_count") != 19:
        raise ContractError("MAP-Bench must contain exactly 19 queries")
    if measurement.get("read_only") is not True:
        raise ContractError("MAP-Bench v1 analytical queries must be read-only")
    if set(measurement.get("cache_states", [])) != {"cold", "hot"}:
        raise ContractError("Cold and hot cache states are required")

    queries = payload.get("queries")
    if not isinstance(queries, list):
        raise ContractError("queries must be an array")
    identifiers = [query.get("id") for query in queries]
    if len(identifiers) != len(set(identifiers)) or set(identifiers) != EXPECTED_IDS:
        raise ContractError("MAP-Bench query IDs must exactly match v1 H1-H5/A1-A6/V1-V4/G1-G4")
    for query in queries:
        identifier = query["id"]
        if query.get("pattern") != EXPECTED_PATTERNS[identifier[0]]:
            raise ContractError(f"Invalid execution pattern for {identifier}")
        models = query.get("models")
        if not isinstance(models, list) or not models or not set(models) <= MODELS:
            raise ContractError(f"Invalid model coverage for {identifier}")

    capabilities = payload.get("capabilities")
    if not isinstance(capabilities, dict) or not capabilities:
        raise ContractError("Capability evidence is required")
    if any(item.get("verified") is not True for item in capabilities.values()):
        if payload.get("status") != "blocked":
            raise ContractError("Unverified capabilities require blocked status")
    if payload.get("status") != "blocked":
        if dataset.get("legal_review_approved") is not True:
            raise ContractError("Dataset and artifact use require legal approval")
        required_pins = ("artifact_sha256", "snapshot_id", "etl_revision")
        if any(not dataset.get(name) for name in required_pins):
            raise ContractError("Promoted MAP-Bench requires immutable dataset pins")


def run(path: Path) -> dict[str, Any]:
    payload = load_contract(path)
    validate_contract(payload)
    return {
        "status": payload["status"],
        "workload_id": payload["workload_id"],
        "query_count": len(payload["queries"]),
        "contract_sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
        "blocked_capabilities": sorted(
            name
            for name, item in payload["capabilities"].items()
            if item.get("verified") is not True
        ),
    }


def main() -> int:
    try:
        path = Path(sys.argv[1]) if len(sys.argv) > 1 else DEFAULT_CONTRACT
        print(json.dumps(run(path), indent=2, sort_keys=True))
        return 0
    except (ContractError, IndexError) as exc:
        print(f"mapbench: error: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
