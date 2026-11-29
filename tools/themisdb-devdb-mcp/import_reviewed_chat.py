#!/usr/bin/env python3
"""Import one explicitly selected, human-reviewed and redacted chat summary.

Input is a UTF-8 JSON object with exactly these fields:
  reviewed_id: stable, non-sensitive identifier selected by the reviewer;
  summary: redacted summary (not a transcript);
  created_at: ISO-8601 timestamp with timezone;
  refs: explicitly evidenced strings of the form issue:N, pr:N, commit:SHA
        (full 40-character lowercase SHA), or file:repository/relative/path.

Example: python tools\\themisdb-devdb-mcp\\import_reviewed_chat.py --input reviewed.json
Apply only after reviewing the file and target:
  ... --input reviewed.json --target http://127.0.0.1:28091
      --apply --confirm-reviewed-redacted

The confirmation is the operator's attestation, not automatic redaction or
truth verification. Never include secrets, personal data or raw transcripts.
References are recorded as supplied, not verified or inferred. The input file
is not removed. One stable key per reviewed_id is overwritten on replay; choose
unique IDs. A failed or interrupted write may have persisted: inspect the target
before retrying. No indexes, graph edges, embeddings, or chat-session discovery
are created. The target must be trusted: transport protection cannot prevent a
server from retaining the submitted data.
"""

from __future__ import annotations

import argparse
import datetime
import hashlib
import ipaddress
import json
import re
import sys
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path
from typing import Any

import themisdb_devdb_mcp as adapter
import strict_json

MAX_INPUT_BYTES = 65536
MAX_SUMMARY_BYTES = 8192
MAX_REFS = 32
MAX_RESPONSE_BYTES = 65536


class ImportError(RuntimeError):
    """An input or write could not be safely accepted."""


def _valid_ref(ref: Any) -> bool:
    if not isinstance(ref, str) or len(ref) > 512:
        return False
    if re.fullmatch(r"(?:issue|pr):[1-9][0-9]{0,18}", ref):
        return True
    if re.fullmatch(r"commit:[0-9a-f]{40}", ref):
        return True
    if not ref.startswith("file:"):
        return False
    path = ref[5:]
    return bool(
        re.fullmatch(r"[A-Za-z0-9_.@+/-]+", path)
        and all(part not in ("", ".", "..") for part in path.split("/"))
    )


def load_document(path: str) -> dict[str, Any]:
    try:
        with Path(path).open("rb") as stream:
            raw = stream.read(MAX_INPUT_BYTES + 1)
        if len(raw) > MAX_INPUT_BYTES:
            raise ImportError("input exceeds size limit")
        data = json.loads(raw.decode("utf-8"), object_pairs_hook=strict_json.unique_object,
                          parse_constant=strict_json.reject_constant)
    except (OSError, UnicodeError, json.JSONDecodeError, RecursionError, ValueError):
        raise ImportError("cannot read valid UTF-8 JSON input") from None
    return validate_document(data)


def validate_document(data: Any) -> dict[str, Any]:
    if not isinstance(data, dict) or set(data) != {
        "reviewed_id", "summary", "created_at", "refs"
    }:
        raise ImportError("input must contain exactly reviewed_id, summary, created_at and refs")
    reviewed_id = data["reviewed_id"]
    if not isinstance(reviewed_id, str) or not re.fullmatch(
        r"[A-Za-z0-9][A-Za-z0-9_.-]{0,127}", reviewed_id
    ):
        raise ImportError("invalid reviewed_id")
    summary = data["summary"]
    try:
        valid_summary = (isinstance(summary, str) and bool(summary.strip())
                         and len(summary.encode("utf-8")) <= MAX_SUMMARY_BYTES)
    except UnicodeError:
        valid_summary = False
    if not valid_summary:
        raise ImportError("invalid summary")
    created_at = data["created_at"]
    try:
        if not isinstance(created_at, str) or len(created_at) > 40:
            raise ValueError
        timestamp = datetime.datetime.fromisoformat(created_at.replace("Z", "+00:00"))
        if timestamp.tzinfo is None or timestamp.utcoffset() is None:
            raise ValueError
    except ValueError:
        raise ImportError("created_at must be an ISO-8601 timestamp with timezone") from None
    refs = data["refs"]
    if (not isinstance(refs, list) or len(refs) > MAX_REFS
            or not all(_valid_ref(ref) for ref in refs)
            or len(set(refs)) != len(refs)):
        raise ImportError("invalid or duplicate explicit references")
    digest = hashlib.sha256(reviewed_id.encode("ascii")).hexdigest()
    return {"id": f"chat:{digest}", "summary": summary,
            "created_at": created_at, "refs": refs}


def _target_url(target: str) -> str:
    try:
        parsed = urllib.parse.urlsplit(target)
        host = parsed.hostname
        port = parsed.port
        if (any(ord(char) <= 32 or ord(char) == 127 for char in target)
                or parsed.scheme not in ("http", "https") or not host
                or "%" in host
                or parsed.username is not None or parsed.password is not None
                or parsed.path not in ("", "/") or parsed.query or parsed.fragment
                or (port is not None and not 1 <= port <= 65535)):
            raise ValueError
        if parsed.scheme == "http":
            try:
                loopback = ipaddress.ip_address(host).is_loopback
            except ValueError:
                loopback = host == "localhost"
            if not loopback:
                raise ValueError
        return target.rstrip("/")
    except ValueError:
        raise ImportError("target must be an HTTPS origin or loopback HTTP origin") from None


def write_document(target: str, document: dict[str, Any]) -> None:
    url = _target_url(target) + "/entities/batch"
    headers = {"Accept": "application/json", "Content-Type": "application/json"}
    try:
        if adapter.BEARER_TOKEN:
            opener = adapter._authenticated_opener(url, headers)
        else:
            opener = urllib.request.build_opener(
                urllib.request.ProxyHandler({}), adapter._NoRedirect()
            )
        operation = {
            "op": "put", "key": "chats:" + document["id"][5:],
            "blob": json.dumps(document, ensure_ascii=False, separators=(",", ":")),
        }
        request = urllib.request.Request(
            url, method="POST", headers=headers,
            data=json.dumps({"operations": [operation]}, ensure_ascii=False).encode("utf-8"),
        )
        with opener.open(request, timeout=adapter.TIMEOUT) as response:
            if not 200 <= response.status < 300:
                raise ImportError("target did not confirm the write")
            raw = response.read(MAX_RESPONSE_BYTES + 1)
        if len(raw) > MAX_RESPONSE_BYTES:
            raise ImportError("target response exceeds size limit")
        result = json.loads(raw.decode("utf-8"), object_pairs_hook=strict_json.unique_object,
                            parse_constant=strict_json.reject_constant)
        if (not isinstance(result, dict) or result.get("success") is not True
                or type(result.get("succeeded")) is not int or result["succeeded"] != 1
                or type(result.get("failed")) is not int or result["failed"] != 0):
            raise ImportError("target did not confirm the complete write")
    except (adapter.ToolError, urllib.error.URLError, OSError, TimeoutError,
            UnicodeError, json.JSONDecodeError, ValueError, RecursionError):
        raise ImportError("target request failed; write state may be uncertain") from None


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--input", required=True, help="one explicitly selected reviewed JSON file")
    parser.add_argument("--target", help="explicit trusted DevDB origin, required for --apply")
    parser.add_argument("--apply", action="store_true", help="write the selected summary")
    parser.add_argument("--confirm-reviewed-redacted", action="store_true",
                        help="attest human review and redaction, including all references")
    args = parser.parse_args(argv)
    if args.apply and (not args.target or not args.confirm_reviewed_redacted):
        parser.error("--apply requires --target and --confirm-reviewed-redacted")
    try:
        document = load_document(args.input)
        if args.target:
            _target_url(args.target)
        if not args.apply:
            print("DRY RUN: one summary validated; no network request or write performed.")
            print("Redaction and evidence require human review; validation cannot verify them.")
            return 0
        write_document(args.target, document)
        print("Imported one reviewed summary. References are unverified supplied evidence.")
        return 0
    except ImportError as exc:
        print(f"Reviewed chat import failed: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
