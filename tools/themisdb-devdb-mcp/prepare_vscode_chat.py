#!/usr/bin/env python3
"""Inspect one VS Code JSON chat export and optionally create an unreviewed draft.

This tool does not discover sessions, contact a server, or import transcripts.
Only explicit same-repository issue and PR URLs in request text and response
Markdown are suggested. Suggestions are not verified relationships.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path
from typing import Any

import import_reviewed_chat as reviewed
import strict_json

MAX_EXPORT_BYTES = 10_000_000
MAX_REQUESTS = 10_000
MAX_SUGGESTIONS = 32
MAX_SAFE_NUMBER = 9_007_199_254_740_991
GITHUB_REFERENCE = re.compile(
    r"(?<![A-Za-z0-9._-])https://github\.com/makr-code/ThemisDB/"
    r"(issues|pull)/([1-9][0-9]{0,15})(?![A-Za-z0-9_])"
)


def inspect_export(path: str) -> tuple[int, list[str], bool]:
    try:
        with Path(path).open("rb") as stream:
            raw = stream.read(MAX_EXPORT_BYTES + 1)
        if len(raw) > MAX_EXPORT_BYTES:
            raise reviewed.ImportError("chat export exceeds size limit")
        data: Any = json.loads(raw.decode("utf-8"), object_pairs_hook=strict_json.unique_object,
                               parse_constant=strict_json.reject_constant)
    except (OSError, UnicodeError, json.JSONDecodeError, RecursionError, ValueError):
        raise reviewed.ImportError("cannot read valid UTF-8 chat export") from None
    if (not isinstance(data, dict) or not isinstance(data.get("responderUsername"), str)
            or not isinstance(data.get("requests"), list)
            or len(data["requests"]) > MAX_REQUESTS):
        raise reviewed.ImportError("invalid or unsupported VS Code chat export")

    refs: set[str] = set()
    truncated = False

    def collect(text: str) -> None:
        nonlocal truncated
        for match in GITHUB_REFERENCE.finditer(text):
            number = int(match.group(2))
            if number > MAX_SAFE_NUMBER:
                continue
            ref = f"{'issue' if match.group(1) == 'issues' else 'pr'}:{number}"
            if ref not in refs and len(refs) >= MAX_SUGGESTIONS:
                truncated = True
            else:
                refs.add(ref)

    for request in data["requests"]:
        if not isinstance(request, dict):
            raise reviewed.ImportError("invalid chat request")
        message = request.get("message")
        text = message.get("text") if isinstance(message, dict) else message
        if not isinstance(text, str):
            raise reviewed.ImportError("invalid chat request message")
        collect(text)
        response = request.get("response")
        if response is not None:
            if not isinstance(response, list):
                raise reviewed.ImportError("invalid chat response")
            for item in response:
                if isinstance(item, dict) and isinstance(item.get("value"), str):
                    collect(item["value"])
    return len(data["requests"]), sorted(refs), truncated


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", required=True, help="one explicitly selected VS Code JSON export")
    parser.add_argument("--output", help="new draft JSON file; existing files are never replaced")
    parser.add_argument("--reviewed-id", help="non-sensitive stable identifier for the draft")
    parser.add_argument("--created-at", help="source timestamp as ISO-8601 with timezone")
    args = parser.parse_args(argv)
    if args.output and (not args.reviewed_id or not args.created_at):
        parser.error("--output requires --reviewed-id and --created-at")
    if not args.output and (args.reviewed_id or args.created_at):
        parser.error("--reviewed-id and --created-at require --output")
    try:
        count, refs, truncated = inspect_export(args.input)
        if args.output:
            draft = {"reviewed_id": args.reviewed_id, "summary": "",
                     "created_at": args.created_at, "refs": []}
            reviewed.validate_document({**draft, "summary": "validation placeholder"})
            with Path(args.output).open("x", encoding="utf-8") as stream:
                json.dump(draft, stream, ensure_ascii=False, indent=2)
                stream.write("\n")
        print(f"Inspected {count} requests; no transcript or network request was emitted.")
        print("Unverified URL suggestions (review manually; not added to draft):")
        for ref in refs:
            print(ref)
        if truncated:
            print("Suggestions truncated; the list is not exhaustive.")
        if args.output:
            print("Draft created with empty summary and references; it cannot be imported until reviewed and completed.")
        return 0
    except (reviewed.ImportError, OSError, UnicodeError) as exc:
        message = (str(exc) if isinstance(exc, reviewed.ImportError)
                   else "cannot create or write draft; a partial file may remain")
        print(f"Chat export preparation failed: {message}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
