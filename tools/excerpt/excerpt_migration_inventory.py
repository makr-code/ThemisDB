#!/usr/bin/env python3
"""Read-only inventory of legacy LLM Wiki workspaces for Excerpt migration.

The report classifies known state-file shapes as candidates only. It does not
identify the deployed writer, authenticate a snapshot, inspect RocksDB, assign
entity ownership, verify source rights, or convert data.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import re
import stat
import sys
from pathlib import Path
from typing import Any


_HASH_CHUNK_SIZE = 1024 * 1024
_WIKI_CPP_REQUIRED = {
    "pages": dict,
    "revisions": list,
    "links": list,
    "assertions": list,
    "tasks": list,
}
_WIKI_MVP_REQUIRED = {
    "sources": dict,
    "pages": dict,
    "links": list,
    "assertions": list,
    "tasks": list,
}
_STATE_MANAGER_REQUIRED = ("version", "created_at", "last_updated", "workspace_root")


class DuplicateJsonKeyError(ValueError):
    """Raised when a JSON object contains a repeated key."""


def _unique_json_object(pairs: list[tuple[str, Any]]) -> dict[str, Any]:
    result: dict[str, Any] = {}
    for key, value in pairs:
        if key in result:
            raise DuplicateJsonKeyError
        result[key] = value
    return result


def _reject_json_constant(value: str) -> None:
    raise ValueError(f"unsupported JSON constant: {value}")


def _migration_disposition(
    counted_unit: str,
    inventory_complete: bool,
) -> dict[str, Any]:
    """Describe the inventory unit without claiming conversion or authorization."""
    reason_codes = [
        "conversion_not_performed",
        "owner_mapping_not_inferred",
        "snapshot_consistency_not_established",
        "source_rights_not_verified",
    ]
    if not inventory_complete:
        reason_codes.append("inventory_issues_require_quarantine")
    return {
        "counted_unit": counted_unit,
        "counted_units": 1,
        "unit_disposition": "quarantined",
        "counts": {
            "converted": 0,
            "quarantined": 1,
            "excluded": 0,
            "unclassified": 0,
        },
        "reconciliation_complete": False,
        "reason_codes": reason_codes,
    }


def _is_finite_number(value: Any) -> bool:
    if type(value) is int:
        try:
            return math.isfinite(float(value))
        except OverflowError:
            return False
    return type(value) is float and math.isfinite(value)


def _relative_path(path: Path, root: Path) -> str:
    return path.relative_to(root).as_posix()


def _add_issue(issues: list[dict[str, str]], code: str, path: str) -> None:
    issues.append({"code": code, "path": path})


def _scan_workspace(
    root: Path,
    issues: list[dict[str, str]],
) -> tuple[list[Path], set[str]]:
    files: list[Path] = []
    symlinks: set[str] = set()
    pending = [root]

    while pending:
        directory = pending.pop()
        try:
            with os.scandir(directory) as entries:
                children = sorted(entries, key=lambda entry: entry.name)
        except OSError:
            _add_issue(issues, "unreadable_directory", _relative_path(directory, root) or ".")
            continue

        for entry in children:
            path = Path(entry.path)
            relative = _relative_path(path, root)
            try:
                if entry.is_symlink():
                    symlinks.add(relative)
                    _add_issue(issues, "symlink_not_followed", relative)
                elif entry.is_dir(follow_symlinks=False):
                    pending.append(path)
                elif entry.is_file(follow_symlinks=False):
                    files.append(path)
                else:
                    _add_issue(issues, "unsupported_filesystem_entry", relative)
            except OSError:
                _add_issue(issues, "unreadable_filesystem_entry", relative)

    files.sort(key=lambda path: _relative_path(path, root))
    return files, symlinks


def _hash_file(path: Path, root: Path, issues: list[dict[str, str]]) -> dict[str, Any] | None:
    relative = _relative_path(path, root)
    try:
        before = path.lstat()
        if not stat.S_ISREG(before.st_mode):
            _add_issue(issues, "file_changed_type_during_inventory", relative)
            return None

        digest = hashlib.sha256()
        size = 0
        with path.open("rb") as stream:
            while chunk := stream.read(_HASH_CHUNK_SIZE):
                digest.update(chunk)
                size += len(chunk)

        after = path.lstat()
    except OSError:
        _add_issue(issues, "unreadable_file", relative)
        return None

    if (
        not stat.S_ISREG(after.st_mode)
        or before.st_size != size
        or after.st_size != size
        or before.st_mtime_ns != after.st_mtime_ns
    ):
        _add_issue(issues, "file_changed_during_inventory", relative)
        return None

    return {"path": relative, "size_bytes": size, "sha256": digest.hexdigest()}


def _classify_state(document: dict[str, Any]) -> str:
    wiki_cpp = (
        document.get("version") == "wiki-cpp-1"
        and all(isinstance(document.get(key), expected) for key, expected in _WIKI_CPP_REQUIRED.items())
    )
    wiki_mvp = (
        document.get("version") == "wiki-mvp-2"
        and all(isinstance(document.get(key), expected) for key, expected in _WIKI_MVP_REQUIRED.items())
    )
    manager = (
        all(isinstance(document.get(key), str) for key in _STATE_MANAGER_REQUIRED)
        and isinstance(document.get("links"), dict)
        and isinstance(document.get("tasks"), dict)
        and ("checksum" not in document or isinstance(document.get("checksum"), str))
    )

    if sum((wiki_cpp, wiki_mvp, manager)) > 1:
        return "ambiguous"
    if wiki_cpp:
        return "wiki_workspace_orchestrator_candidate"
    if wiki_mvp:
        return "wiki_mvp_workspace_candidate"
    if manager:
        return "workspace_state_manager_candidate"
    return "unsupported"


def _safe_page_slug(slug: str) -> bool:
    return (
        bool(slug)
        and slug not in {".", ".."}
        and not any(character in slug for character in '/\\\0<>:"|?*')
    )


def _source_basename(source: str) -> str:
    return re.split(r"[\\/]", source.rstrip("/\\"))[-1]


def _inspect_pages(
    document: dict[str, Any],
    file_records: list[dict[str, Any]],
    issues: list[dict[str, str]],
) -> None:
    pages = document.get("pages")
    if not isinstance(pages, dict):
        return

    file_paths = {record["path"] for record in file_records}
    file_paths_casefolded: dict[str, list[str]] = {}
    for path in file_paths:
        file_paths_casefolded.setdefault(path.casefold(), []).append(path)

    raw_source_paths = [
        path for path in file_paths
        if path.casefold().startswith("raw_sources/")
    ]
    raw_sources_by_name: dict[str, list[str]] = {}
    for path in raw_source_paths:
        name = path.rsplit("/", 1)[-1]
        raw_sources_by_name.setdefault(name.casefold(), []).append(path)

    seen_slugs: set[str] = set()
    for slug, page in pages.items():
        if not isinstance(slug, str) or not _safe_page_slug(slug):
            _add_issue(issues, "unsafe_page_slug", "wiki/state.json")
            continue
        folded_slug = slug.casefold()
        if folded_slug in seen_slugs:
            _add_issue(issues, "duplicate_page_slug_casefold", "wiki/state.json")
        seen_slugs.add(folded_slug)

        expected_page = f"wiki/pages/{slug}.md"
        if expected_page not in file_paths:
            if expected_page.casefold() in file_paths_casefolded:
                _add_issue(issues, "page_path_case_mismatch", expected_page)
            else:
                _add_issue(issues, "missing_page_file", expected_page)

        if not isinstance(page, dict):
            _add_issue(issues, "invalid_page_metadata", "wiki/state.json")
            continue
        source = page.get("source")
        if not isinstance(source, str) or not source.strip():
            _add_issue(issues, "missing_page_source_reference", "wiki/state.json")
            continue
        basename = _source_basename(source)
        if not basename:
            _add_issue(issues, "invalid_page_source_reference", "wiki/state.json")
            continue
        matching_sources = raw_sources_by_name.get(basename.casefold(), [])
        if not matching_sources:
            _add_issue(issues, "missing_raw_source_copy", f"raw_sources/{basename}")
        elif len(matching_sources) > 1:
            _add_issue(issues, "ambiguous_raw_source_copy", f"raw_sources/{basename}")

    for paths in raw_sources_by_name.values():
        if len(paths) > 1:
            _add_issue(issues, "duplicate_raw_source_basename", "raw_sources")


def _inspect_mvp_workspace(
    document: dict[str, Any],
    file_records: list[dict[str, Any]],
    issues: list[dict[str, str]],
) -> None:
    file_paths = {record["path"] for record in file_records}
    file_paths_casefolded: dict[str, list[str]] = {}
    for path in file_paths:
        file_paths_casefolded.setdefault(path.casefold(), []).append(path)

    raw_source_paths = [
        path for path in file_paths
        if path.casefold().startswith("raw_sources/")
    ]
    raw_sources_by_name: dict[str, list[str]] = {}
    for path in raw_source_paths:
        name = path.rsplit("/", 1)[-1]
        raw_sources_by_name.setdefault(name.casefold(), []).append(path)

    source_ids = set(document["sources"])
    for source in document["sources"].values():
        if not isinstance(source, dict):
            _add_issue(issues, "invalid_source_metadata", "wiki/state.json")
            continue
        raw_copy = source.get("raw_copy")
        if not isinstance(raw_copy, str) or not _safe_page_slug(raw_copy):
            _add_issue(issues, "invalid_raw_source_reference", "wiki/state.json")
            continue
        matching_sources = raw_sources_by_name.get(raw_copy.casefold(), [])
        if not matching_sources:
            expected_source = f"raw_sources/{raw_copy}"
            if expected_source.casefold() in file_paths_casefolded:
                _add_issue(issues, "raw_source_path_case_mismatch", expected_source)
            else:
                _add_issue(issues, "missing_raw_source_copy", expected_source)
        elif len(matching_sources) > 1:
            _add_issue(issues, "ambiguous_raw_source_copy", f"raw_sources/{raw_copy}")

    seen_page_paths: set[str] = set()
    for page in document["pages"].values():
        if not isinstance(page, dict):
            _add_issue(issues, "invalid_page_metadata", "wiki/state.json")
            continue
        page_path = page.get("path")
        if (
            not isinstance(page_path, str)
            or not _safe_page_slug(page_path)
            or not page_path.casefold().endswith(".md")
        ):
            _add_issue(issues, "invalid_page_path", "wiki/state.json")
            continue
        folded_page_path = page_path.casefold()
        if folded_page_path in seen_page_paths:
            _add_issue(issues, "duplicate_page_file_path", "wiki/state.json")
        seen_page_paths.add(folded_page_path)

        expected_page = f"wiki/pages/{page_path}"
        if expected_page not in file_paths:
            if expected_page.casefold() in file_paths_casefolded:
                _add_issue(issues, "page_path_case_mismatch", expected_page)
            else:
                _add_issue(issues, "missing_page_file", expected_page)

        page_sources = page.get("source_ids")
        if not isinstance(page_sources, list) or any(not isinstance(item, str) for item in page_sources):
            _add_issue(issues, "invalid_page_source_references", "wiki/state.json")
        elif any(source_id not in source_ids for source_id in page_sources):
            _add_issue(issues, "unresolved_page_source_reference", "wiki/state.json")

    for paths in raw_sources_by_name.values():
        if len(paths) > 1:
            _add_issue(issues, "duplicate_raw_source_basename", "raw_sources")


def inventory_workspace(workspace_root: Path) -> dict[str, Any]:
    """Return a deterministic, content-free inventory without modifying input."""
    root = workspace_root.resolve(strict=True)
    if not root.is_dir():
        raise ValueError("workspace root must be a directory")

    issues: list[dict[str, str]] = []
    files, symlinks = _scan_workspace(root, issues)
    scanned_file_paths = {_relative_path(path, root) for path in files}
    file_records = [
        record
        for path in files
        if (record := _hash_file(path, root, issues)) is not None
    ]
    file_records.sort(key=lambda record: record["path"])

    state_path = "wiki/state.json"
    state_report: dict[str, Any] = {
        "path": state_path,
        "parse_status": "missing",
        "candidate_format": "unknown",
        "record_counts": {},
        "legacy_checksum_status": "not_present",
    }
    state_file = root / state_path
    if state_path in symlinks:
        state_report["parse_status"] = "symlink"
    elif state_path in scanned_file_paths:
        try:
            raw_state = state_file.read_bytes()
            document = json.loads(
                raw_state.decode("utf-8-sig"),
                object_pairs_hook=_unique_json_object,
                parse_constant=_reject_json_constant,
            )
        except DuplicateJsonKeyError:
            state_report["parse_status"] = "invalid"
            _add_issue(issues, "duplicate_json_key", state_path)
        except UnicodeDecodeError:
            state_report["parse_status"] = "invalid"
            _add_issue(issues, "invalid_state_encoding", state_path)
        except (json.JSONDecodeError, ValueError, RecursionError):
            state_report["parse_status"] = "invalid"
            _add_issue(issues, "invalid_state_json", state_path)
        except OSError:
            state_report["parse_status"] = "unreadable"
            _add_issue(issues, "unreadable_state_file", state_path)
        else:
            if not isinstance(document, dict):
                state_report["parse_status"] = "invalid"
                _add_issue(issues, "state_root_not_object", state_path)
            else:
                state_report["parse_status"] = "parsed"
                candidate = _classify_state(document)
                state_report["candidate_format"] = candidate
                if "checksum" in document:
                    state_report["legacy_checksum_status"] = "present_unverified"

                if candidate == "wiki_workspace_orchestrator_candidate":
                    state_report["record_counts"] = {
                        key: len(document[key])
                        for key in ("pages", "revisions", "links", "assertions", "tasks")
                    }
                    _inspect_pages(document, file_records, issues)
                elif candidate == "wiki_mvp_workspace_candidate":
                    state_report["record_counts"] = {
                        key: len(document[key])
                        for key in ("sources", "pages", "links", "assertions", "tasks")
                    }
                    _inspect_mvp_workspace(document, file_records, issues)
                elif candidate == "workspace_state_manager_candidate":
                    state_report["record_counts"] = {
                        key: len(document[key])
                        for key in ("links", "tasks")
                    }
                elif candidate == "ambiguous":
                    _add_issue(issues, "ambiguous_state_format", state_path)
                else:
                    _add_issue(issues, "unsupported_state_format", state_path)
    else:
        _add_issue(issues, "missing_state_file", state_path)

    issues.sort(key=lambda issue: (issue["path"], issue["code"]))
    counts = {
        "files": len(file_records),
        "bytes": sum(record["size_bytes"] for record in file_records),
        "raw_source_files": sum(
            record["path"].casefold().startswith("raw_sources/")
            for record in file_records
        ),
        "page_files": sum(
            record["path"].casefold().startswith("wiki/pages/")
            and record["path"].casefold().endswith(".md")
            for record in file_records
        ),
    }
    inventory_complete = not issues
    return {
        "report_schema_version": 1,
        "tool": "excerpt-legacy-workspace-inventory",
        "scope": "filesystem_only",
        "read_only": True,
        "inventory_complete": inventory_complete,
        "conversion_ready": False,
        "snapshot_consistency": "not_established",
        "owner_mapping": "not_inferred",
        "source_rights": "not_verified",
        "migration_disposition": _migration_disposition(
            counted_unit="filesystem_workspace",
            inventory_complete=inventory_complete,
        ),
        "rocksdb_inspected": False,
        "state": state_report,
        "counts": counts,
        "files": file_records,
        "issues": issues,
        "limitations": [
            "A candidate state shape does not identify or authenticate its writer.",
            "Stop workspace writers and inventory a captured snapshot before migration.",
            "RocksDB, deployed consumers, owner mappings, and source rights are not inspected.",
            "Workspace logs are hashed but not parsed or replayed; a basename match does not prove source-copy identity.",
            "File digests identify bytes only; they do not prove completeness, authenticity, or permission.",
            "The report contains relative paths; protect it under the workspace's access and retention policy.",
        ],
    }


def inventory_index_artifact(index_path: Path) -> dict[str, Any]:
    """Return a content-free inventory of one standalone JSON index artifact."""
    candidate_path = index_path.expanduser()
    if candidate_path.is_symlink():
        raise ValueError("index artifact must not be a symlink")
    path = candidate_path.resolve(strict=True)
    if not path.is_file():
        raise ValueError("index artifact path must be a file")

    root = path.parent
    issues: list[dict[str, str]] = []
    file_record = _hash_file(path, root, issues)
    artifact_report: dict[str, Any] = {
        "path": path.name,
        "parse_status": "unreadable",
        "candidate_format": "unknown",
        "record_counts": {},
        "validation_counts": {},
    }

    if file_record is not None:
        try:
            raw_bytes = path.read_bytes()
        except OSError:
            _add_issue(issues, "unreadable_index_artifact", path.name)
        else:
            if (
                len(raw_bytes) != file_record["size_bytes"]
                or hashlib.sha256(raw_bytes).hexdigest() != file_record["sha256"]
            ):
                artifact_report["parse_status"] = "changed"
                _add_issue(issues, "file_changed_during_inventory", path.name)
            else:
                try:
                    document = json.loads(
                        raw_bytes.decode("utf-8-sig"),
                        object_pairs_hook=_unique_json_object,
                        parse_constant=_reject_json_constant,
                    )
                except DuplicateJsonKeyError:
                    artifact_report["parse_status"] = "invalid"
                    _add_issue(issues, "duplicate_json_key", path.name)
                except UnicodeDecodeError:
                    artifact_report["parse_status"] = "invalid"
                    _add_issue(issues, "invalid_index_artifact_encoding", path.name)
                except (json.JSONDecodeError, ValueError, RecursionError):
                    artifact_report["parse_status"] = "invalid"
                    _add_issue(issues, "invalid_index_artifact_json", path.name)
                else:
                    if not isinstance(document, dict):
                        artifact_report["parse_status"] = "invalid"
                        _add_issue(issues, "index_artifact_root_not_object", path.name)
                    else:
                        artifact_report["parse_status"] = "parsed"
                        if document.get("version") == "mvp-1":
                            artifact_report["candidate_format"] = "mvp_json_index_candidate"
                        else:
                            artifact_report["candidate_format"] = "unsupported"
                            _add_issue(issues, "unsupported_index_artifact_format", path.name)

                        if artifact_report["candidate_format"] == "mvp_json_index_candidate":
                            embedding = document.get("embedding")
                            chunking = document.get("chunking")
                            chunks = document.get("chunks")
                            metadata_valid = (
                                bool(document.get("generated_at"))
                                and isinstance(document.get("generated_at"), str)
                                and bool(document.get("source_root"))
                                and isinstance(document.get("source_root"), str)
                                and isinstance(embedding, dict)
                                and isinstance(embedding.get("provider"), str)
                                and isinstance(embedding.get("requested_provider"), str)
                                and type(embedding.get("dimensions")) is int
                                and embedding["dimensions"] > 0
                                and isinstance(chunking, dict)
                                and type(chunking.get("max_tokens")) is int
                                and chunking["max_tokens"] > 0
                                and type(chunking.get("overlap_tokens")) is int
                                and 0 <= chunking["overlap_tokens"] < chunking["max_tokens"]
                                and isinstance(chunks, list)
                            )
                            if not metadata_valid:
                                _add_issue(issues, "invalid_index_artifact_metadata", path.name)

                            if isinstance(chunks, list):
                                dimension = (
                                    embedding.get("dimensions")
                                    if isinstance(embedding, dict)
                                    and type(embedding.get("dimensions")) is int
                                    and embedding["dimensions"] > 0
                                    else None
                                )
                                seen_chunk_ids: set[str] = set()
                                invalid_chunk_records = 0
                                invalid_embedding_vectors = 0
                                embedding_dimension_mismatches = 0
                                duplicate_chunk_ids = 0

                                for chunk in chunks:
                                    if not isinstance(chunk, dict):
                                        invalid_chunk_records += 1
                                        continue

                                    chunk_id = chunk.get("chunk_id")
                                    valid_metadata = (
                                        isinstance(chunk_id, str)
                                        and bool(chunk_id)
                                        and isinstance(chunk.get("file_path"), str)
                                        and bool(chunk.get("file_path"))
                                        and isinstance(chunk.get("section_title"), str)
                                        and isinstance(chunk.get("text"), str)
                                        and bool(chunk.get("text"))
                                        and type(chunk.get("line_start")) is int
                                        and chunk["line_start"] >= 1
                                        and type(chunk.get("line_end")) is int
                                        and chunk["line_end"] >= chunk["line_start"]
                                        and type(chunk.get("token_count")) is int
                                        and chunk["token_count"] >= 0
                                    )
                                    if not valid_metadata:
                                        invalid_chunk_records += 1
                                    if isinstance(chunk_id, str) and chunk_id:
                                        if chunk_id in seen_chunk_ids:
                                            duplicate_chunk_ids += 1
                                        seen_chunk_ids.add(chunk_id)

                                    vector = chunk.get("embedding")
                                    valid_vector = isinstance(vector, list) and all(
                                        _is_finite_number(value)
                                        for value in vector
                                    )
                                    if not valid_vector:
                                        invalid_embedding_vectors += 1
                                    elif dimension is not None and len(vector) != dimension:
                                        embedding_dimension_mismatches += 1

                                artifact_report["record_counts"] = {
                                    "chunks": len(chunks),
                                }
                                artifact_report["validation_counts"] = {
                                    "invalid_chunk_records": invalid_chunk_records,
                                    "duplicate_chunk_ids": duplicate_chunk_ids,
                                    "invalid_embedding_vectors": invalid_embedding_vectors,
                                    "embedding_dimension_mismatches": embedding_dimension_mismatches,
                                }
                                if invalid_chunk_records:
                                    _add_issue(issues, "invalid_index_chunk_record", path.name)
                                if duplicate_chunk_ids:
                                    _add_issue(issues, "duplicate_index_chunk_id", path.name)
                                if invalid_embedding_vectors:
                                    _add_issue(issues, "invalid_index_embedding_vector", path.name)
                                if embedding_dimension_mismatches:
                                    _add_issue(issues, "embedding_dimension_mismatch", path.name)

    issues.sort(key=lambda issue: (issue["path"], issue["code"]))
    files = [file_record] if file_record is not None else []
    inventory_complete = not issues
    return {
        "report_schema_version": 1,
        "tool": "excerpt-legacy-workspace-inventory",
        "scope": "standalone_index_artifact",
        "read_only": True,
        "inventory_complete": inventory_complete,
        "conversion_ready": False,
        "snapshot_consistency": "not_established",
        "owner_mapping": "not_inferred",
        "source_rights": "not_verified",
        "migration_disposition": _migration_disposition(
            counted_unit="standalone_index_artifact",
            inventory_complete=inventory_complete,
        ),
        "artifact": artifact_report,
        "counts": {
            "files": len(files),
            "bytes": sum(record["size_bytes"] for record in files),
        },
        "files": files,
        "issues": issues,
        "limitations": [
            "The mvp-1 index is a derived retrieval artifact, not canonical source content.",
            "Chunk text, source paths, provider metadata, and embedding values are not emitted.",
            "Source ownership, rights, identity, and snapshot consistency are not established.",
            "Rebuild from verified source revisions after authorization; do not promote cached chunks directly.",
        ],
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "workspace_root",
        nargs="?",
        help="Existing legacy workspace directory to inspect",
    )
    parser.add_argument(
        "--index-artifact",
        help="Inspect one standalone JSON index artifact, such as mvp-1",
    )
    args = parser.parse_args(argv)

    if bool(args.workspace_root) == bool(args.index_artifact):
        parser.error("provide exactly one workspace_root or --index-artifact")

    try:
        if args.index_artifact:
            report = inventory_index_artifact(Path(args.index_artifact))
        else:
            report = inventory_workspace(Path(args.workspace_root).expanduser())
    except (OSError, ValueError) as exc:
        print(f"inventory failed: {exc}", file=sys.stderr)
        return 2

    print(json.dumps(report, ensure_ascii=True, indent=2, sort_keys=True))
    return 0 if report["inventory_complete"] else 2


if __name__ == "__main__":
    raise SystemExit(main())
