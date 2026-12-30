#!/usr/bin/env python3
"""Writes editor/players/PlayerRuntimeHashes.gen.h from a release's player runtime archives
(docs/specs/S30-shipping.md D5) and engine library archives (docs/specs/S102-prebuilt-engine-library.md R3): the
editor of that release installs only archives with these SHA-256 values.

    python3 tools/players/write_hashes.py ARCHIVE_DIR... [--version V] [--out editor/players/PlayerRuntimeHashes.gen.h]
    python3 tools/players/write_hashes.py ARCHIVE_DIR... [--version V] --record RECORDS/<job>.json
    python3 tools/players/write_hashes.py RECORDS [--version V] [--out ...]
    python3 tools/players/write_hashes.py RECORDS [--version V] --sums SHA256SUMS

--record writes the archives' record instead of the header: each one's file, id, version, sha256 and size. A folder may
hold such records (*.json) in place of archives: each player job of a release records its own, so the job that writes
the header reads those few KB instead of downloading every archive (.github/workflows/build-release.yml).
--sums writes nothing: it checks a release's SHA256SUMS against the archives or records, before the release is published
(tools/ci/release.sh). An archive with another hash, one without a record and a record without its archive exit 1.

ARCHIVE_DIR holds the jasperengine-player-<id>-<version>.zip files (tools/players/package_player.py
--zip) and the jasperengine-enginelib-<id>-<version>.zip files, whose entries are "enginelib-<id>" (their
enginelib-info.json names the id). Each archive's id is the one its player-info.json names: a variant's id (-ui, -lite3d...)
cannot be told from its file name, whose version may hold dashes too. An archive whose name is not
its player-info's id and version, an id twice, or (--version) another version than the release's
writes nothing and exits 1. Without archives the header has no entries (a development editor); a record of none fails.
Standard library only.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
# kind -> (file name prefix, the info file inside, the table's id prefix)
KINDS = {
    "player": ("jasperengine-player-", "player-info.json", ""),
    "enginelib": ("jasperengine-enginelib-", "enginelib-info.json", "enginelib-"),
}


RECORD_FORMAT = 1
RECORD_KEYS = {"file": str, "kind": str, "id": str, "version": str, "sha256": str, "bytes": int}


def record_archive(archive: Path) -> dict | None:
    """The archive's record; None for what the table does not hold (a runtime's symbols archive is not installed
    through it). Raises ValueError when its info file does not read."""
    kind = next((k for k, (prefix, _, _) in KINDS.items() if archive.name.startswith(prefix)), None)
    if kind is None or archive.name.endswith("-symbols.zip"):
        return None
    _, info_name, id_prefix = KINDS[kind]
    try:
        with zipfile.ZipFile(archive) as zipped:
            info = json.loads(zipped.read(info_name))
        runtime_id, version = info["id"], info["engineVersion"]
        digest = hashlib.sha256()
        with archive.open("rb") as f:   # (in pieces: an archive is up to 1.5 GB)
            for piece in iter(lambda: f.read(1 << 20), b""):
                digest.update(piece)
    except (OSError, KeyError, ValueError, zipfile.BadZipFile) as e:
        raise ValueError(f"{archive.name}: no readable {info_name} ({e})") from e
    return {"file": archive.name, "kind": kind, "id": runtime_id.removeprefix(id_prefix), "version": version,
            "sha256": digest.hexdigest(), "bytes": archive.stat().st_size}


def read_records(path: Path) -> list[dict]:
    """The archives of a --record file; ValueError when it is not one."""
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as e:
        raise ValueError(f"{path.name}: not a record of archives ({e})") from e
    records = data.get("archives") if isinstance(data, dict) and data.get("format") == RECORD_FORMAT else None
    if not isinstance(records, list) or not records or not all(
            isinstance(r, dict) and r.get("kind") in KINDS and all(type(r.get(k)) is t for k, t in RECORD_KEYS.items())
            for r in records):
        raise ValueError(f"{path.name}: not a record of archives (format {RECORD_FORMAT})")
    return records


def gather(directories: list[Path]) -> tuple[list[dict], list[str]]:
    """Every archive of the directories, from the files or from the records there, by file name; and what is wrong."""
    records, problems = [], []
    for directory in directories:
        for path in sorted(directory.rglob("*")) if directory.is_dir() else []:
            try:
                if path.suffix == ".zip":
                    record = record_archive(path)
                    records += [record] if record else []
                elif path.suffix == ".json":
                    records += read_records(path)
            except ValueError as e:
                problems.append(str(e))
    return sorted(records, key=lambda r: r["file"]), problems


def sums_problems(sums: Path, records: list[dict]) -> list[str]:
    """Where the release's files and the table's hashes differ: an editor refuses such an archive."""
    released = {}
    for line in sums.read_text(encoding="utf-8").splitlines():
        digest, _, name = line.partition("  ")
        if name.startswith(tuple(prefix for prefix, _, _ in KINDS.values())) and not name.endswith("-symbols.zip"):
            released[name] = digest
    recorded = {r["file"]: r["sha256"] for r in records}
    return [f"{name}: " + ("its player job recorded no hash" if name not in recorded else
                           "recorded, but not among the release's files" if name not in released else
                           f"sha256 {released[name]}, but its player job recorded {recorded[name]}")
            for name in sorted(released.keys() | recorded.keys()) if released.get(name) != recorded.get(name)]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("archives", type=Path, nargs="+")
    parser.add_argument("--version", help="the release's version: every archive must be of it")
    parser.add_argument("--record", type=Path, help="write the archives' record here, not the header")
    parser.add_argument("--sums", type=Path, help="check this SHA256SUMS against the records, and write nothing")
    parser.add_argument("--out", type=Path, default=REPO / "editor/players/PlayerRuntimeHashes.gen.h")
    args = parser.parse_args()
    entries = []
    seen: dict[str, str] = {}
    records, problems = gather(args.archives)
    for r in records:
        prefix, info_name, id_prefix = KINDS[r["kind"]]
        if r["file"] != f"{prefix}{r['id']}-{r['version']}.zip":
            problems.append(f"{r['file']}: its {info_name} says {r['id']} {r['version']}")
        runtime_id = id_prefix + r["id"]
        if args.version and r["version"] != args.version:
            problems.append(f"{r['file']}: version {r['version']}, not the release's {args.version}")
        if runtime_id in seen:
            problems.append(f"{r['file']}: {runtime_id} again (also {seen[runtime_id]})")
        seen[runtime_id] = r["file"]
        entries.append(f'    {{"{runtime_id}", "{r["sha256"]}", {r["bytes"]}ull}},')
        print(f"{runtime_id}: {r['sha256']}")
    if args.record and not records:
        problems.append(f"no archive in {' '.join(map(str, args.archives))}")
    if args.sums:
        problems += sums_problems(args.sums, records)
        if not problems:
            print(f"{len(records)} archives have the hashes their player jobs recorded")
            return 0
    if problems:
        print(f"write_hashes: {'the release differs from its records' if args.sums else 'no record written' if args.record else 'no table written'}:\n  " + "\n  ".join(problems), file=sys.stderr)
        return 1
    if args.record:
        args.record.parent.mkdir(parents=True, exist_ok=True)
        args.record.write_text(json.dumps({"format": RECORD_FORMAT, "archives": records}, indent=1) + "\n", encoding="utf-8")
        print(f"{len(records)} archives -> {args.record}")
        return 0
    text = ("// Written by tools/players/write_hashes.py for a release (v* or nightly-*): the\n"
            "// sha256 of every player runtime archive of that release (docs/specs/S30-shipping.md D5), and of\n"
            "// every engine library archive as \"enginelib-<id>\" (docs/specs/S102-prebuilt-engine-library.md R3). A\n"
            "// development editor has none, so it trusts only players and engine libraries on this machine.\n"
            "#pragma once\n\n"
            "#define JASPERENGINE_PLAYER_RUNTIME_HASHES \\\n")
    text += " \\\n".join(entries) if entries else "    /* {\"linux-x64-glcore-release\", \"<sha256>\", <bytes>}, */"
    text += "\n"
    args.out.write_text(text, encoding="utf-8")
    print(f"{len(entries)} archives -> {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
