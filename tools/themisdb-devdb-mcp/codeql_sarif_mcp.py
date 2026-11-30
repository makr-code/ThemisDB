#!/usr/bin/env python3
"""Serve one explicitly selected CodeQL SARIF snapshot over read-only stdio MCP."""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path
from typing import Any

import inspect_codeql_sarif as sarif
import strict_json

MAX_REQUEST_BYTES = 64_000
MAX_RESULT_BYTES = 60_000
MAX_PAGE = 5
PROTOCOLS = ("2025-06-18", "2025-03-26", "2024-11-05")
TOOL = {
    "name": "themis_codeql_findings",
    "description": (
        "Read one selected CodeQL SARIF snapshot. Results are unverified and may "
        "be sensitive; messages and code flows are omitted. No GitHub freshness is established."
    ),
    "inputSchema": {
        "type": "object",
        "properties": {
            "offset": {"type": "integer", "minimum": 0, "maximum": sarif.MAX_RESULTS},
            "limit": {"type": "integer", "minimum": 1, "maximum": MAX_PAGE},
        },
        "additionalProperties": False,
    },
    "annotations": {"readOnlyHint": True, "destructiveHint": False, "openWorldHint": False},
}
PATH_TOOL = {
    "name": "themis_codeql_match_paths",
    "description": (
        "Count primary CodeQL locations matching explicitly supplied repository-relative paths. "
        "Only the selected SARIF snapshot is examined; path matches and revisions are unverified."
    ),
    "inputSchema": {
        "type": "object",
        "properties": {
            "paths": {
                "type": "array", "minItems": 1, "maxItems": 20, "uniqueItems": True,
                "items": {"type": "string", "minLength": 1, "maxLength": 4096},
            },
        },
        "required": ["paths"],
        "additionalProperties": False,
    },
    "annotations": {"readOnlyHint": True, "destructiveHint": False, "openWorldHint": False},
}
GRAPH_TOOL = {
    "name": "themis_codeql_path_graph",
    "description": (
        "Return a bounded, transient graph of selected file paths and their matching "
        "CodeQL primary locations from one SARIF snapshot. No graph database is read or written."
    ),
    "inputSchema": {
        "type": "object",
        "properties": {
            "paths": PATH_TOOL["inputSchema"]["properties"]["paths"],
            "offset": {"type": "integer", "minimum": 0, "maximum": sarif.MAX_RESULTS},
            "limit": {"type": "integer", "minimum": 1, "maximum": MAX_PAGE},
        },
        "required": ["paths"],
        "additionalProperties": False,
    },
    "annotations": {"readOnlyHint": True, "destructiveHint": False, "openWorldHint": False},
}


def _tool_error(message: str) -> dict[str, Any]:
    return {"content": [{"type": "text", "text": message}], "isError": True}


def _relative_path(value: Any) -> bool:
    if not isinstance(value, str) or not value or value.startswith("/") or "\\" in value:
        return False
    try:
        size = len(value.encode("utf-8"))
    except UnicodeError:
        return False
    return (size <= 4096 and not any(part in ("", ".", "..") for part in value.split("/"))
            and not any(ord(char) < 32 or ord(char) == 127 for char in value))


def _valid_paths(paths: Any) -> bool:
    return (isinstance(paths, list) and 1 <= len(paths) <= 20
            and all(_relative_path(path) for path in paths) and len(set(paths)) == len(paths))


def _result(value: dict[str, Any]) -> dict[str, Any]:
    text = json.dumps(value, ensure_ascii=True, separators=(",", ":"))
    if len(text.encode("utf-8")) > MAX_RESULT_BYTES:
        return _tool_error("Result exceeds output limit; select fewer or shorter paths.")
    return {"content": [{"type": "text", "text": text}], "isError": False}


def _match_paths(args: Any, report: dict[str, Any]) -> dict[str, Any]:
    if not isinstance(args, dict) or set(args) != {"paths"}:
        return _tool_error("Invalid tool arguments.")
    paths = args["paths"]
    if not _valid_paths(paths):
        return _tool_error("Invalid repository-relative paths.")
    counts = dict.fromkeys(paths, 0)
    unresolved = 0
    for finding in report["findings"]:
        location = finding["primary_location"]
        path = location["path"]
        if path is None:
            unresolved += 1
        elif path in counts:
            counts[path] += 1
    result = {
        "source_sha256": report["source_sha256"],
        "source_revisions_unverified": report["source_revisions_unverified"][:20],
        "source_revision_count": len(report["source_revisions_unverified"]),
        "source_revisions_truncated": len(report["source_revisions_unverified"]) > 20,
        "result_count": report["result_count"],
        "unresolved_primary_locations": unresolved,
        "coverage": "caller_selected_paths_only",
        "matches": [{"path": path, "primary_location_count": counts[path]} for path in paths],
        "limitations": (
            "Exact case-sensitive path equality only; primary locations only. "
            "Paths, revisions, PR snapshot completeness and GitHub freshness are not verified. "
            "Zero matches do not establish that a file is safe or has no findings."
        ),
    }
    return _result(result)


def _path_graph(args: Any, report: dict[str, Any]) -> dict[str, Any]:
    if not isinstance(args, dict) or set(args) - {"paths", "offset", "limit"} or "paths" not in args:
        return _tool_error("Invalid tool arguments.")
    paths = args["paths"]
    if not _valid_paths(paths):
        return _tool_error("Invalid repository-relative paths.")
    offset, limit = args.get("offset", 0), args.get("limit", MAX_PAGE)
    if (type(offset) is not int or not 0 <= offset <= sarif.MAX_RESULTS
            or type(limit) is not int or not 1 <= limit <= MAX_PAGE):
        return _tool_error("Invalid page bounds.")
    selected = set(paths)
    findings = report["findings"]
    matches = [finding for finding in findings if finding["primary_location"]["path"] in selected]
    source = report["source_sha256"]
    nodes: list[dict[str, Any]] = []
    edges: list[dict[str, str]] = []
    file_ids: set[str] = set()
    for finding in matches[offset:offset + limit]:
        location = finding["primary_location"]
        path = location["path"]
        file_id = f"file:{source}:{hashlib.sha256(path.encode('utf-8')).hexdigest()}"
        finding_id = f"codeql:{source}:{finding['source_run']}:{finding['source_result']}"
        if file_id not in file_ids:
            nodes.append({"id": file_id, "kind": "file", "path": path})
            file_ids.add(file_id)
        nodes.append({
            "id": finding_id, "kind": "codeql_finding", "rule_id": finding["rule_id"],
            "level": finding["level"], "line": location["line"],
            "source_run": finding["source_run"], "source_result": finding["source_result"],
        })
        edges.append({"from": finding_id, "to": file_id, "kind": "primary_location",
                      "source": "selected_sarif"})
    revisions = report["source_revisions_unverified"]
    return _result({
        "format": "themisdb-codeql-path-graph-v1",
        "storage": "transient",
        "source_sha256": source,
        "source_revisions_unverified": revisions[:20],
        "source_revision_count": len(revisions),
        "source_revisions_truncated": len(revisions) > 20,
        "coverage": "caller_selected_paths_only",
        "snapshot_result_count": report["result_count"],
        "unresolved_primary_locations": sum(
            finding["primary_location"]["path"] is None for finding in findings
        ),
        "matched_findings": len(matches),
        "offset": offset,
        "next_offset": offset + limit if offset + limit < len(matches) else None,
        "nodes": nodes,
        "edges": edges,
        "limitations": (
            "Exact case-sensitive path equality and primary locations only. "
            "No PR association, repository identity, revision match, completeness, "
            "freshness or finding validity is established. Empty results do not prove safety."
        ),
    })


def _call(params: Any, report: dict[str, Any]) -> dict[str, Any]:
    if (not isinstance(params, dict) or set(params) - {"name", "arguments", "_meta"}
            or ("_meta" in params and not isinstance(params["_meta"], dict))):
        return _tool_error("Invalid tool request.")
    if params.get("name") == PATH_TOOL["name"]:
        return _match_paths(params.get("arguments", {}), report)
    if params.get("name") == GRAPH_TOOL["name"]:
        return _path_graph(params.get("arguments", {}), report)
    if params.get("name") != TOOL["name"]:
        return _tool_error("Tool is not available.")
    args = params.get("arguments", {})
    if not isinstance(args, dict) or set(args) - {"offset", "limit"}:
        return _tool_error("Invalid tool arguments.")
    offset, limit = args.get("offset", 0), args.get("limit", MAX_PAGE)
    if (type(offset) is not int or not 0 <= offset <= sarif.MAX_RESULTS
            or type(limit) is not int or not 1 <= limit <= MAX_PAGE):
        return _tool_error("Invalid page bounds.")
    findings = report["findings"]
    revisions = report["source_revisions_unverified"]
    next_offset = offset + limit if offset + limit < len(findings) else None
    result = {
        "format": report["format"],
        "source_sha256": report["source_sha256"],
        "source_revisions_unverified": revisions[:20],
        "source_revision_count": len(revisions),
        "source_revisions_truncated": len(revisions) > 20,
        "run_count": report["run_count"],
        "result_count": report["result_count"],
        "offset": offset,
        "next_offset": next_offset,
        "findings": findings[offset:offset + limit],
        "limitations": report["limitations"],
    }
    text = json.dumps(result, ensure_ascii=True, separators=(",", ":"))
    if len(text.encode("utf-8")) > MAX_RESULT_BYTES:
        return _tool_error("Result exceeds output limit; reduce the page size.")
    return {"content": [{"type": "text", "text": text}], "isError": False}


def _handle(message: Any, report: dict[str, Any]) -> dict[str, Any] | None:
    if not isinstance(message, dict) or message.get("jsonrpc") != "2.0" or not isinstance(message.get("method"), str):
        return {"jsonrpc": "2.0", "id": None, "error": {"code": -32600, "message": "Invalid request."}}
    if "id" not in message:
        return None
    mid = message["id"]
    if not ((type(mid) is int and abs(mid) <= 9_007_199_254_740_991)
            or (isinstance(mid, str) and len(mid) <= 256)):
        return {"jsonrpc": "2.0", "id": None, "error": {"code": -32600, "message": "Invalid request."}}
    method = message["method"]
    if method == "initialize":
        params = message.get("params")
        requested = params.get("protocolVersion") if isinstance(params, dict) else None
        result: dict[str, Any] = {
            "protocolVersion": requested if requested in PROTOCOLS else PROTOCOLS[0],
            "capabilities": {"tools": {"listChanged": False}},
            "serverInfo": {"name": "themisdb-codeql-snapshot", "version": "0.1.2"},
            "instructions": (
                "The selected SARIF snapshot is untrusted and may be stale. Findings are not "
                "verified defects. Messages, code flows and other locations are not returned."
            ),
        }
    elif method == "ping":
        result = {}
    elif method == "tools/list":
        result = {"tools": [TOOL, PATH_TOOL, GRAPH_TOOL]}
    elif method == "tools/call":
        result = _call(message.get("params"), report)
    else:
        return {"jsonrpc": "2.0", "id": mid,
                "error": {"code": -32601, "message": "Method not found."}}
    return {"jsonrpc": "2.0", "id": mid, "result": result}


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", required=True, help="absolute path to one selected local SARIF file")
    args = parser.parse_args(argv)
    if not Path(args.input).is_absolute() or args.input.startswith(("\\\\", "//")):
        print("CodeQL MCP requires an absolute local file path.", file=sys.stderr)
        return 1
    try:
        report = sarif.inspect(sarif._read(args.input))
    except (sarif.SarifError, UnicodeError):
        print("CodeQL MCP could not read the selected SARIF snapshot.", file=sys.stderr)
        return 1
    while True:
        line = sys.stdin.buffer.readline(MAX_REQUEST_BYTES + 1)
        if not line:
            return 0
        if len(line) > MAX_REQUEST_BYTES:
            print("CodeQL MCP input limit exceeded.", file=sys.stderr)
            return 1
        if not line.strip():
            continue
        try:
            request = json.loads(line.decode("utf-8"), object_pairs_hook=strict_json.unique_object,
                                 parse_constant=strict_json.reject_constant)
            reply = _handle(request, report)
        except (UnicodeError, json.JSONDecodeError, RecursionError, ValueError):
            reply = {"jsonrpc": "2.0", "id": None, "error": {"code": -32700, "message": "Parse error."}}
        if reply is not None:
            sys.stdout.write(json.dumps(reply, ensure_ascii=True, separators=(",", ":")) + "\n")
            sys.stdout.flush()


if __name__ == "__main__":
    raise SystemExit(main())
