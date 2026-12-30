#!/usr/bin/env python3
"""Unit tests of tools/players/write_hashes.py (python3 -I tools/players/test_write_hashes.py).

A release's archives are the full player and its variants (-ui, -core, -lite3d-bundles, -lite2d-bundles, -lite3d, -lite2d) of every
platform and backend: each must land under its own id, the one its player-info.json names, and an
archive of another version (or two of one id) must stop the release instead of shipping a table
the editor refuses.
"""

from __future__ import annotations

import importlib.util
import io
import json
import re
import shutil
import sys
import tempfile
import unittest
import zipfile
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("write_hashes", HERE / "write_hashes.py")
write_hashes = importlib.util.module_from_spec(spec)
spec.loader.exec_module(write_hashes)

ENTRY = re.compile(r'\{"([^"]+)", "([0-9a-f]{64})", (\d+)ull\}')


def archive(directory: Path, runtime_id: str, version: str, name: str | None = None) -> Path:
    path = directory / (name or f"jasperengine-player-{runtime_id}-{version}.zip")
    with zipfile.ZipFile(path, "w") as zipped:
        zipped.writestr("player-info.json", json.dumps({"id": runtime_id, "engineVersion": version}))
        zipped.writestr("files/jasperengine-player", runtime_id)
    return path


def run(*args: str) -> tuple[int, str]:
    out = io.StringIO()
    argv, sys.argv = sys.argv, ["write_hashes.py", *args]
    with redirect_stdout(out), redirect_stderr(out):
        try:
            code = write_hashes.main()
        except SystemExit as e:
            code = e.code if isinstance(e.code, int) else 1
        finally:
            sys.argv = argv
    return code, out.getvalue()


class WriteHashesTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        self.header = self.dir / "PlayerRuntimeHashes.gen.h"

    def tearDown(self):
        self.tmp.cleanup()

    def entries(self) -> dict[str, str]:
        found = ENTRY.findall(self.header.read_text())
        ids = [i for i, _, _ in found]
        self.assertEqual(len(ids), len(set(ids)), f"an id twice: {ids}")
        return {i: digest for i, digest, _ in found}

    def test_every_variant_gets_its_own_id(self):
        for version in ("v1.2.3", "nightly-20261112"):
            with self.subTest(version=version):
                archives = self.dir / version
                archives.mkdir()
                ids = ["linux-x64-glcore-release", "linux-x64-glcore-release-lite3d", "linux-x64-glcore-release-ui",
                       "linux-x64-glcore-release-core", "web-wasm32-gles3-development"]
                for runtime_id in ids:
                    archive(archives, runtime_id, version)
                (archives / f"jasperengine-player-linux-x64-glcore-release-{version}-symbols.zip").write_bytes(b"symbols")
                code, out = run(str(archives), "--out", str(self.header), "--version", version)
                self.assertEqual(code, 0, out)
                entries = self.entries()
                self.assertEqual(sorted(entries), sorted(ids))
                for runtime_id in ids:
                    data = (archives / f"jasperengine-player-{runtime_id}-{version}.zip").read_bytes()
                    self.assertEqual(entries[runtime_id], write_hashes.hashlib.sha256(data).hexdigest(), runtime_id)

    def test_an_archive_of_another_version_stops_the_table(self):
        archive(self.dir, "linux-x64-glcore-release", "nightly-20261112")
        archive(self.dir, "linux-x64-vulkan-release", "v0.7.1-12-gabc1234")
        code, out = run(str(self.dir), "--out", str(self.header), "--version", "nightly-20261112")
        self.assertEqual(code, 1, out)
        self.assertIn("v0.7.1-12-gabc1234", out)
        self.assertFalse(self.header.exists())

    def test_a_name_that_is_not_its_player_info_stops_the_table(self):
        archive(self.dir, "linux-x64-glcore-release-lite3d", "v1.2.3", name="jasperengine-player-linux-x64-glcore-release-v1.2.3.zip")
        code, out = run(str(self.dir), "--out", str(self.header))
        self.assertEqual(code, 1, out)
        self.assertIn("player-info.json", out)

    def test_engine_libraries_are_their_own_entries(self):
        # S102 R3: "enginelib-<id>" beside the player of the same id; a library's symbols are not installed
        archive(self.dir, "linux-x64-glcore-release-ui", "v1.2.3")
        library = self.dir / "jasperengine-enginelib-linux-x64-glcore-release-ui-v1.2.3.zip"
        with zipfile.ZipFile(library, "w") as zipped:
            zipped.writestr("enginelib-info.json", json.dumps({"schemaVersion": 1, "id": "linux-x64-glcore-release-ui", "engineVersion": "v1.2.3"}))
            zipped.writestr("lib/libjasperengine.a", "objects")
        (self.dir / "jasperengine-enginelib-linux-x64-glcore-release-ui-v1.2.3-symbols.zip").write_bytes(b"symbols")
        code, out = run(str(self.dir), "--out", str(self.header), "--version", "v1.2.3")
        self.assertEqual(code, 0, out)
        entries = self.entries()
        self.assertEqual(sorted(entries), ["enginelib-linux-x64-glcore-release-ui", "linux-x64-glcore-release-ui"])
        self.assertEqual(entries["enginelib-linux-x64-glcore-release-ui"], write_hashes.hashlib.sha256(library.read_bytes()).hexdigest())

    def test_an_engine_library_named_for_another_id_stops_the_table(self):
        library = self.dir / "jasperengine-enginelib-linux-x64-glcore-release-v1.2.3.zip"
        with zipfile.ZipFile(library, "w") as zipped:
            zipped.writestr("enginelib-info.json", json.dumps({"schemaVersion": 1, "id": "linux-x64-glcore-release-ui", "engineVersion": "v1.2.3"}))
        code, out = run(str(self.dir), "--out", str(self.header))
        self.assertEqual(code, 1, out)
        self.assertIn("enginelib-info.json", out)

    def test_the_records_of_the_player_jobs_give_the_same_table(self):
        # each player job records its own archives; the hashes job reads the records alone (50 GB of archives took
        # it past its 15 minutes: run 52439718866)
        jobs = {"linux-glcore": ["linux-x64-glcore-release", "linux-x64-glcore-release-ui"], "web": ["web-wasm32-gles3-release"]}
        for job, ids in jobs.items():
            players, libraries = self.dir / "all" / job / "players", self.dir / "all" / job / "enginelibs"
            players.mkdir(parents=True)
            libraries.mkdir()
            for runtime_id in ids:
                archive(players, runtime_id, "v1.2.3")
                with zipfile.ZipFile(libraries / f"jasperengine-enginelib-{runtime_id}-v1.2.3.zip", "w") as zipped:
                    zipped.writestr("enginelib-info.json", json.dumps({"id": runtime_id, "engineVersion": "v1.2.3"}))
            code, out = run(str(players), str(libraries), "--version", "v1.2.3", "--record", str(self.dir / "records" / f"{job}.json"))
            self.assertEqual(code, 0, out)
        self.assertFalse(self.header.exists())
        tables = []
        for source in ("all", "records"):
            code, out = run(str(self.dir / source), "--out", str(self.header), "--version", "v1.2.3")
            self.assertEqual(code, 0, out)
            tables.append(self.header.read_text())
        self.assertEqual(tables[0], tables[1])
        self.assertEqual(len(self.entries()), 6)
        # the same checks as of archives: another version, an id twice
        code, out = run(str(self.dir / "records"), "--out", str(self.header), "--version", "v1.2.4")
        self.assertEqual(code, 1, out)
        self.assertIn("not the release's v1.2.4", out)
        shutil.copy(self.dir / "records" / "web.json", self.dir / "records" / "web-again.json")
        code, out = run(str(self.dir / "records"), "--out", str(self.header), "--version", "v1.2.3")
        self.assertEqual(code, 1, out)
        self.assertIn("web-wasm32-gles3-release again", out)

    def test_a_record_that_does_not_hold_archives_stops_the_table(self):
        record = self.dir / "linux.json"
        good = {"file": "jasperengine-player-a-v1.zip", "kind": "player", "id": "a", "version": "v1", "sha256": "0" * 64, "bytes": 1}
        for text in ("", "[]", '{"format": 1, "archives": []}', json.dumps({"format": 2, "archives": [good]}),
                     json.dumps({"format": 1, "archives": [{**good, "bytes": "1"}]})):
            record.write_text(text)
            code, out = run(str(self.dir), "--out", str(self.header))
            self.assertEqual(code, 1, (text, out))
            self.assertIn("linux.json: not a record", out)
        self.assertFalse(self.header.exists())
        # and a player job with no archive writes none
        (self.dir / "empty").mkdir()
        code, out = run(str(self.dir / "empty"), "--record", str(self.dir / "new.json"))
        self.assertEqual(code, 1, out)
        self.assertFalse((self.dir / "new.json").exists())

    def test_no_archives_is_the_development_table(self):
        code, out = run(str(self.dir / "none"), "--out", str(self.header))
        self.assertEqual(code, 0, out)
        self.assertEqual(self.entries(), {})


if __name__ == "__main__":
    unittest.main()
