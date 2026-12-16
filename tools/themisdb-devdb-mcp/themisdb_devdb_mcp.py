#!/usr/bin/env python3
"""ThemisDB developer-database MCP adapter (stdio transport).

Exposes the REST API of the local ThemisDB developer instance
(docker/docker-compose.devdb.yml) as Model Context Protocol tools so that
GitHub Copilot in VS Code can store, link and search development artefacts
(issues, PRs, chats, code references) in ThemisDB.

Dependency-free: uses only the Python standard library. JSON-RPC messages are
exchanged as newline-delimited JSON on stdin/stdout; diagnostics go to stderr.

Environment:
    THEMIS_DEVDB_URL              Base URL (default http://127.0.0.1:28080)
    THEMIS_DEVDB_TIMEOUT          Per-request timeout in seconds (default 15)
    THEMIS_DEVDB_LLM_TIMEOUT      Inference timeout in seconds (default 180)
    THEMIS_DEVDB_BEARER_TOKEN     Optional bearer token; use HTTPS or loopback HTTP.
    THEMIS_DEVDB_ALLOW_GRAPH_WRITES  Set to 1 only after validating the graph schema.
    THEMIS_DEVDB_ALLOW_TRAVERSE   Set to 1 to enable themis_graph_traverse.
                                  Disabled by default because runtime images
                                  built before the AuditLogger lock fix
                                  (src/utils/audit_logger.cpp logErrorContext)
                                  deadlock the whole HTTP server on traversal.
"""

from __future__ import annotations

import http.client
import ipaddress
import json
import math
import os
import re
import sys
import urllib.error
import urllib.parse
import urllib.request
from typing import Any, Callable

SERVER_NAME = "themisdb-devdb"
SERVER_VERSION = "0.1.0"
SUPPORTED_PROTOCOLS = ("2025-06-18", "2025-03-26", "2024-11-05")

BASE_URL = os.environ.get("THEMIS_DEVDB_URL", "http://127.0.0.1:28080").rstrip("/")
TIMEOUT = float(os.environ.get("THEMIS_DEVDB_TIMEOUT", "15"))
LLM_TIMEOUT = float(os.environ.get("THEMIS_DEVDB_LLM_TIMEOUT", "180"))
BEARER_TOKEN = os.environ.get("THEMIS_DEVDB_BEARER_TOKEN", "")
ALLOW_GRAPH_WRITES = os.environ.get("THEMIS_DEVDB_ALLOW_GRAPH_WRITES", "0") == "1"
ALLOW_TRAVERSE = os.environ.get("THEMIS_DEVDB_ALLOW_TRAVERSE", "0") == "1"
MAX_RESULT_CHARS = 60_000
TRACE_ISSUE_MAX_RESPONSE_BYTES = 262_144
TRACE_ISSUE_MAX_NUMBER = 9_007_199_254_740_991
ISSUE_SCAN_MAX_OFFSET = 10_000
ISSUE_SCAN_MAX_LIMIT = 50
ISSUE_TITLE_CANDIDATE_MAX_LIMIT = 20
ISSUE_TITLE_CANDIDATE_MAX_RESPONSE_BYTES = 65_536
PR_PATH_SCOPE_MAX_FILES = 2_999
PR_PATH_SCOPE_MAX_PATH_BYTES = 4_096
PR_PATH_SCOPE_RULES = {
    "src_paths": (
        "distinct repository-relative POSIX paths starting exactly with 'src/' "
        "(case-sensitive)"
    ),
    "tests_paths": (
        "distinct repository-relative POSIX paths starting exactly with 'tests/' "
        "(case-sensitive)"
    ),
    "docs_markdown_paths": (
        "distinct repository-relative POSIX paths starting exactly with 'docs/' "
        "and ending in '.md' or '.markdown' (case-sensitive)"
    ),
}
JSON_TEXT_ARRAY_FIELDS_BY_TABLE = {
    "issues": frozenset({"labels"}),
    "prs": frozenset({"fixes", "files"}),
    "pr_file_sets": frozenset({"files"}),
    "pr_commit_sets": frozenset({"commits"}),
    "chats": frozenset({"refs"}),
}
JSON_TEXT_ARRAY_FIELDS = frozenset().union(*JSON_TEXT_ARRAY_FIELDS_BY_TABLE.values())


class ToolError(Exception):
    """Raised for invalid tool input or failed ThemisDB calls; reported as isError."""


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req: Any, fp: Any, code: int, msg: str,
                         headers: Any, newurl: str) -> None:
        return None


def _authenticated_opener(url: str, headers: dict[str, str]) -> Any:
    if not re.fullmatch(r"[A-Za-z0-9._~+/\-]+=*", BEARER_TOKEN):
        raise ToolError("Invalid bearer token format")
    parsed = urllib.parse.urlsplit(url)
    if parsed.scheme != "https":
        try:
            is_loopback = ipaddress.ip_address(parsed.hostname or "").is_loopback
        except ValueError:
            is_loopback = parsed.hostname == "localhost"
        if parsed.scheme != "http" or not is_loopback:
            raise ToolError("Bearer tokens require HTTPS or a loopback HTTP address")
    headers["Authorization"] = f"Bearer {BEARER_TOKEN}"
    return urllib.request.build_opener(urllib.request.ProxyHandler({}), _NoRedirect())


def _log(msg: str) -> None:
    print(f"[{SERVER_NAME}] {msg}", file=sys.stderr, flush=True)


def _http(method: str, path: str, body: Any | None = None, *, timeout: float = TIMEOUT) -> Any:
    url = BASE_URL + path
    data = None
    headers = {"Accept": "application/json"}
    if body is not None:
        data = json.dumps(body).encode("utf-8")
        headers["Content-Type"] = "application/json"
    opener = _authenticated_opener(url, headers) if BEARER_TOKEN else None
    req = urllib.request.Request(url, data=data, method=method, headers=headers)
    try:
        open_request = opener.open if opener is not None else urllib.request.urlopen
        with open_request(req, timeout=timeout) as resp:
            raw = resp.read().decode("utf-8", errors="replace")
            status = resp.status
    except urllib.error.HTTPError as exc:
        raw = exc.read().decode("utf-8", errors="replace")
        raise ToolError(f"HTTP {exc.code} {method} {path}: {raw[:2000]}") from None
    except (urllib.error.URLError, TimeoutError, OSError) as exc:
        raise ToolError(
            f"ThemisDB not reachable at {BASE_URL} ({exc}). Start it with: "
            "docker compose -f docker/docker-compose.devdb.yml up -d"
        ) from None
    try:
        payload = json.loads(raw) if raw else {}
    except json.JSONDecodeError:
        payload = {"raw": raw}
    if isinstance(payload, dict):
        payload.setdefault("_http_status", status)
    return payload


def _require(args: dict, *names: str) -> None:
    missing = [n for n in names if args.get(n) in (None, "")]
    if missing:
        raise ToolError(f"missing required argument(s): {', '.join(missing)}")


def _decode_json_strings(values: Any) -> Any:
    """AQL results are returned as JSON-encoded strings; decode them for readability."""
    if not isinstance(values, list):
        return values
    out = []
    for v in values:
        if isinstance(v, str):
            try:
                v = json.loads(v)
            except json.JSONDecodeError:
                pass
        out.append(_decode_json_fields(v))
    return out


def _decode_json_fields(value: Any) -> Any:
    if isinstance(value, list):
        return [_decode_json_fields(item) for item in value]
    if not isinstance(value, dict):
        return value

    decoded = {}
    for field, item in value.items():
        if field in JSON_TEXT_ARRAY_FIELDS and isinstance(item, str):
            try:
                parsed = json.loads(item)
            except json.JSONDecodeError:
                parsed = item
            if isinstance(parsed, list):
                item = parsed
        decoded[field] = _decode_json_fields(item)
    return decoded


def _encode_json_fields(table: str, document: dict) -> dict:
    encoded = dict(document)
    for field in JSON_TEXT_ARRAY_FIELDS_BY_TABLE.get(table, ()):
        if field not in encoded:
            continue
        value = encoded[field]
        if not isinstance(value, list):
            raise ToolError(f"{table}.{field} must be a JSON array")
        encoded[field] = json.dumps(value, ensure_ascii=False, separators=(",", ":"))
    return encoded


def _entity_key(table: str, pk: str) -> str:
    if ":" in table:
        raise ToolError("table must not contain ':'")
    return f"{table}:{pk}"


# -- Tool implementations ----------------------------------------------------

def t_health(_: dict) -> Any:
    return {"base_url": BASE_URL, "health": _http("GET", "/health"),
            "version": _http("GET", "/version"), "traverse_enabled": ALLOW_TRAVERSE,
            "graph_writes_enabled": ALLOW_GRAPH_WRITES,
            "vector_insert_search_load_enabled": False}


def t_aql_query(a: dict) -> Any:
    _require(a, "query")
    body: dict[str, Any] = {"query": a["query"], "allow_full_scan": bool(a.get("allow_full_scan", True))}
    if a.get("bind_vars"):
        body["bindVars"] = a["bind_vars"]
    res = _http("POST", "/query/aql", body)
    if isinstance(res, dict) and "result" in res:
        res["result"] = _decode_json_strings(res["result"])
        res.pop("entities", None)
    return res


def t_put_entity(a: dict) -> Any:
    _require(a, "table", "pk", "document")
    if not isinstance(a["document"], dict):
        raise ToolError("document must be a JSON object")
    key = _entity_key(a["table"], str(a["pk"]))
    stored_document = _encode_json_fields(a["table"], a["document"])
    result = _http("PUT", f"/entities/{urllib.parse.quote(key, safe=':')}", {
        "key": key,
        "blob": json.dumps(stored_document, ensure_ascii=False),
    })
    if (
        not isinstance(result, dict)
        or result.get("success") is not True
        or result.get("key") != key
    ):
        raise ToolError("DevDB did not confirm the entity upsert")
    return result


def t_put_entities(a: dict) -> Any:
    _require(a, "table", "items")
    written, errors = 0, []
    for item in a["items"]:
        try:
            t_put_entity({"table": a["table"], "pk": item.get("pk"), "document": item.get("document")})
            written += 1
        except ToolError as exc:
            errors.append({"pk": item.get("pk"), "error": str(exc)[:300]})
    return {"written": written, "failed": len(errors), "errors": errors[:20]}


def t_get_entity(a: dict) -> Any:
    _require(a, "table", "pk")
    key = urllib.parse.quote(_entity_key(a["table"], str(a["pk"])), safe=":")
    try:
        return _http("GET", f"/entities/{key}")
    except ToolError as exc:
        if "invalid path segment" in str(exc):
            raise ToolError(
                f"{exc}\nThis runtime image predates the entity path fix (commit 2416cb2ac6). "
                "Use themis_aql_query, e.g. FOR d IN <table> RETURN d."
            ) from None
        raise


def _trace_entity(table: str, number: int, *, optional: bool = False) -> dict | None:
    try:
        result = t_get_entity({"table": table, "pk": str(number)})
    except ToolError as exc:
        if optional and str(exc).startswith(f"HTTP 404 GET /entities/{table}:{number}:"):
            return None
        raise
    try:
        blob = result["blob"]
        if not isinstance(blob, str):
            raise ValueError("blob is not a string")
        document = json.loads(blob)
        if not isinstance(document, dict):
            raise ValueError("document is not an object")
        return _decode_json_fields(document)
    except (KeyError, TypeError, ValueError) as exc:
        raise ToolError(f"{table}:{number}: invalid entity: {exc}") from exc


def _trace_snapshot(table: str, number: int, offset: int, limit: int) -> dict:
    document = _trace_entity(table, number, optional=True)
    if document is None:
        return {"status": "not_imported"}
    is_files = table == "pr_file_sets"
    kind = "file" if is_files else "commit"
    field = "files" if is_files else "commits"
    items = document.get(field)
    if (
        document.get("id") != f"pr_{kind}_set:{number}"
        or type(document.get("number")) is not int or document["number"] != number
        or document.get("repository") != "makr-code/ThemisDB"
        or document.get("pr") != f"pr:{number}"
        or document.get(f"{field}_complete") is not True
        or not isinstance(items, list)
        or type(document.get(f"{kind}_count")) is not int
        or document[f"{kind}_count"] != len(items)
        or not all(isinstance(document.get(key), str)
                   and re.fullmatch(r"[0-9a-f]{40}", document[key])
                   for key in ("head_sha", "base_sha"))
    ):
        raise ToolError(f"{table}:{number}: invalid snapshot")
    if is_files:
        valid = all(isinstance(item, dict)
                    and isinstance(item.get("path"), str) and item["path"]
                    and isinstance(item.get("status"), str) and item["status"]
                    and ("previous_path" not in item
                         or isinstance(item["previous_path"], str) and item["previous_path"])
                    and (item["status"] != "renamed" or "previous_path" in item)
                    for item in items)
    else:
        valid = all(isinstance(item, str) and re.fullmatch(r"[0-9a-f]{40}", item)
                    for item in items) and len(set(items)) == len(items)
    if not valid:
        raise ToolError(f"{table}:{number}: invalid snapshot items")
    return {
        "status": "stored_snapshot", "head_sha": document["head_sha"],
        "base_sha": document["base_sha"], "total": len(items),
        "offset": offset, "limit": limit, "items": items[offset:offset + limit],
    }


def t_trace_pr(a: dict) -> Any:
    number, offset, limit = a.get("number"), a.get("offset", 0), a.get("limit", 20)
    if type(number) is not int or number <= 0:
        raise ToolError("number must be a positive integer")
    if type(offset) is not int or offset < 0:
        raise ToolError("offset must be a non-negative integer")
    if type(limit) is not int or not 1 <= limit <= 100:
        raise ToolError("limit must be an integer between 1 and 100")
    pr = _trace_entity("prs", number)
    if (
        pr is None or pr.get("id") != f"pr:{number}"
        or type(pr.get("number")) is not int or pr["number"] != number
        or pr.get("url") != f"https://github.com/makr-code/ThemisDB/pull/{number}"
        or not isinstance(pr.get("title"), str)
        or not isinstance(pr.get("fixes"), list)
        or not all(isinstance(ref, str) and re.fullmatch(r"issue:[1-9][0-9]*", ref)
                   for ref in pr["fixes"])
    ):
        raise ToolError(f"prs:{number}: invalid PR metadata")
    files = _trace_snapshot("pr_file_sets", number, offset, limit)
    commits = _trace_snapshot("pr_commit_sets", number, offset, limit)
    snapshots_match = None
    if files["status"] == commits["status"] == "stored_snapshot":
        snapshots_match = (files["head_sha"], files["base_sha"]) == (
            commits["head_sha"], commits["base_sha"])
    result = {
        "pr": {"id": pr["id"], "number": number, "title": pr["title"], "url": pr["url"]},
        "issue_links": pr["fixes"], "issue_links_source": "parsed_closing_references_only",
        "files": files, "commits": commits,
        "snapshots_match": snapshots_match, "freshness": "not_checked_against_github",
    }
    if len(json.dumps(result, ensure_ascii=False, indent=2)) > MAX_RESULT_CHARS:
        raise ToolError("Trace result exceeds MCP output limit; reduce limit")
    return result


class _TraceIssueReadError(Exception):
    def __init__(self, status: str):
        self.status = status


def _trace_issue_json(raw: str | bytes) -> Any:
    def unique_object(pairs: list[tuple[str, Any]]) -> dict:
        result = {}
        for key, value in pairs:
            if key in result:
                raise ValueError("duplicate key")
            result[key] = value
        return result

    def invalid_constant(_: str) -> None:
        raise ValueError("invalid number")

    return json.loads(raw, object_pairs_hook=unique_object, parse_constant=invalid_constant)


def _trace_issue_entity(table: str, number: int) -> dict | None:
    path = f"/entities/{table}:{number}"
    url = BASE_URL + path
    headers = {"Accept": "application/json"}
    try:
        opener = (_authenticated_opener(url, headers) if BEARER_TOKEN else
                  urllib.request.build_opener(urllib.request.ProxyHandler({}), _NoRedirect()))
        req = urllib.request.Request(url, method="GET", headers=headers)
        with opener.open(req, timeout=TIMEOUT) as response:
            raw = response.read(TRACE_ISSUE_MAX_RESPONSE_BYTES + 1)
        if len(raw) > TRACE_ISSUE_MAX_RESPONSE_BYTES:
            raise _TraceIssueReadError("invalid")
        envelope = _trace_issue_json(raw)
        if not isinstance(envelope, dict) or not isinstance(envelope.get("blob"), str):
            raise _TraceIssueReadError("invalid")
        document = _trace_issue_json(envelope["blob"])
        if not isinstance(document, dict):
            raise _TraceIssueReadError("invalid")
        return document
    except urllib.error.HTTPError as exc:
        code = exc.code
        exc.close()
        if code == 404:
            return None
        raise _TraceIssueReadError("read_error") from None
    except (urllib.error.URLError, TimeoutError, OSError, http.client.HTTPException, ToolError):
        raise _TraceIssueReadError("read_error") from None
    except (ValueError, UnicodeError, RecursionError):
        raise _TraceIssueReadError("invalid") from None


def _unverifiable_pr_path_scope(number: int, reason: str) -> dict:
    return {
        "status": "unverifiable",
        "pr_number": number,
        "scope": "one caller-selected PR's stored pr_file_sets snapshot only",
        "path_unit": (
            "distinct file.path values plus previous_path values on rename records; "
            "both rename endpoints count and duplicate paths count once"
        ),
        "path_rules": PR_PATH_SCOPE_RULES,
        "reason": reason,
        "global_completeness": "not_established",
        "freshness": "not_checked_against_github",
    }


def _valid_pr_scope_path(path: Any) -> bool:
    if not isinstance(path, str) or not path or path.startswith("/") or "\\" in path:
        return False
    try:
        encoded = path.encode("utf-8")
    except UnicodeEncodeError:
        return False
    if len(encoded) > PR_PATH_SCOPE_MAX_PATH_BYTES or any(
        ord(char) < 0x20 or ord(char) == 0x7f for char in path
    ):
        return False
    return all(part not in ("", ".", "..") for part in path.split("/"))


def _summarize_pr_file_snapshot(document: dict, number: int) -> dict:
    if (
        document.get("id") != f"pr_file_set:{number}"
        or type(document.get("number")) is not int or document["number"] != number
        or document.get("repository") != "makr-code/ThemisDB"
        or document.get("pr") != f"pr:{number}"
        or not all(isinstance(document.get(key), str)
                   and re.fullmatch(r"[0-9a-f]{40}", document[key])
                   for key in ("head_sha", "base_sha"))
    ):
        return _unverifiable_pr_path_scope(number, "snapshot_metadata_invalid")
    if document.get("files_complete") is not True:
        return _unverifiable_pr_path_scope(number, "snapshot_not_marked_complete")

    files = document.get("files")
    file_count = document.get("file_count")
    if (
        not isinstance(files, list)
        or type(file_count) is not int
        or file_count != len(files)
    ):
        return _unverifiable_pr_path_scope(number, "snapshot_file_count_mismatch")
    if len(files) > PR_PATH_SCOPE_MAX_FILES:
        return _unverifiable_pr_path_scope(number, "snapshot_exceeds_supported_file_limit")

    current_paths: dict[str, set[str]] = {}
    touched_paths: set[str] = set()
    valid_statuses = {"added", "removed", "modified", "renamed"}
    for item in files:
        status = item.get("status") if isinstance(item, dict) else None
        if (
            not isinstance(item, dict)
            or not isinstance(status, str) or status not in valid_statuses
            or not _valid_pr_scope_path(item.get("path"))
            or ("previous_path" in item and not _valid_pr_scope_path(item["previous_path"]))
            or ("previous_path" in item and status != "renamed")
            or (status == "renamed" and "previous_path" not in item)
            or not set(item).issubset({"path", "status", "previous_path"})
        ):
            return _unverifiable_pr_path_scope(number, "snapshot_file_entry_invalid")
        current_path = item["path"]
        previous_statuses = current_paths.get(current_path, set())
        if previous_statuses and (
            status in previous_statuses or previous_statuses | {status} != {"added", "removed"}
        ):
            return _unverifiable_pr_path_scope(number, "snapshot_file_entry_invalid")
        current_paths.setdefault(current_path, set()).add(status)
        touched_paths.add(current_path)
        if "previous_path" in item:
            touched_paths.add(item["previous_path"])

    changed_path_count = document.get("changed_path_count")
    if (
        "changed_path_count" in document
        and (type(changed_path_count) is not int or changed_path_count != len(current_paths))
    ):
        return _unverifiable_pr_path_scope(number, "snapshot_changed_path_count_mismatch")

    return {
        "status": "observed",
        "pr_number": number,
        "scope": "one caller-selected PR's stored pr_file_sets snapshot only",
        "path_unit": (
            "distinct file.path values plus previous_path values on rename records; "
            "both rename endpoints count and duplicate paths count once"
        ),
        "path_rules": PR_PATH_SCOPE_RULES,
        "unique_paths_examined": len(touched_paths),
        "path_counts": {
            "src_paths": sum(path.startswith("src/") for path in touched_paths),
            "tests_paths": sum(path.startswith("tests/") for path in touched_paths),
            "docs_markdown_paths": sum(
                path.startswith("docs/") and path.endswith((".md", ".markdown"))
                for path in touched_paths
            ),
        },
        "snapshot": {
            "status": "declared_complete_and_metadata_consistent",
            "head_sha": document["head_sha"],
            "base_sha": document["base_sha"],
        },
        "global_completeness": "not_established",
        "freshness": "not_checked_against_github",
    }


def t_analyze_pr_path_scope(a: dict) -> Any:
    if not isinstance(a, dict) or set(a) != {"number"}:
        raise ToolError("number is required; no other arguments are accepted")
    number = a["number"]
    if type(number) is not int or not 1 <= number <= TRACE_ISSUE_MAX_NUMBER:
        raise ToolError("number must be a positive safe integer")

    try:
        snapshot = _trace_issue_entity("pr_file_sets", number)
    except _TraceIssueReadError as exc:
        if exc.status != "invalid":
            raise ToolError("PR file snapshot could not be read") from None
        return _unverifiable_pr_path_scope(number, "snapshot_invalid_or_over_limit")
    if snapshot is None:
        return _unverifiable_pr_path_scope(number, "snapshot_not_imported")

    return _summarize_pr_file_snapshot(snapshot, number)


def _trace_issue_metadata(document: dict, table: str, number: int) -> dict | None:
    kind, url_kind = ("issue", "issues") if table == "issues" else ("pr", "pull")
    title = document.get("title")
    if (document.get("id") != f"{kind}:{number}"
            or type(document.get("number")) is not int or document["number"] != number
            or document.get("url") != f"https://github.com/makr-code/ThemisDB/{url_kind}/{number}"
            or not isinstance(title, str) or len(title) > 512
            or any(ord(char) < 32 or 0x7f <= ord(char) <= 0x9f
                   or 0xd800 <= ord(char) <= 0xdfff for char in title)
            or document.get("state") not in ("open", "closed")):
        return None
    return {"id": document["id"], "number": number, "title": title,
            "state": document["state"], "url": document["url"]}


def t_trace_issue(a: dict) -> Any:
    if not isinstance(a, dict) or set(a) != {"number", "pr_numbers"}:
        raise ToolError("number and pr_numbers are required; no other arguments are accepted")
    number, candidates = a.get("number"), a.get("pr_numbers")
    valid_number = lambda n: type(n) is int and 1 <= n <= TRACE_ISSUE_MAX_NUMBER
    if not valid_number(number):
        raise ToolError("number must be a positive safe integer")
    if (not isinstance(candidates, list) or not 1 <= len(candidates) <= 20
            or not all(valid_number(n) for n in candidates)
            or len(set(candidates)) != len(candidates)):
        raise ToolError("pr_numbers must contain 1 to 20 distinct positive safe integers")

    try:
        issue = _trace_issue_entity("issues", number)
    except _TraceIssueReadError:
        raise ToolError("issue entity could not be read or is invalid") from None
    metadata = None if issue is None else _trace_issue_metadata(issue, "issues", number)
    if issue is not None and metadata is None:
        raise ToolError("issue entity has invalid metadata")

    results = []
    stopped = False
    for candidate in candidates:
        row: dict[str, Any] = {"number": candidate}
        if stopped:
            row["status"] = "not_checked"
            results.append(row)
            continue
        try:
            pr = _trace_issue_entity("prs", candidate)
        except _TraceIssueReadError as exc:
            row["status"] = exc.status
            stopped = exc.status == "read_error"
            results.append(row)
            continue
        if pr is None:
            row["status"] = "not_imported"
        else:
            pr_metadata = _trace_issue_metadata(pr, "prs", candidate)
            fixes = pr.get("fixes")
            if (pr_metadata is None or not isinstance(fixes, list)
                    or not all(isinstance(ref, str)
                               and re.fullmatch(r"issue:[1-9][0-9]{0,15}", ref)
                               and int(ref[6:]) <= TRACE_ISSUE_MAX_NUMBER for ref in fixes)
                    or len(fixes) != len(set(fixes))):
                row["status"] = "invalid"
            elif f"issue:{number}" in fixes:
                row.update({"status": "matched", "pr": pr_metadata})
            else:
                row["status"] = "not_matched"
        results.append(row)
    result = {
        "issue": {"status": "stored_metadata", "metadata": metadata} if issue is not None
                 else {"status": "not_imported"},
        "coverage": "caller_selected_only",
        "selected_scan_complete": all(row["status"] in ("matched", "not_matched") for row in results),
        "evidence": "parsed_closing_references_only",
        "freshness": "not_checked_against_github",
        "candidates": results,
    }
    if len(json.dumps(result, ensure_ascii=False, indent=2)) > MAX_RESULT_CHARS:
        raise ToolError("Trace result exceeds MCP output limit")
    return result


def _issue_scan_query(offset: int, limit: int) -> list:
    query = f"FOR p IN prs LIMIT {offset}, {limit} RETURN {{number:p.number,fixes:p.fixes}}"
    body = json.dumps({"query": query, "allow_full_scan": True}).encode("utf-8")
    url = BASE_URL + "/query/aql"
    headers = {"Accept": "application/json", "Content-Type": "application/json"}
    try:
        opener = (_authenticated_opener(url, headers) if BEARER_TOKEN else
                  urllib.request.build_opener(urllib.request.ProxyHandler({}), _NoRedirect()))
        request = urllib.request.Request(url, data=body, method="POST", headers=headers)
        with opener.open(request, timeout=TIMEOUT) as response:
            if response.status != 200:
                raise ToolError("AQL scan returned an unexpected HTTP status")
            raw = response.read(TRACE_ISSUE_MAX_RESPONSE_BYTES + 1)
        if len(raw) > TRACE_ISSUE_MAX_RESPONSE_BYTES:
            raise ToolError("AQL scan response exceeds 256 KiB")
        payload = _trace_issue_json(raw)
    except urllib.error.HTTPError as exc:
        code = exc.code
        exc.close()
        raise ToolError(f"AQL scan request failed (HTTP {code})") from None
    except (urllib.error.URLError, TimeoutError, OSError, http.client.HTTPException):
        raise ToolError("AQL scan request failed or timed out") from None
    except (ValueError, UnicodeError, RecursionError):
        raise ToolError("AQL scan response is invalid JSON") from None
    if (not isinstance(payload, dict) or payload.get("table") != "prs"
            or not isinstance(payload.get("result"), list)
            or type(payload.get("count")) is not int
            or payload["count"] != len(payload["result"])
            or payload["count"] > limit
            or ("entities" in payload and payload["entities"] != payload["result"])):
        raise ToolError("AQL scan response has an invalid envelope")
    return payload["result"]


def t_scan_issue_prs(a: dict) -> Any:
    if (not isinstance(a, dict) or "number" not in a
            or set(a) - {"number", "offset", "limit"}):
        raise ToolError("number is required; only offset and limit are optional")
    number, offset, limit = a["number"], a.get("offset", 0), a.get("limit", 20)
    if type(number) is not int or not 1 <= number <= TRACE_ISSUE_MAX_NUMBER:
        raise ToolError("number must be a positive safe integer")
    if type(offset) is not int or not 0 <= offset <= ISSUE_SCAN_MAX_OFFSET:
        raise ToolError(f"offset must be an integer from 0 to {ISSUE_SCAN_MAX_OFFSET}")
    if type(limit) is not int or not 1 <= limit <= ISSUE_SCAN_MAX_LIMIT:
        raise ToolError(f"limit must be an integer from 1 to {ISSUE_SCAN_MAX_LIMIT}")

    projected = _issue_scan_query(offset, limit)
    rows = []
    number_counts: dict[int, int] = {}
    for index, value in enumerate(projected):
        row: dict[str, Any] = {"position_in_page": index}
        pr_number = value.get("number") if isinstance(value, dict) else None
        # The standard AQL evaluator emits numeric fields as JSON doubles.
        if (type(pr_number) not in (int, float)
                or not 1 <= pr_number <= TRACE_ISSUE_MAX_NUMBER
                or not math.isfinite(pr_number)
                or int(pr_number) != pr_number):
            row.update(status="unverifiable", reason="invalid_pr_number")
        else:
            pr_number = int(pr_number)
            row["number"] = pr_number
            number_counts[pr_number] = number_counts.get(pr_number, 0) + 1
            fixes = value.get("fixes")
            if fixes is None:
                row.update(status="unverifiable", reason="missing_or_null_fixes")
            elif (not isinstance(fixes, list)
                    or not all(isinstance(ref, str)
                               and re.fullmatch(r"issue:[1-9][0-9]{0,15}", ref)
                               and int(ref[6:]) <= TRACE_ISSUE_MAX_NUMBER for ref in fixes)
                    or len(fixes) != len(set(fixes))):
                row.update(status="unverifiable", reason="invalid_fixes")
            else:
                row["status"] = "matched" if f"issue:{number}" in fixes else "not_matched"
        rows.append(row)
    for row in rows:
        if "number" in row and number_counts[row["number"]] > 1:
            row.update(status="unverifiable", reason="duplicate_pr_number")

    checkable = bool(rows) and all(row["status"] != "unverifiable" for row in rows)
    next_offset = offset + limit
    continuation = (next_offset if len(rows) == limit and next_offset <= ISSUE_SCAN_MAX_OFFSET
                    else None)
    return {
        "status": "partial" if checkable else "unverifiable",
        "coverage": "single_unordered_page_only",
        "global_completeness": "not_established",
        "issue_existence": "not_checked",
        "evidence": "parsed_closing_references_only",
        "freshness": "not_checked_against_github",
        "snapshot": "not_atomic_page_order_not_stable",
        "server_scan_bound": "limit_applied_after_fetch",
        "issue_number": number,
        "diagnostic": ("missing_or_null_fixes_may_indicate_old_runtime_or_invalid_record"
                       if any(row.get("reason") == "missing_or_null_fixes" for row in rows)
                       else None),
        "offset": offset, "limit": limit, "returned_rows": len(rows),
        "suggested_next_offset": continuation,
        "empty_page_projection": "not_observed" if not rows else None,
        "candidates": rows,
    }


def _issue_title_search(title: str, limit: int) -> list:
    body = json.dumps({
        "table": "prs", "column": "title", "query": title, "limit": limit,
    }).encode("utf-8")
    url = BASE_URL + "/search/fulltext"
    headers = {"Accept": "application/json", "Content-Type": "application/json"}
    try:
        opener = (_authenticated_opener(url, headers) if BEARER_TOKEN else
                  urllib.request.build_opener(urllib.request.ProxyHandler({}), _NoRedirect()))
        request = urllib.request.Request(url, data=body, method="POST", headers=headers)
        with opener.open(request, timeout=TIMEOUT) as response:
            if response.status != 200:
                raise ToolError("Indexed PR-title search returned an unexpected HTTP status")
            raw = response.read(ISSUE_TITLE_CANDIDATE_MAX_RESPONSE_BYTES + 1)
        if len(raw) > ISSUE_TITLE_CANDIDATE_MAX_RESPONSE_BYTES:
            raise ToolError("Indexed PR-title search response exceeds 64 KiB")
        payload = _trace_issue_json(raw.decode("utf-8"))
    except urllib.error.HTTPError as exc:
        code = exc.code
        exc.close()
        raise ToolError(
            f"Indexed PR-title search failed (HTTP {code}); no AQL fallback was attempted"
        ) from None
    except (urllib.error.URLError, TimeoutError, OSError, http.client.HTTPException):
        raise ToolError(
            "Indexed PR-title search failed or timed out; no AQL fallback was attempted"
        ) from None
    except (ValueError, UnicodeError, RecursionError):
        raise ToolError("Indexed PR-title search response is invalid JSON") from None
    if (not isinstance(payload, dict) or payload.get("table") != "prs"
            or payload.get("column") != "title" or payload.get("query") != title
            or not isinstance(payload.get("results"), list)
            or type(payload.get("count")) is not int
            or payload["count"] != len(payload["results"])
            or payload["count"] > limit):
        raise ToolError("Indexed PR-title search response has an invalid envelope")
    return payload["results"]


def _issue_candidate_search_failure(number: int, status: str) -> dict:
    return {
        "status": status,
        "candidate_generation": "bm25_pr_title_index_using_stored_issue_title",
        "coverage": "indexed_pr_title_top_n_only",
        "global_completeness": "not_established",
        "freshness": "not_checked_against_github",
        "snapshot": "not_atomic_issue_search_and_entity_reads",
        "issue_number": number,
        "selected_scan_complete": False,
        "candidates": [],
    }


def t_suggest_issue_prs(a: dict) -> Any:
    if not isinstance(a, dict) or "number" not in a or set(a) - {"number", "limit"}:
        raise ToolError("number is required; only limit is optional")
    number, limit = a["number"], a.get("limit", 10)
    if type(number) is not int or not 1 <= number <= TRACE_ISSUE_MAX_NUMBER:
        raise ToolError("number must be a positive safe integer")
    if type(limit) is not int or not 1 <= limit <= ISSUE_TITLE_CANDIDATE_MAX_LIMIT:
        raise ToolError(f"limit must be an integer from 1 to {ISSUE_TITLE_CANDIDATE_MAX_LIMIT}")

    try:
        issue = _trace_issue_entity("issues", number)
    except _TraceIssueReadError as exc:
        return _issue_candidate_search_failure(number, exc.status)
    if issue is None:
        return _issue_candidate_search_failure(number, "issue_not_imported")
    issue_metadata = _trace_issue_metadata(issue, "issues", number)
    if issue_metadata is None:
        return _issue_candidate_search_failure(number, "invalid")
    title = issue_metadata["title"]
    if not title.strip():
        return {
            "status": "unsearchable_issue_title",
            "candidate_generation": "bm25_pr_title_index_using_stored_issue_title",
            "coverage": "indexed_pr_title_top_n_only",
            "global_completeness": "not_established",
            "freshness": "not_checked_against_github",
            "snapshot": "not_atomic_issue_search_and_entity_reads",
            "issue_number": number,
            "selected_scan_complete": False,
            "candidates": [],
        }

    hits = _issue_title_search(title, limit)
    candidate_numbers = []
    scores = []
    seen = set()
    for hit in hits:
        if not isinstance(hit, dict):
            raise ToolError("Indexed PR-title search returned an invalid candidate")
        pk, score = hit.get("pk"), hit.get("score")
        if (not isinstance(pk, str) or not re.fullmatch(r"[1-9][0-9]{0,15}", pk)
                or int(pk) > TRACE_ISSUE_MAX_NUMBER
                or type(score) not in (int, float) or not math.isfinite(score)):
            raise ToolError("Indexed PR-title search returned an invalid candidate")
        candidate = int(pk)
        if candidate in seen:
            raise ToolError("Indexed PR-title search returned duplicate PR candidates")
        seen.add(candidate)
        candidate_numbers.append(candidate)
        scores.append(score)

    common = {
        "candidate_generation": "bm25_pr_title_index_using_stored_issue_title",
        "coverage": "indexed_pr_title_top_n_only",
        "global_completeness": "not_established",
        "freshness": "not_checked_against_github",
        "snapshot": "not_atomic_issue_search_and_entity_reads",
        "issue_number": number,
        "limit": limit,
        "returned_candidates": len(candidate_numbers),
        "interpretation": (
            "Title matches are suggestions only. Exact stored closing references are checked "
            "only for candidates whose reads validate; no result proves that no PR references "
            "this issue."
        ),
    }
    if not candidate_numbers:
        return {
            **common,
            "status": "no_title_candidates",
            "selected_scan_complete": False,
            "reference_evidence": "parsed_closing_references_only",
            "candidates": [],
        }

    checked = t_trace_issue({"number": number, "pr_numbers": candidate_numbers})
    candidates = []
    for row, score in zip(checked["candidates"], scores):
        candidate = {**row, "title_score": score}
        candidates.append(candidate)
    selected_complete = checked["selected_scan_complete"]
    return {
        **common,
        "status": "partial" if selected_complete else "unverifiable",
        "issue_status": checked["issue"]["status"],
        "selected_scan_complete": selected_complete,
        "reference_evidence": checked["evidence"],
        "candidates": candidates,
    }


def t_create_edge(a: dict) -> Any:
    if not ALLOW_GRAPH_WRITES:
        raise ToolError(
            "themis_create_edge is disabled: graph adjacency keys can collide when vertex "
            "or edge IDs contain ':', potentially overwriting an edge. Store links in "
            "entity documents until the deployed graph schema is fixed and verified."
        )
    _require(a, "id", "from", "to")
    body: dict[str, Any] = {"id": a["id"], "_from": a["from"], "_to": a["to"]}
    if a.get("label"):
        body["label"] = a["label"]
    for k, v in (a.get("properties") or {}).items():
        body.setdefault(k, v)
    return _http("POST", "/graph/edge", body)


def t_graph_traverse(a: dict) -> Any:
    if not ALLOW_TRAVERSE:
        raise ToolError(
            "themis_graph_traverse is disabled: the current devdb runtime image deadlocks the "
            "HTTP server on /graph/traverse (AuditLogger re-locks file_mu_; fixed in develop). "
            "A newer image also fails on colon-qualified IDs. Enable traversal only after "
            "the deployed image passes both deadlock and qualified-ID tests. "
            "Meanwhile store link targets in entity documents and query them via AQL."
        )
    _require(a, "start_vertex")
    depth = int(a.get("max_depth", 2))
    if not 0 <= depth <= 50:
        raise ToolError("max_depth must be between 0 and 50")
    return _http("POST", "/graph/traverse", {"start_vertex": a["start_vertex"], "max_depth": depth})


def _reject_unverified_vector_operation() -> None:
    raise ToolError(
        "Vector operation disabled in this MCP adapter: server-side model identity "
        "and index-generation compatibility are not enforced. Direct HTTP and other "
        "clients are not protected by this adapter."
    )


def t_vector_insert(a: dict) -> Any:
    _reject_unverified_vector_operation()


def t_vector_search(a: dict) -> Any:
    _reject_unverified_vector_operation()


def t_vector_persist(a: dict) -> Any:
    action = a.get("action", "save")
    if action not in ("save", "load"):
        raise ToolError("action must be 'save' or 'load'")
    if action == "load":
        _reject_unverified_vector_operation()
    config = _http("GET", "/vector/index/config")
    if not isinstance(config, dict) or (
        config.get("hnswEnabled") is not True
        and config.get("fallbackPersistenceSupported") is not True
    ):
        raise ToolError(
            "Vector persistence is unavailable: the server has neither an active HNSW "
            "index nor verified fallback persistence support. Older fallback servers "
            "can report a successful save without a restorable index."
        )
    directory = a.get("directory") or "/data/vector_index"
    return _http("POST", f"/vector/index/{action}", {"directory": directory})


def t_create_fulltext_index(a: dict) -> Any:
    _require(a, "table", "column")
    return _http("POST", "/index/create",
                 {"table": a["table"], "field": a["column"], "column": a["column"], "type": "fulltext"})


def t_fulltext_search(a: dict) -> Any:
    _require(a, "table", "column", "query")
    return _http("POST", "/search/fulltext", {"table": a["table"], "column": a["column"],
                                              "query": a["query"], "limit": int(a.get("limit", 10))})


def t_hybrid_search(a: dict) -> Any:
    _reject_unverified_vector_operation()


def t_llm_infer(a: dict) -> Any:
    _require(a, "prompt")
    if not isinstance(a["prompt"], str):
        raise ToolError("prompt must be a non-empty string")
    body = {k: a[k] for k in ("prompt", "model", "max_tokens", "temperature") if k in a}
    return _http("POST", "/api/v1/llm/inference", body, timeout=LLM_TIMEOUT)


def t_llm_embed(a: dict) -> Any:
    _require(a, "text")
    text = a["text"]
    if not isinstance(text, str) or not text:
        raise ToolError("text must be a non-empty string")
    result = _http("POST", "/api/v1/llm/embed", {"text": text}, timeout=LLM_TIMEOUT)
    if not isinstance(result, dict):
        raise ToolError("Embedding response must be an object")
    vector = result.get("embedding")
    dimension = result.get("dimensions")
    model_id = result.get("model_id")
    if (not isinstance(vector, list) or not vector or
            type(dimension) is not int or dimension != len(vector) or
            not isinstance(model_id, str) or
            re.fullmatch(r"sha256:[0-9a-f]{64}:llama-final-token-l2-v1", model_id) is None):
        raise ToolError("Embedding response has an invalid vector, dimension, or model identity")
    try:
        finite = all(type(value) in (int, float) and math.isfinite(value) for value in vector)
    except OverflowError:
        finite = False
    if not finite:
        raise ToolError("Embedding response contains a non-finite or non-numeric value")
    if not math.isclose(math.hypot(*vector), 1.0, rel_tol=1e-3, abs_tol=1e-4):
        raise ToolError("Embedding response is not a normalized non-zero vector")
    if len(json.dumps(result, ensure_ascii=False, indent=2)) > MAX_RESULT_CHARS:
        raise ToolError("Embedding response exceeds the MCP output limit")
    return result


def t_api_get(a: dict) -> Any:
    _require(a, "path")
    path = a["path"]
    if not path.startswith("/") or ".." in path or "://" in path:
        raise ToolError("path must be an absolute API path such as /vector/index/stats")
    return _http("GET", path)


_STR = {"type": "string"}
_OBJ = {"type": "object"}
_VEC = {"type": "array", "items": {"type": "number"}}
_INT = {"type": "integer"}

# name -> (handler, description, input schema, read-only)
TOOLS: dict[str, tuple[Callable[[dict], Any], str, dict, bool]] = {
    "themis_health": (
        t_health, "Check ThemisDB devdb health, version and adapter settings.",
        {"type": "object", "properties": {}}, True),
    "themis_aql_query": (
        t_aql_query,
        "Run an AQL query, e.g. FOR d IN issues FILTER d.state == \"open\" LIMIT 20 RETURN d. "
        "In the current image FILTER comparisons need literal right-hand values (no bind vars).",
        {"type": "object", "properties": {"query": _STR, "bind_vars": _OBJ,
                                          "allow_full_scan": {"type": "boolean", "default": True}},
         "required": ["query"]}, True),
    "themis_put_entity": (
        t_put_entity, "Idempotently upsert one JSON document under <table>:<pk>.",
        {"type": "object", "properties": {"table": _STR, "pk": _STR, "document": _OBJ},
         "required": ["table", "pk", "document"]}, False),
    "themis_put_entities": (
        t_put_entities, "Upsert documents into one table (items: [{pk, document}]).",
        {"type": "object", "properties": {"table": _STR, "items": {"type": "array", "items": {
            "type": "object", "properties": {"pk": _STR, "document": _OBJ}, "required": ["pk", "document"]}}},
         "required": ["table", "items"]}, False),
    "themis_get_entity": (
        t_get_entity, "Read one document by table and primary key.",
        {"type": "object", "properties": {"table": _STR, "pk": _STR}, "required": ["table", "pk"]}, True),
    "themis_trace_pr": (
        t_trace_pr,
        "Read stored issue links, PR file and commit snapshots without graph writes; "
        "snapshot freshness is not checked against GitHub.",
        {"type": "object", "properties": {
            "number": {"type": "integer", "minimum": 1},
            "offset": {"type": "integer", "minimum": 0, "default": 0},
            "limit": {"type": "integer", "minimum": 1, "maximum": 100, "default": 20}},
         "required": ["number"]}, True),
    "themis_analyze_pr_path_scope": (
        t_analyze_pr_path_scope,
        "Count literal src/, tests/, and docs Markdown paths in one caller-selected, "
        "validated stored PR file snapshot. Counts do not identify missing tests or docs.",
        {"type": "object", "properties": {
            "number": {"type": "integer", "minimum": 1, "maximum": TRACE_ISSUE_MAX_NUMBER}},
         "required": ["number"], "additionalProperties": False}, True),
    "themis_trace_issue": (
        t_trace_issue,
        "Check caller-selected PRs for stored parsed closing references; not a complete scan or current GitHub links.",
        {"type": "object", "properties": {
            "number": {"type": "integer", "minimum": 1, "maximum": TRACE_ISSUE_MAX_NUMBER},
            "pr_numbers": {"type": "array", "minItems": 1, "maxItems": 20,
                           "uniqueItems": True, "items": {"type": "integer", "minimum": 1,
                                                             "maximum": TRACE_ISSUE_MAX_NUMBER}}},
         "required": ["number", "pr_numbers"], "additionalProperties": False}, True),
    "themis_scan_issue_prs": (
        t_scan_issue_prs,
        "Scan one unordered, partial PR page for parsed closing-reference evidence; "
        "each request may scan the entire collection. Not complete or current GitHub links.",
        {"type": "object", "properties": {
            "number": {"type": "integer", "minimum": 1, "maximum": TRACE_ISSUE_MAX_NUMBER},
            "offset": {"type": "integer", "minimum": 0, "maximum": ISSUE_SCAN_MAX_OFFSET, "default": 0},
            "limit": {"type": "integer", "minimum": 1, "maximum": ISSUE_SCAN_MAX_LIMIT, "default": 20}},
         "required": ["number"], "additionalProperties": False}, True),
    "themis_suggest_issue_prs": (
        t_suggest_issue_prs,
        "Suggest top PR-title matches from the existing fulltext index, then check exact stored "
        "closing references for those candidates. Not exhaustive or current GitHub links.",
        {"type": "object", "properties": {
           "number": {"type": "integer", "minimum": 1, "maximum": TRACE_ISSUE_MAX_NUMBER},
           "limit": {"type": "integer", "minimum": 1,
                     "maximum": ISSUE_TITLE_CANDIDATE_MAX_LIMIT, "default": 10}},
         "required": ["number"], "additionalProperties": False}, True),
    "themis_create_edge": (
        t_create_edge,
        "Create a graph edge (disabled unless THEMIS_DEVDB_ALLOW_GRAPH_WRITES=1).",
        {"type": "object", "properties": {"id": _STR, "from": _STR, "to": _STR, "label": _STR, "properties": _OBJ},
         "required": ["id", "from", "to"]}, False),
    "themis_graph_traverse": (
        t_graph_traverse, "BFS traversal from a vertex (disabled unless THEMIS_DEVDB_ALLOW_TRAVERSE=1).",
        {"type": "object", "properties": {"start_vertex": _STR,
                                          "max_depth": {"type": "integer", "minimum": 0, "maximum": 50}},
         "required": ["start_vertex"]}, True),
    "themis_vector_insert": (
        t_vector_insert, "Disabled: server-side model identity is not enforced.",
        {"type": "object", "properties": {"items": {"type": "array", "items": {
            "type": "object", "properties": {"pk": _STR, "vector": _VEC}, "required": ["pk", "vector"]}}},
         "required": ["items"]}, False),
    "themis_vector_search": (
        t_vector_search, "Disabled: server-side model identity is not enforced.",
        {"type": "object", "properties": {"vector": _VEC, "k": _INT}, "required": ["vector"]}, True),
    "themis_vector_persist": (
        t_vector_persist,
        "Save a supported vector index; load is disabled until model identity is enforced.",
        {"type": "object", "properties": {"action": {"type": "string", "enum": ["save", "load"]},
                                          "directory": _STR}}, False),
    "themis_create_fulltext_index": (
        t_create_fulltext_index,
        "Create a fulltext index. Only documents written AFTER index creation are indexed.",
        {"type": "object", "properties": {"table": _STR, "column": _STR}, "required": ["table", "column"]}, False),
    "themis_fulltext_search": (
        t_fulltext_search, "BM25 fulltext search on an indexed column.",
        {"type": "object", "properties": {"table": _STR, "column": _STR, "query": _STR, "limit": _INT},
         "required": ["table", "column", "query"]}, True),
    "themis_hybrid_search": (
        t_hybrid_search, "Disabled: vector model identity is not enforced.",
        {"type": "object", "properties": {"query": _STR, "table": _STR, "k": _INT}, "required": ["query"]}, True),
    "themis_llm_infer": (
        t_llm_infer, "Generate text with the configured local ThemisDB model.",
        {"type": "object", "properties": {
            "prompt": _STR, "model": _STR,
            "max_tokens": {"type": "integer", "minimum": 1, "maximum": 4096},
            "temperature": {"type": "number", "minimum": 0, "maximum": 2}},
         "required": ["prompt"]}, True),
    "themis_llm_embed": (
        t_llm_embed,
        "Compute a real model embedding with a content-derived model identity and dimension.",
        {"type": "object", "properties": {"text": _STR}, "required": ["text"]}, True),
    "themis_api_get": (
        t_api_get, "Read-only GET on any API path, e.g. /vector/index/stats or /api/v1/schema.",
        {"type": "object", "properties": {"path": _STR}, "required": ["path"]}, True),
}


# -- JSON-RPC / MCP plumbing -------------------------------------------------

def _tool_list() -> list[dict]:
    return [{"name": n, "description": d, "inputSchema": s,
             "annotations": {"readOnlyHint": ro, "openWorldHint": False}}
            for n, (_, d, s, ro) in TOOLS.items()]


def _call_tool(params: dict) -> dict:
    name = params.get("name")
    args = params.get("arguments") or {}
    if name not in TOOLS:
        return {"content": [{"type": "text", "text": f"unknown tool: {name}"}], "isError": True}
    try:
        result = TOOLS[name][0](args)
        text = json.dumps(result, ensure_ascii=False, indent=2)
        if len(text) > MAX_RESULT_CHARS:
            text = text[:MAX_RESULT_CHARS] + "\n... (truncated; narrow the query with LIMIT/FILTER)"
        return {"content": [{"type": "text", "text": text}],
                "isError": (
                    name in {"themis_scan_issue_prs", "themis_analyze_pr_path_scope"}
                    and result["status"] == "unverifiable"
                ) or (
                    name == "themis_suggest_issue_prs"
                    and result["status"] in {
                            "unverifiable", "issue_not_imported", "unsearchable_issue_title",
                            "read_error", "invalid",
                    }
                )}
    except ToolError as exc:
        return {"content": [{"type": "text", "text": str(exc)}], "isError": True}
    except (ValueError, TypeError, KeyError) as exc:
        return {"content": [{"type": "text", "text": f"invalid arguments: {exc}"}], "isError": True}


def _handle(msg: dict) -> dict | None:
    method = msg.get("method")
    mid = msg.get("id")
    if mid is None:  # notifications (e.g. notifications/initialized) need no reply
        return None
    if method == "initialize":
        requested = (msg.get("params") or {}).get("protocolVersion")
        version = requested if requested in SUPPORTED_PROTOCOLS else SUPPORTED_PROTOCOLS[0]
        result: dict[str, Any] = {
            "protocolVersion": version,
            "capabilities": {"tools": {"listChanged": False}},
            "serverInfo": {"name": SERVER_NAME, "version": SERVER_VERSION},
            "instructions": "Tools for the local ThemisDB developer database. PR path scope returns "
                            "literal counts from one selected stored snapshot only, not missing-test "
                            "or missing-documentation findings. See .github/skills/themisdb-devdb/SKILL.md.",
        }
    elif method == "ping":
        result = {}
    elif method == "tools/list":
        result = {"tools": _tool_list()}
    elif method == "tools/call":
        result = _call_tool(msg.get("params") or {})
    else:
        return {"jsonrpc": "2.0", "id": mid,
                "error": {"code": -32601, "message": f"method not found: {method}"}}
    return {"jsonrpc": "2.0", "id": mid, "result": result}


def main() -> int:
    stdin = open(sys.stdin.fileno(), "r", encoding="utf-8", newline="\n", closefd=False)
    stdout = open(sys.stdout.fileno(), "w", encoding="utf-8", newline="\n", closefd=False)
    _log(f"started; base_url={BASE_URL} traverse_enabled={ALLOW_TRAVERSE}")
    for line in stdin:
        line = line.strip()
        if not line:
            continue
        try:
            msg = json.loads(line)
        except json.JSONDecodeError as exc:
            reply: dict | None = {"jsonrpc": "2.0", "id": None,
                                  "error": {"code": -32700, "message": f"parse error: {exc}"}}
        else:
            reply = _handle(msg) if isinstance(msg, dict) else None
        if reply is not None:
            stdout.write(json.dumps(reply, ensure_ascii=False) + "\n")
            stdout.flush()
    return 0


if __name__ == "__main__":
    sys.exit(main())
