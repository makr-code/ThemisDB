#!/usr/bin/env python3
"""Inspect a selected CodeQL SARIF file or stdin without writing to DevDB."""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
import urllib.parse
from pathlib import Path
from typing import Any

import strict_json

MAX_BYTES = 25_000_000
MAX_RESULTS = 10_000
RULE_ID = re.compile(r"[A-Za-z0-9_.\-/]{1,256}\Z")
REVISION = re.compile(r"[0-9a-fA-F]{40}\Z")


class SarifError(RuntimeError):
    """Selected SARIF input cannot be safely inspected."""


def _read(path: str) -> bytes:
    try:
        if path == "-":
            raw = sys.stdin.buffer.read(MAX_BYTES + 1)
        else:
            with Path(path).open("rb") as stream:
                raw = stream.read(MAX_BYTES + 1)
    except OSError:
        raise SarifError("cannot read selected input") from None
    if len(raw) > MAX_BYTES:
        raise SarifError("input exceeds size limit")
    return raw


def _location(result: dict[str, Any], run: dict[str, Any]) -> dict[str, Any]:
    locations = result.get("locations")
    if locations is None or locations == []:
        return {"status": "not_provided", "path": None, "line": None, "count": 0}
    if not isinstance(locations, list):
        raise SarifError("invalid result locations")
    first = locations[0]
    physical = first.get("physicalLocation") if isinstance(first, dict) else None
    if not isinstance(physical, dict):
        return {"status": "unresolved", "path": None, "line": None, "count": len(locations)}
    artifact = physical.get("artifactLocation")
    if not isinstance(artifact, dict):
        return {"status": "unresolved", "path": None, "line": None, "count": len(locations)}
    uri = artifact.get("uri")
    base = artifact.get("uriBaseId")
    if uri is None and type(artifact.get("index")) is int:
        artifacts = run.get("artifacts")
        index = artifact["index"]
        if isinstance(artifacts, list) and 0 <= index < len(artifacts):
            entry = artifacts[index]
            loc = entry.get("location") if isinstance(entry, dict) else None
            if isinstance(loc, dict):
                uri = loc.get("uri")
                indexed_base = loc.get("uriBaseId")
                if base is not None and indexed_base is not None and base != indexed_base:
                    return {"status": "unresolved", "path": None, "line": None, "count": len(locations)}
                base = base if base is not None else indexed_base
    if not isinstance(uri, str) or base not in (None, "%SRCROOT%"):
        return {"status": "unresolved", "path": None, "line": None, "count": len(locations)}
    try:
        parts = urllib.parse.urlsplit(uri)
        path = urllib.parse.unquote(parts.path, errors="strict")
    except (ValueError, UnicodeError):
        raise SarifError("invalid location URI") from None
    if (parts.scheme or parts.netloc or parts.query or parts.fragment
            or not path or path.startswith("/") or "\\" in path
            or any(part in ("", ".", "..") for part in path.split("/"))
            or any(ord(char) < 32 or ord(char) == 127 for char in path)
            or len(path.encode("utf-8")) > 4096):
        return {"status": "unresolved", "path": None, "line": None, "count": len(locations)}
    region = physical.get("region")
    if region is not None and not isinstance(region, dict):
        raise SarifError("invalid result region")
    line = region.get("startLine") if isinstance(region, dict) else None
    if line is not None and (type(line) is not int or line < 1):
        raise SarifError("invalid result line")
    return {"status": "relative_uri_unverified", "path": path, "line": line, "count": len(locations)}


def inspect(raw: bytes) -> dict[str, Any]:
    try:
        data: Any = json.loads(raw.decode("utf-8"), object_pairs_hook=strict_json.unique_object,
                               parse_constant=strict_json.reject_constant)
    except (UnicodeError, json.JSONDecodeError, RecursionError, ValueError):
        raise SarifError("invalid or ambiguous UTF-8 JSON") from None
    if not isinstance(data, dict) or data.get("version") != "2.1.0" or not isinstance(data.get("runs"), list):
        raise SarifError("expected SARIF 2.1.0 runs")
    digest = hashlib.sha256(raw).hexdigest()
    findings: list[dict[str, Any]] = []
    runs = data["runs"]
    revisions: set[str] = set()
    for run_index, run in enumerate(runs):
        if not isinstance(run, dict):
            raise SarifError("invalid SARIF run")
        tool = run.get("tool")
        driver = tool.get("driver") if isinstance(tool, dict) else None
        if not isinstance(driver, dict) or driver.get("name") != "CodeQL":
            raise SarifError("only CodeQL runs are supported")
        results = run.get("results")
        if not isinstance(results, list) or len(findings) + len(results) > MAX_RESULTS:
            raise SarifError("missing results or result limit exceeded")
        provenance = run.get("versionControlProvenance", [])
        if not isinstance(provenance, list):
            raise SarifError("invalid version-control provenance")
        for item in provenance:
            if not isinstance(item, dict):
                raise SarifError("invalid version-control provenance entry")
            revision = item.get("revisionId")
            if revision is not None:
                if not isinstance(revision, str) or not REVISION.fullmatch(revision):
                    raise SarifError("invalid or unsupported source revision")
                revisions.add(revision.lower())
        for index, result in enumerate(results):
            if not isinstance(result, dict):
                raise SarifError("invalid SARIF result")
            rule = result.get("ruleId")
            if not isinstance(rule, str) or not RULE_ID.fullmatch(rule):
                raise SarifError("missing or unsupported rule ID")
            level = result.get("level")
            if level not in (None, "error", "warning", "note", "none"):
                raise SarifError("invalid result level")
            fingerprints = result.get("partialFingerprints")
            if fingerprints is not None and not isinstance(fingerprints, dict):
                raise SarifError("invalid partial fingerprints")
            fingerprint = fingerprints.get("primaryLocationLineHash") if fingerprints else None
            if fingerprint is not None and (
                    not isinstance(fingerprint, str) or not fingerprint or len(fingerprint) > 1024):
                raise SarifError("invalid primary fingerprint")
            fp_hash = hashlib.sha256(fingerprint.encode("utf-8")).hexdigest() if fingerprint else None
            findings.append({
                "source_run": run_index, "source_result": index,
                "rule_id": rule, "level": level,
                "primary_location": _location(result, run),
                "primary_fingerprint_sha256": fp_hash,
            })
    return {
        "format": "themisdb-codeql-inspection-v1",
        "source_sha256": digest,
        "source_revisions_unverified": sorted(revisions),
        "run_count": len(runs),
        "result_count": len(findings),
        "findings": findings,
        "limitations": "Primary locations only; messages, code flows and other SARIF evidence omitted. No GitHub freshness or finding validity established.",
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", required=True, help="selected SARIF file, or - for stdin")
    args = parser.parse_args(argv)
    try:
        result = inspect(_read(args.input))
        print(json.dumps(result, ensure_ascii=True, separators=(",", ":")))
        return 0
    except (SarifError, UnicodeError):
        print("CodeQL SARIF inspection failed: invalid or unsupported input.", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
