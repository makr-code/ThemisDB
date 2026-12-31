#!/usr/bin/env python3
"""ai-working-compact.py — ai_working/ cleanup, topic compaction, and archive rotation.

Implements the Karpathy LLM-Wiki pattern for ThemisDB ai_working/:
  https://gist.github.com/karpathy/442a6bf555914893e9891c11519de94f

  Each topic produces one compact wiki page in ai_working/compact/<TOPIC>.md that
  is human-readable AND LLM-context-optimised (key facts, decisions, status,
  not raw execution logs).

Modes
-----
--compact   Group files by topic prefix, produce/update compact wiki pages
            in ai_working/compact/.
--archive   Move files older than --archive-days into ai_working/ARCHIVE_PRE_<YYYY_MM>/
            (default 90 days; pinned/compact/index files are never archived).
--cleanup   Remove empty files, duplicate names and files inside ARCHIVE dirs
            that are themselves older than --cleanup-days (default 365 days).
--all       Run all three modes in order: compact → archive → cleanup.

Usage
-----
    python scripts/ai-working-compact.py --all
    python scripts/ai-working-compact.py --compact --dry-run
    python scripts/ai-working-compact.py --archive --archive-days 60
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import stat
import sys
import tempfile
from collections import defaultdict
from dataclasses import dataclass, field
from datetime import UTC, datetime, timedelta
from pathlib import Path
from typing import Dict, List, Optional, Sequence

# ---------------------------------------------------------------------------
# Configuration
# ---------------------------------------------------------------------------

TOOL_NAME = "ai-working-compact"
TOOL_VERSION = "1.0.0"

AI_WORKING = Path("ai_working")
COMPACT_DIR = AI_WORKING / "compact"
INDEX_FILE = COMPACT_DIR / "INDEX.md"
MANIFEST_FILE = COMPACT_DIR / "MANIFEST.json"
SUMMARY_FILE = COMPACT_DIR / "COMPACT_RUN_SUMMARY.json"
SOURCE_SUFFIXES = {".md", ".txt", ".json", ".yml", ".yaml"}

# Files that must never be archived or removed
PINNED_FILES = {
    "00_START_HERE.md",
    "00_STREAM_B_START_HERE.md",
    "AI_WIKI_INTEGRATION_PLAYBOOK.md",
}

# Directories inside ai_working/ that should never be touched
PROTECTED_DIRS = {"compact", "ARCHIVE_PRE_2026_08"}

# Regex prefix → canonical topic name mapping (checked in order)
TOPIC_PATTERNS: List[tuple[re.Pattern, str]] = [
    (re.compile(r"ANALYTICS"), "ANALYTICS"),
    (re.compile(r"AQL"), "AQL"),
    (re.compile(r"ACCELERATION"), "ACCELERATION"),
    (re.compile(r"AI_DECISION|AI_WIKI"), "AI_FRAMEWORK"),
    (re.compile(r"BATCH\d|BATCH_"), "BATCH_DELIVERY"),
    (re.compile(r"BLOCK\d|BLOCK_"), "BATCH_DELIVERY"),
    (re.compile(r"PHASE\d|Phase[_\s]*\d"), "PHASE_REPORTS"),
    (re.compile(r"WAVE[_\s]*[A-Z0-9]"), "WAVE_REPORTS"),
    (re.compile(r"GAP|gap_"), "GAP_CLOSURE"),
    (re.compile(r"GA_|GA[_\s]"), "GA_CLOSURE"),
    (re.compile(r"PROCESS_MODULE|PROCESS_PHASE"), "PROCESS_MODULE"),
    (re.compile(r"UPDATES_MODULE|UPDATES_PHASE"), "UPDATES_MODULE"),
    (re.compile(r"UTILS_MODULE|UTILS_PHASE"), "UTILS_MODULE"),
    (re.compile(r"SECURITY|PENTEST|SANITIZER"), "SECURITY"),
    (re.compile(r"CI_|CICD|CI\-"), "CICD"),
    (re.compile(r"STREAM_[A-Z]"), "STREAM_REPORTS"),
    (re.compile(r"AGENT\d|AGENT_"), "AGENT_REPORTS"),
    (re.compile(r"FINAL_|COMPREHENSIVE_"), "FINAL_REPORTS"),
    (re.compile(r"IMPLEMENTATION_|IMPL_"), "IMPLEMENTATION"),
    (re.compile(r"EXECUTION|EXECUTION_"), "EXECUTION"),
]

# Maximum number of source files to inline verbatim per compact page
# (larger topics are summarised by header extraction only)
MAX_INLINE_FILES = 15
MAX_INLINE_SIZE_BYTES = 12 * 1024  # 12 KB per file inline limit


# ---------------------------------------------------------------------------
# Data types
# ---------------------------------------------------------------------------


@dataclass
class FileEntry:
    path: Path
    mtime: datetime
    size: int


@dataclass
class Stats:
    compacted: int = 0
    archived: int = 0
    removed: int = 0
    topics: int = 0
    transitions: list[dict] = field(default_factory=list)


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------


def _mtime(p: Path) -> datetime:
    return datetime.fromtimestamp(p.stat().st_mtime, tz=UTC)


def _classify_topic(name: str) -> str:
    for pattern, topic in TOPIC_PATTERNS:
        if pattern.search(name):
            return topic
    return "MISC"


def _extract_headers(text: str, max_lines: int = 60) -> str:
    """Return heading lines and first sentence / short lines from text."""
    lines = text.splitlines()
    out: List[str] = []
    for line in lines[:max_lines]:
        stripped = line.strip()
        if stripped.startswith("#") or (stripped and len(stripped) < 120 and not stripped.startswith("```")):
            out.append(stripped)
            if len(out) >= max_lines:
                break
    return "\n".join(out)


def _safe_read(p: Path, sources: Optional[list] = None) -> str:
    try:
        content = p.read_bytes()
        if sources is not None:
            sources.append({"path": p.as_posix(), "sha256": hashlib.sha256(content).hexdigest()})
        return content.decode("utf-8", errors="replace")
    except OSError as exc:
        raise RuntimeError(f"Unable to read compaction source {p}: {exc}") from exc


def _check_path(p: Path) -> None:
    """Reject symlinks in every existing component and paths outside the workspace."""
    root = Path.cwd()
    if p.is_absolute() or ".." in p.parts:
        raise RuntimeError(f"Invalid workspace path: {p}")
    for parent in (p, *p.parents):
        if parent == Path("."):
            break
        if parent.is_symlink():
            raise RuntimeError(f"Symlink not allowed: {parent}")
    if not p.resolve().is_relative_to(root):
        raise RuntimeError(f"Path outside workspace: {p}")


def _regular_file(p: Path) -> None:
    _check_path(p)
    if not stat.S_ISREG(p.stat().st_mode):
        raise RuntimeError(f"Not a regular file: {p}")


def _source_entries() -> List[FileEntry]:
    files = []
    for p in sorted(AI_WORKING.iterdir()):
        _check_path(p)
        if p.is_dir() or p.name in PINNED_FILES or p.suffix.lower() not in SOURCE_SUFFIXES:
            continue
        _regular_file(p)
        info = p.stat()
        files.append(FileEntry(p, datetime.fromtimestamp(info.st_mtime, tz=UTC), info.st_size))
    return files


def _validate_utc_timestamp(value: str) -> None:
    timestamp = datetime.fromisoformat(value)
    if timestamp.tzinfo is None or timestamp.utcoffset() != timedelta(0):
        raise ValueError("timestamp must have a UTC offset")


def _validate_manifest() -> None:
    _check_path(MANIFEST_FILE)
    if not MANIFEST_FILE.exists():
        return
    _regular_file(MANIFEST_FILE)
    try:
        data = json.loads(MANIFEST_FILE.read_text(encoding="utf-8"))
        if (not isinstance(data, dict) or set(data) != {"schema_version", "status", "generated_at", "sources"}
                or type(data["schema_version"]) is not int or data["schema_version"] != 1
                or data["status"] not in ("complete", "updating")
                or not isinstance(data["generated_at"], str)
                or not isinstance(data["sources"], list)
                or (data["status"] == "updating" and data["sources"])):
            raise ValueError("invalid envelope")
        _validate_utc_timestamp(data["generated_at"])
        seen = set()
        for record in data["sources"]:
            if not isinstance(record, dict) or set(record) != {
                "path", "topic", "sha256", "size_bytes", "source_mtime", "lifecycle_state"
            }:
                raise ValueError("invalid record")
            path = record["path"]
            if (not isinstance(path, str) or Path(path).as_posix() != path
                    or len(Path(path).parts) != 2 or Path(path).parts[0] != "ai_working"
                    or path in seen or Path(path).name in PINNED_FILES
                    or Path(path).suffix.lower() not in SOURCE_SUFFIXES
                    or record["topic"] != _classify_topic(Path(path).stem.upper())
                    or not isinstance(record["sha256"], str)
                    or not re.fullmatch(r"[0-9a-f]{64}", record["sha256"])
                    or type(record["size_bytes"]) is not int or record["size_bytes"] < 0
                    or not isinstance(record["source_mtime"], str)
                    or record["lifecycle_state"] != "active"):
                raise ValueError("invalid source")
            _check_path(Path(path))
            _validate_utc_timestamp(record["source_mtime"])
            seen.add(path)
    except (OSError, UnicodeError, ValueError, TypeError, KeyError) as exc:
        raise RuntimeError(f"Invalid manifest {MANIFEST_FILE}: {exc}") from exc


def _manifest(status: str, entries: List[FileEntry]) -> dict:
    records = []
    for entry in entries:
        _regular_file(entry.path)
        try:
            content = entry.path.read_bytes()
            info = entry.path.stat()
        except OSError as exc:
            raise RuntimeError(f"Unable to read manifest source {entry.path}: {exc}") from exc
        if info.st_size != len(content) or info.st_size != entry.size or (
            datetime.fromtimestamp(info.st_mtime, tz=UTC) != entry.mtime
        ):
            raise RuntimeError(f"Source changed while generating manifest: {entry.path}")
        records.append({
            "path": entry.path.as_posix(),
            "topic": _classify_topic(entry.path.stem.upper()),
            "sha256": hashlib.sha256(content).hexdigest(),
            "size_bytes": len(content),
            "source_mtime": entry.mtime.isoformat(),
            "lifecycle_state": "active",
        })
    return {"schema_version": 1, "status": status, "generated_at": datetime.now(UTC).isoformat(),
            "sources": records}


def _write_manifest(data: dict) -> None:
    _check_path(MANIFEST_FILE)
    MANIFEST_FILE.parent.mkdir(parents=True, exist_ok=True)
    temp_name = None
    try:
        with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=MANIFEST_FILE.parent,
                                         prefix=".manifest-", delete=False) as temp:
            temp_name = temp.name
            temp.write(json.dumps(data, indent=2, ensure_ascii=True) + "\n")
        os.replace(temp_name, MANIFEST_FILE)
    finally:
        if temp_name and os.path.exists(temp_name):
            os.unlink(temp_name)


def _preflight() -> None:
    """Validate managed paths before any generated output or lifecycle mutation."""
    _check_path(AI_WORKING)
    _check_path(COMPACT_DIR)
    for p in (INDEX_FILE, SUMMARY_FILE, MANIFEST_FILE):
        _check_path(p)
        if p.exists():
            _regular_file(p)
    _validate_manifest()
    for p in sorted(AI_WORKING.iterdir()):
        _check_path(p)
        if p.is_dir() and p.name.startswith("ARCHIVE_"):
            for child in sorted(p.iterdir()):
                _regular_file(child)
        elif not p.is_dir():
            _regular_file(p)


def _write_if_changed(p: Path, content: str, dry_run: bool) -> bool:
    _check_path(p)
    if not dry_run:
        p.parent.mkdir(parents=True, exist_ok=True)
        existing = p.read_text(encoding="utf-8") if p.exists() else ""
        if existing == content:
            return False
        p.write_text(content, encoding="utf-8")
    return True


# ---------------------------------------------------------------------------
# Compact
# ---------------------------------------------------------------------------


def compact(dry_run: bool, stats: Stats) -> None:
    """Group ai_working/ root files by topic and produce compact wiki pages."""
    files = _source_entries()

    # Group by topic
    by_topic: Dict[str, List[FileEntry]] = defaultdict(list)
    for fe in files:
        topic = _classify_topic(fe.path.stem.upper())
        by_topic[topic].append(fe)

    now_str = datetime.now(UTC).strftime("%Y-%m-%d")
    stats.topics = len(by_topic)

    pages = []
    for topic, entries in sorted(by_topic.items()):
        entries.sort(key=lambda e: e.mtime, reverse=True)
        sources = []
        page = _build_compact_page(topic, entries, now_str, sources)
        dest = COMPACT_DIR / f"{topic}.md"
        _check_path(dest)
        if dest.exists():
            _regular_file(dest)
        pages.append((dest, page, len(entries), sources))
    for dest, page, count, sources in pages:
        if _write_if_changed(dest, page, dry_run):
            stats.compacted += 1
            if not dry_run:
                for source in sources:
                    stats.transitions.append({
                        "action": "compacted", "from_state": "active", "to_state": "active",
                        "source": source, "destination": dest.as_posix(),
                    })
            print(f"  [compact] wrote {dest}  ({count} sources)")

    # Always regenerate index
    _write_index(by_topic, now_str, dry_run)
    print(f"  [compact] {stats.compacted} pages updated, {stats.topics} topics")


def _build_compact_page(topic: str, entries: List[FileEntry], date: str,
                        sources: Optional[list] = None) -> str:
    """Build a Karpathy-style LLM wiki page for a topic."""
    lines: List[str] = [
        f"# ai_working compact — {topic}",
        "",
        f"**Generated:** {date}  ",
        f"**Sources:** {len(entries)} files  ",
        f"**Last source mtime:** {entries[0].mtime.strftime('%Y-%m-%d') if entries else 'n/a'}  ",
        "",
        "> This page is auto-generated by `scripts/ai-working-compact.py`.",
        "> This non-normative generated summary is not a source of truth.",
        "> Canonical repository sources remain authoritative.",
        "> Do not edit manually — edits will be overwritten on next run.",
        "",
        "---",
        "",
        "## Source Files",
        "",
    ]

    for fe in entries:
        lines.append(f"- `{fe.path.name}` ({fe.mtime.strftime('%Y-%m-%d')}, {fe.size:,} B)")

    lines += ["", "---", "", "## Compacted Content", ""]

    inline_count = 0
    for fe in entries:
        text = _safe_read(fe.path, sources)
        if not text.strip():
            continue

        lines.append(f"### {fe.path.name}")
        lines.append("")

        if inline_count < MAX_INLINE_FILES and fe.size <= MAX_INLINE_SIZE_BYTES:
            # Inline full content
            lines.append(text.strip())
            inline_count += 1
        else:
            # Header-extract only (LLM-optimised summary)
            lines.append("*(file too large — key headings extracted)*")
            lines.append("")
            lines.append(_extract_headers(text))

        lines.append("")
        lines.append("---")
        lines.append("")

    return "\n".join(lines)


def _write_index(by_topic: Dict[str, List[FileEntry]], date: str, dry_run: bool) -> None:
    total = sum(len(v) for v in by_topic.values())
    lines = [
        "# ai_working/compact — Index",
        "",
        f"**Generated:** {date}  ",
        f"**Topics:** {len(by_topic)}  ",
        f"**Total source files grouped:** {total}  ",
        "",
        "> Auto-generated LLM-wiki index following the Karpathy LLM Wiki pattern.",
        "> Each page below is a compact knowledge blob for one topic.",
        "",
        "## Topic Pages",
        "",
    ]
    for topic in sorted(by_topic.keys()):
        count = len(by_topic[topic])
        lines.append(f"- [{topic}.md]({topic}.md) — {count} source files")

    lines += [
        "",
        "## Usage for LLM Agents",
        "",
        "1. Load `INDEX.md` to discover available topics.",
        "2. Load the relevant `<TOPIC>.md` page(s) into context.",
        "3. For canonical/normative facts always cross-check the SOT sources",
        "   listed in each page header (ROADMAP.md, FUTURE_ENHANCEMENTS.md, etc.).",
        "",
        "---",
        f"*Generated by {TOOL_NAME} v{TOOL_VERSION}*",
    ]
    _write_if_changed(INDEX_FILE, "\n".join(lines), dry_run)


# ---------------------------------------------------------------------------
# Archive
# ---------------------------------------------------------------------------


def archive(archive_days: int, dry_run: bool, stats: Stats) -> None:
    """Move files older than archive_days into ai_working/ARCHIVE_PRE_<YYYY_MM>/."""
    cutoff = datetime.now(UTC) - timedelta(days=archive_days)
    archive_label = cutoff.strftime("ARCHIVE_PRE_%Y_%m")
    dest_dir = AI_WORKING / archive_label
    _check_path(dest_dir)

    moved: List[Path] = []
    for p in sorted(AI_WORKING.iterdir()):
        if p.is_dir():
            continue
        if p.name in PINNED_FILES:
            continue
        if p.parent.name.startswith("ARCHIVE_"):
            continue
        if _mtime(p) < cutoff:
            moved.append(p)

    if not moved:
        print(f"  [archive] nothing to archive (cutoff {cutoff.date()}, {archive_days}d)")
        return

    print(f"  [archive] {len(moved)} files → {dest_dir}/")
    if not dry_run:
        dest_dir.mkdir(parents=True, exist_ok=True)
        # Write/update README if not present
        readme = dest_dir / "README.md"
        if not readme.exists():
            readme.write_text(
                f"# {archive_label} — AI Working Archive\n\n"
                f"**Created:** {datetime.now(UTC).strftime('%Y-%m-%d')}  \n"
                f"**Cutoff:** files older than {archive_days} days ({cutoff.date()})  \n\n"
                "Files here are non-normative historical snapshots.\n"
                "See `ai_working/compact/` for the compacted wiki representation.\n",
                encoding="utf-8",
            )

    for p in moved:
        target = dest_dir / p.name
        if not dry_run:
            if target.exists():
                target = dest_dir / f"{p.stem}_dup{p.suffix}"
                counter = 1
                while target.exists():
                    target = dest_dir / f"{p.stem}_dup_{counter}{p.suffix}"
                    counter += 1
            source = {"path": p.as_posix(), "sha256": hashlib.sha256(p.read_bytes()).hexdigest()}
            p.rename(target)
            stats.transitions.append({
                "action": "archived", "from_state": "active", "to_state": "archived",
                "source": source, "destination": target.as_posix(),
            })
        stats.archived += 1

    print(f"  [archive] moved {stats.archived} files")


# ---------------------------------------------------------------------------
# Cleanup
# ---------------------------------------------------------------------------


def cleanup(cleanup_days: int, dry_run: bool, stats: Stats) -> None:
    """Remove empty files and archive entries older than cleanup_days."""
    cutoff = datetime.now(UTC) - timedelta(days=cleanup_days)

    # Remove zero-byte files in ai_working/ root (not pinned)
    for p in sorted(AI_WORKING.iterdir()):
        if p.is_dir():
            continue
        if p.name in PINNED_FILES:
            continue
        if p.stat().st_size == 0:
            print(f"  [cleanup] remove empty: {p}")
            if not dry_run:
                source = {"path": p.as_posix(), "sha256": hashlib.sha256(p.read_bytes()).hexdigest()}
                p.unlink()
                stats.transitions.append({
                    "action": "removed", "from_state": "active", "to_state": "removed",
                    "source": source, "destination": None,
                })
            stats.removed += 1

    # Remove very old files inside ARCHIVE_ dirs
    for archive_dir in sorted(AI_WORKING.iterdir()):
        if not archive_dir.is_dir():
            continue
        if not archive_dir.name.startswith("ARCHIVE_"):
            continue
        for p in sorted(archive_dir.iterdir()):
            if p.name == "README.md":
                continue
            if _mtime(p) < cutoff:
                print(f"  [cleanup] remove old archive entry: {p}")
                if not dry_run:
                    source = {"path": p.as_posix(), "sha256": hashlib.sha256(p.read_bytes()).hexdigest()}
                    p.unlink()
                    stats.transitions.append({
                        "action": "removed", "from_state": "archived", "to_state": "removed",
                        "source": source, "destination": None,
                    })
                stats.removed += 1

    print(f"  [cleanup] removed {stats.removed} files")


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------


def main(argv: Optional[Sequence[str]] = None) -> int:
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    ap.add_argument("--compact", action="store_true", help="Run topic compaction")
    ap.add_argument("--archive", action="store_true", help="Run archive rotation")
    ap.add_argument("--cleanup", action="store_true", help="Run stale-file cleanup")
    ap.add_argument("--all", action="store_true", help="Run compact + archive + cleanup")
    ap.add_argument("--archive-days", type=int, default=90, help="Age threshold for archiving (default: 90)")
    ap.add_argument("--cleanup-days", type=int, default=365, help="Age threshold for archive cleanup (default: 365)")
    ap.add_argument("--dry-run", action="store_true", help="Print actions without modifying files")
    ap.add_argument("--repo-root", default=".", help="Repository root (default: .)")
    args = ap.parse_args(argv)
    if args.archive_days < 0 or args.cleanup_days < 0:
        ap.error("Age thresholds must be non-negative")

    # Change to repo root so relative paths work
    os.chdir(args.repo_root)

    if not (args.compact or args.archive or args.cleanup or args.all):
        ap.error("Specify at least one mode: --compact, --archive, --cleanup, or --all")

    if AI_WORKING.is_symlink() or not AI_WORKING.is_dir():
        print(f"ERROR: {AI_WORKING} not found — run from repository root", file=sys.stderr)
        return 1

    run_compact = args.compact or args.all
    run_archive = args.archive or args.all
    run_cleanup = args.cleanup or args.all

    prefix = "[DRY-RUN] " if args.dry_run else ""
    print(f"{TOOL_NAME} v{TOOL_VERSION}  {prefix}(repo: {Path('.').resolve()})")
    print(f"  modes: compact={run_compact} archive={run_archive} cleanup={run_cleanup}")
    print(f"  archive-days={args.archive_days}  cleanup-days={args.cleanup_days}")
    print()

    stats = Stats()

    _preflight()
    # Read all inputs before publishing an invalidation marker or moving sources.
    _manifest("complete", _source_entries())
    if not args.dry_run:
        _write_manifest(_manifest("updating", []))

    if run_compact:
        print("=== compact ===")
        compact(args.dry_run, stats)
        print()

    if run_archive:
        print("=== archive ===")
        archive(args.archive_days, args.dry_run, stats)
        print()

    if run_cleanup:
        print("=== cleanup ===")
        cleanup(args.cleanup_days, args.dry_run, stats)
        print()

    if not args.dry_run:
        _write_manifest(_manifest("complete", _source_entries()))
        print(f"  manifest written : {MANIFEST_FILE}")
    else:
        print("  [dry-run] manifest would be refreshed after selected operations")

    print("=== summary ===")
    print(f"  topics compacted : {stats.topics}")
    print(f"  compact pages    : {stats.compacted}")
    print(f"  files archived   : {stats.archived}")
    print(f"  files removed    : {stats.removed}")

    # Write JSON summary for CI consumption
    summary = {
        "tool": TOOL_NAME,
        "version": TOOL_VERSION,
        "date": datetime.now(UTC).isoformat(),
        "dry_run": args.dry_run,
        "source_authority": "non-normative",
        "review_state": "human-review-pending",
        "transitions": stats.transitions,
        "stats": {
            "topics": stats.topics,
            "compact_pages_updated": stats.compacted,
            "files_archived": stats.archived,
            "files_removed": stats.removed,
        },
    }
    if not args.dry_run:
        _check_path(SUMMARY_FILE)
        SUMMARY_FILE.parent.mkdir(parents=True, exist_ok=True)
        SUMMARY_FILE.write_text(json.dumps(summary, indent=2), encoding="utf-8")
        print(f"  summary written  : {SUMMARY_FILE}")

    return 0


if __name__ == "__main__":
    sys.exit(main())
