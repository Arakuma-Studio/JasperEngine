"""Tests of tools/ci/check_enginelib.py (python3 -I tools/ci/test_check_enginelib.py; stdlib only, no build).

Synthetic engine library archives (GNU, BSD and MSVC ar libraries, a Mach-O universal one): a good archive passes;
a broken R6 list fails it, though the list and the library agree (a pinned per-game unit left off the list and
compiled into the library: docs/specs/S102-prebuilt-engine-library.md AC2, AC9's red control); so do an asset over
1.5 GB, a toolchain that is not R8's pin, and a release player with no engine library archive (R2). What the
packager checks itself (R14, Windows' .debug$S, the sha256 list) is tools/players/test_package_enginelib.py's.
"""

from __future__ import annotations

import hashlib
import io
import json
import re
import struct
import sys
import tempfile
import unittest
import zipfile
from contextlib import redirect_stdout
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import check_enginelib as ce  # noqa: E402

VERSION = "nightly-20261129"
PER_GAME = ["core/pool/ShaderPool.cpp", "core/shader/ShaderVariantCompiler.cpp", "platform/linux/main.cpp"]


def gnu_ar(members: dict[str, bytes]) -> bytes:
    """A GNU ar library (a symbol table, long names in //)."""
    out = [b"!<arch>\n"]
    longnames = b""
    entries = []
    for name, body in members.items():
        if len(name) > 15:
            entries.append((f"/{len(longnames)}", body))
            longnames += name.encode() + b"/\n"
        else:
            entries.append((name + "/", body))
    def member(name: str, body: bytes) -> bytes:
        header = f"{name:<16}{0:<12}{0:<6}{0:<6}{644:<8}{len(body):<10}`\n".encode()
        return header + body + (b"\n" if len(body) & 1 else b"")
    out.append(member("/", b"\0\0\0\0"))
    if longnames:
        out.append(member("//", longnames))
    out += [member(n, b) for n, b in entries]
    return b"".join(out)


def bsd_ar(members: dict[str, bytes]) -> bytes:
    """A BSD ar library (Apple's libtool: #1/<len> names, a __.SYMDEF table)."""
    out = [b"!<arch>\n"]
    for name, body in {"__.SYMDEF SORTED": b"\0" * 8, **members}.items():
        raw = name.encode()
        pad = (-len(raw)) % 8
        data = raw + b"\0" * pad + body
        header = f"{'#1/' + str(len(raw) + pad):<16}{0:<12}{0:<6}{0:<6}{644:<8}{len(data):<10}`\n".encode()
        out.append(header + data + (b"\n" if len(data) & 1 else b""))
    return b"".join(out)


def fat(*slices: bytes) -> bytes:
    """A Mach-O universal file of archives (lipo's)."""
    header = struct.pack(">II", 0xCAFEBABE, len(slices))
    offset = 8 + 20 * len(slices)
    table, body = b"", b""
    for i, data in enumerate(slices):
        table += struct.pack(">IIIII", 0x0100000C if i == 0 else 0x01000007, 0, offset + len(body), len(data), 3)
        body += data
    return header + table + body



def archive(directory: Path, archive_id: str, libs: dict[str, bytes], per_game=PER_GAME, toolchain=None) -> Path:
    files = {f"lib/{n}": b for n, b in libs.items()}
    listed = {rel: {"sha256": hashlib.sha256(b).hexdigest(), "size": len(b)} for rel, b in files.items()}
    platform = archive_id.split("-")[0]
    default = {"linux": {"kind": "linux-clang", "toolchainRevision": "linux-x64-clang-23.1.6-r1", "glibcFloor": "2.35"},
               "windows": {"kind": "msvc", "version": "19.44.35207", "linkerMin": "14.44"},
               "macos": {"kind": "appleclang", "xcode": "26.1.1"}, "ios": {"kind": "appleclang", "xcode": "27.0"},
               "android": {"kind": "ndk", "ndk": "28.2.13676358"}, "web": {"kind": "emsdk", "emsdk": "6.0.10"}}[platform]
    info = {"schemaVersion": 1, "id": archive_id, "engineVersion": VERSION, "toolchain": toolchain or default,
            "perGameUnits": per_game, "files": listed}
    path = directory / f"jasperengine-enginelib-{archive_id}-{VERSION}.zip"
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("enginelib-info.json", json.dumps(info))
        for rel, data in files.items():
            z.writestr(rel, data)
    return path


def player(directory: Path, player_id: str, symbols: bool = False) -> Path:
    path = directory / f"jasperengine-player-{player_id}-{VERSION}{'-symbols' if symbols else ''}.zip"
    with zipfile.ZipFile(path, "w") as z:
        z.writestr("x", "x")
    return path


ENGINE = {"Scene.cpp.o": b"o", "Renderer.cpp.o": b"o", "LongEngineSourceFileName.cpp.o": b"o"}
MAINS = {"linux": ["platform/linux/main.cpp"], "windows": ["platform/win/main.cpp"], "web": ["platform/emscripten/main.cpp"],
         "android": ["platform/android/AndroidMain.cpp"]}


class Check(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def clear(self):
        for d in self.dir.glob("*.zip"):
            d.unlink()

    def run_check(self, *extra: str) -> tuple[int, str]:
        out = io.StringIO()
        with redirect_stdout(out):
            code = ce.main([str(self.dir), *extra])
        return code, out.getvalue()

    def test_a_good_archive_passes(self):
        archive(self.dir, "linux-x64-glcore-release", {"libjasperengine.a": gnu_ar(ENGINE), "librmlui.a": gnu_ar({"Core.cpp.o": b"o"})})
        player(self.dir, "linux-x64-glcore-release")
        player(self.dir, "linux-x64-glcore-release", symbols=True)
        code, out = self.run_check()
        self.assertEqual(code, 0, out)
        self.assertIn("3 members", out)
        self.assertIn("per-game units: core/pool/ShaderPool.cpp", out)
        # an iOS xcframework's merged library, a universal one
        self.clear()
        archive(self.dir, "ios-universal-metal-release", {"JasperEngine.xcframework/ios-arm64/libJasperEngine.a": fat(bsd_ar(ENGINE))},
                per_game=PER_GAME[:2])
        code, out = self.run_check("--no-coverage")
        self.assertEqual(code, 0, out)

    def test_a_broken_r6_list_fails(self):
        # AC9's red control: ShaderPool left off the list, so it was compiled into the library; the list and the
        # library agree, which is all the packager's own check sees
        archive(self.dir, "linux-x64-glcore-release", {"libjasperengine.a": gnu_ar({**ENGINE, "ShaderPool.cpp.o": b"o"})},
                per_game=[u for u in PER_GAME if "ShaderPool" not in u])
        code, out = self.run_check("--no-coverage")
        self.assertEqual(code, 1, out)
        self.assertIn("perGameUnits lacks ShaderPool", out)
        self.assertIn("holds the per-game unit ShaderPool.cpp.o", out)
        # a platform main in the engine library (an MSVC member path)
        self.clear()
        archive(self.dir, "windows-x64-d3d11-release",
                {"jasperengine.lib": gnu_ar({**ENGINE, r"engine\CMakeFiles\jasperengine.dir\platform\win\main.cpp.obj": b"o"})},
                per_game=PER_GAME[:2] + MAINS["windows"])
        code, out = self.run_check("--no-coverage")
        self.assertEqual(code, 1, out)
        self.assertIn("main.cpp.obj (R6", out)

    def test_an_asset_over_the_limit(self):
        archive(self.dir, "linux-x64-glcore-release", {"libjasperengine.a": gnu_ar(ENGINE)})
        saved = ce.ASSET_LIMIT
        try:
            ce.ASSET_LIMIT = 50
            player(self.dir, "linux-x64-glcore-release", symbols=True).write_bytes(b"x" * 60)
            code, out = self.run_check("--no-coverage")
            self.assertEqual(code, 1, out)
            self.assertIn("-symbols.zip: 60 bytes, over the 50", out)
        finally:
            ce.ASSET_LIMIT = saved

    def test_the_toolchain_is_r8_s_pin(self):
        for archive_id, toolchain, ok in (("windows-x64-glcore-release", {"linkerMin": "14.43"}, False),
                                          ("windows-x64-glcore-release", {"linkerMin": "14.44"}, True),
                                          ("macos-universal-metal-release", {"xcode": "26.0"}, False),
                                          ("ios-universal-metal-release", {"xcode": "26.6"}, False),
                                          ("android-arm64-gles3-release", {"ndk": "28.1.13356709"}, False),
                                          ("web-wasm32-gles3-release", {"emsdk": "6.0.9"}, False),
                                          ("linux-x64-vulkan-release", {"kind": "system", "glibcFloor": "2.35"}, False)):
            self.clear()
            platform = archive_id.split("-")[0]
            lib = {"windows": "jasperengine.lib"}.get(platform, "libjasperengine.a")
            archive(self.dir, archive_id, {lib: bsd_ar(ENGINE) if platform in ("macos", "ios") else gnu_ar(ENGINE)},
                    per_game=PER_GAME[:2] + MAINS.get(platform, []), toolchain=toolchain)
            code, out = self.run_check("--no-coverage")
            self.assertEqual(code == 0, ok, (archive_id, toolchain, out))
            if not ok:
                self.assertIn("not R8's", out)

    def test_every_release_player_has_its_archive(self):
        for pid in ("linux-x64-glcore-release", "linux-x64-glcore-release-lite3d", "android-universal-gles3-release"):
            player(self.dir, pid)
        archive(self.dir, "linux-x64-glcore-release", {"libjasperengine.a": gnu_ar(ENGINE)})
        archive(self.dir, "android-arm64-gles3-release", {"libjasperengine.a": gnu_ar(ENGINE)}, per_game=PER_GAME[:2] + MAINS["android"])
        code, out = self.run_check("--android-abis", "arm64-v8a x86_64")
        self.assertEqual(code, 1, out)
        self.assertIn("jasperengine-enginelib-linux-x64-glcore-release-lite3d: missing", out)
        self.assertIn("jasperengine-enginelib-android-x64-gles3-release: missing", out)
        self.assertNotIn("android-arm64-gles3-release: missing", out)
        for d in self.dir.glob("jasperengine-enginelib-*"):
            d.unlink()
        code, out = self.run_check()
        self.assertIn("no jasperengine-enginelib-*.zip", out)


    def test_the_records_show_a_player_without_its_archive(self):
        records = self.dir / "records"
        records.mkdir()

        def check(*archives: tuple[str, str]) -> tuple[int, str]:
            (records / "job.json").write_text(json.dumps({"format": 1, "archives": [
                {"file": "f.zip", "kind": kind, "id": archive_id, "version": "v1", "sha256": "0" * 64, "bytes": 1}
                for kind, archive_id in archives]}))
            out = io.StringIO()
            with redirect_stdout(out):
                return ce.main(["--records", str(records), "--android-abis", "arm64-v8a x86_64"]), out.getvalue()

        players = (("player", "linux-x64-glcore-release"), ("player", "android-universal-gles3-release"))
        code, out = check(*players, ("enginelib", "linux-x64-glcore-release"), ("enginelib", "android-arm64-gles3-release"),
                          ("enginelib", "android-x64-gles3-release"))
        self.assertEqual(code, 0, out)
        code, out = check(*players, ("enginelib", "linux-x64-glcore-release"), ("enginelib", "android-arm64-gles3-release"))
        self.assertEqual(code, 1, out)
        self.assertIn("jasperengine-enginelib-android-x64-gles3-release: missing", out)
        self.assertNotIn("glcore-release: missing", out)
        code, out = check(*players)
        self.assertIn("no enginelib archive recorded", out)
        (records / "job.json").write_text("{}")
        with redirect_stdout(io.StringIO()):
            self.assertEqual(ce.main(["--records", str(records)]), 1)


class Formats(unittest.TestCase):
    def test_ar_flavours(self):
        members = {"A.cpp.o": b"aa", "AVeryLongSourceFileNameIndeed.cpp.o": b"bbb"}
        self.assertEqual(ce.ar_members(gnu_ar(members)), list(members.items()))
        self.assertEqual(ce.ar_members(bsd_ar(members)), list(members.items()))
        self.assertEqual([n for n, _ in ce.ar_members(fat(bsd_ar(members), bsd_ar({"C.o": b"c"})))],
                         ["A.cpp.o", "AVeryLongSourceFileNameIndeed.cpp.o", "C.o"])
        with self.assertRaises(ValueError):
            ce.ar_members(b"\x7fELF")

    def test_names(self):
        for name, archive_id, version in (
                ("jasperengine-enginelib-linux-x64-glcore-release-nightly-20261129.zip", "linux-x64-glcore-release", "nightly-20261129"),
                ("jasperengine-enginelib-linux-x64-glcore-release-lite3d-v0.7.1-3-gabc-dirty.zip", "linux-x64-glcore-release-lite3d", "v0.7.1-3-gabc-dirty"),
                ("jasperengine-enginelib-android-armv7-gles3-release-ui-v1.0.0.zip", "android-armv7-gles3-release-ui", "v1.0.0"),
                ("jasperengine-enginelib-linux-x64-glcore-release-lite2d-bundles-v1.0.0.zip", "linux-x64-glcore-release-lite2d-bundles", "v1.0.0")):
            m = ce.NAME.match(name)
            self.assertEqual((m.group("id"), m.group("version")), (archive_id, version), name)
        self.assertEqual(ce.expected_ids(["android-universal-gles3-release-core", "web-wasm32-gles3-release"], ["arm64-v8a", "x86_64"]),
                         ["android-arm64-gles3-release-core", "android-x64-gles3-release-core", "web-wasm32-gles3-release"])


class ReleaseWorkflow(unittest.TestCase):
    """AC2 in build-release.yml: every players-* job packages its engine library archives (ENGINELIB=1), checks them
    (tools/ci/enginelib_check.sh) and uploads them as enginelib-archives-<job>, apart from its player-archives-<job>;
    player-hashes checks R2's coverage and writes the table from the records each job made of both; publish uploads both (so SHA256SUMS lists them)."""

    text = (HERE.parents[1] / ".github/workflows/build-release.yml").read_text()

    def job(self, name: str) -> str:
        start = self.text.index(f"\n  {name}:\n")
        end = self.text.find("\n  ", start + 1)
        while end >= 0 and self.text[end + 3] == " ":
            end = self.text.find("\n  ", end + 1)
        return self.text[start:end if end >= 0 else len(self.text)]

    def test_every_players_job_packages_checks_and_uploads_its_archives(self):
        for name, artifact in (("players-linux", "linux-${{ matrix.backend }}"), ("players-web", "web"),
                               ("players-android", "android-${{ matrix.variant }}"), ("players-windows", "windows-${{ matrix.backend }}"),
                               ("players-apple", "apple-${{ matrix.target }}")):
            block = self.job(name)
            self.assertIn("      ENGINELIB: '1'\n", block, name)
            self.assertIn("tools/ci/enginelib_check.sh --no-coverage build/enginelibs/archives build/players/archives", block, name)
            # one folder each: upload-artifact roots a multi-path artifact at the paths' common folder, which
            # would put the zips below enginelibs/archives/ where the nightly's jobs look for them at the top
            self.assertIn(f"name: enginelib-archives-{artifact}\n          path: build/enginelibs/archives/*.zip\n", block, name)
            self.assertIn(f"name: player-archives-{artifact}\n          path: build/players/archives/*.zip\n", block, name)

            # and records them for player-hashes: a file name of its own, as the artifacts are merged into one folder
            record = re.search(r'write_hashes\.py build/players/archives build/enginelibs/archives --version \$JASPERENGINE_VERSION '
                               r'--record build/archive-records/([\w$-]+)\.json"', block)
            self.assertTrue(record, name)
            self.assertEqual("$" in record.group(1), "matrix" in artifact, name)
            self.assertIn(f"name: archive-records-{artifact}\n          path: build/archive-records/*.json\n", block, name)

    def test_the_table_and_the_release_hold_them(self):
        self.assertIn("pattern: enginelib-archives-*", self.job("publish"))
        # and compares what it publishes with the hashes the editors hold (tools/ci/test_release.py)
        self.assertIn("pattern: archive-records-*\n          path: build/archive-records\n", self.job("publish"))
        self.assertIn("ARCHIVE_RECORDS: build/archive-records\n", self.job("publish"))
        hashes = self.job("player-hashes")
        self.assertIn("python3 tools/ci/check_enginelib.py --records build/archive-records\n          --android-abis "
                      "'arm64-v8a armeabi-v7a x86_64'", hashes)
        self.assertIn("python3 tools/players/write_hashes.py build/archive-records --version $JASPERENGINE_VERSION", hashes)
        # the records alone: downloading the 50 GB of archives took the job past its timeout (run 52439718866)
        self.assertEqual(re.findall(r"^          (?:pattern|name): (.+)$", hashes, re.M), ["archive-records-*", "player-hashes"])


if __name__ == "__main__":
    unittest.main(verbosity=2)
