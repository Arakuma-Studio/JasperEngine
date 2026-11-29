"""Tests of tools/ci/check_enginelib.py (python3 -I tools/ci/test_check_enginelib.py; stdlib only, no build).

Synthetic engine library archives (GNU, BSD and MSVC ar libraries, a Mach-O universal one, COFF objects with and
without .debug$S, big-object ones too): a good archive passes; a broken R6 list fails it (a per-game unit in the
library, or a list short of one: docs/specs/S102-prebuilt-engine-library.md AC2, AC9's red control); so do a
Windows object with debug information, an archive over R14, an asset over 1.5 GB, a file that is not
enginelib-info.json's, an entry outside the archive, a toolchain that is not R8's pin, and a release player
with no engine library archive (R2).
"""

from __future__ import annotations

import hashlib
import io
import json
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


def coff(sections: list[str], bigobj: bool = False) -> bytes:
    """A COFF object with these sections (names over 8 characters through the string table)."""
    strings = b""
    headers = b""
    for name in sections:
        raw = name.encode()
        if len(raw) > 8:
            raw = f"/{4 + len(strings)}".encode()
            strings += name.encode() + b"\0"
        headers += raw.ljust(8, b"\0") + b"\0" * 32
    table = struct.pack("<I", 4 + len(strings)) + strings
    if bigobj:
        head = struct.pack("<HHHHI", 0, 0xFFFF, 2, 0x8664, 0) + b"\0" * 16 + struct.pack("<IIIIIII", 0, 0, 0, 0, len(sections), 0, 0)
        symtab = len(head) + len(headers)
        head = head[:48] + struct.pack("<I", symtab) + head[52:]
    else:
        symtab = 20 + len(headers)
        head = struct.pack("<HHIIIHH", 0x8664, len(sections), 0, symtab, 0, 0, 0)
    return head + headers + table


def archive(directory: Path, archive_id: str, libs: dict[str, bytes], per_game=PER_GAME, toolchain=None,
            tamper: str = "", extra: dict[str, bytes] | None = None) -> Path:
    files = {f"lib/{n}": b for n, b in libs.items()}
    listed = {rel: {"sha256": hashlib.sha256(b).hexdigest(), "size": len(b)} for rel, b in files.items()}
    if tamper == "hash":
        listed[next(iter(listed))]["sha256"] = "0" * 64
    if tamper == "unlisted":
        files["lib/stray.a"] = gnu_ar({})
    if tamper == "missing":
        listed["lib/gone.a"] = {"sha256": "0" * 64, "size": 1}
    platform = archive_id.split("-")[0]
    default = {"linux": {"kind": "clang", "version": "20.1.8", "glibcFloor": "2.35"},
               "windows": {"kind": "msvc", "version": "14.44.35207"}, "macos": {"kind": "appleclang", "xcode": "26.1.1"},
               "ios": {"kind": "appleclang", "xcode": "26.1.1"}, "android": {"kind": "ndk", "ndk": "28.2.13676358"},
               "web": {"kind": "emscripten", "emsdk": "6.0.10"}}[platform]
    info = {"schemaVersion": 1, "id": archive_id, "engineVersion": VERSION, "toolchain": toolchain or default,
            "perGameUnits": per_game, "files": listed}
    path = directory / f"jasperengine-enginelib-{archive_id}-{VERSION}.zip"
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr(f"{archive_id}/enginelib-info.json", json.dumps(info))
        for rel, data in files.items():
            z.writestr(f"{archive_id}/{rel}", data)
        for rel, data in (extra or {}).items():
            z.writestr(rel, data)
    return path


def player(directory: Path, player_id: str, symbols: bool = False) -> Path:
    path = directory / f"jasperengine-player-{player_id}-{VERSION}{'-symbols' if symbols else ''}.zip"
    with zipfile.ZipFile(path, "w") as z:
        z.writestr("x", "x")
    return path


ENGINE = {"Scene.cpp.o": b"o", "Renderer.cpp.o": b"o", "LongEngineSourceFileName.cpp.o": b"o"}


class Check(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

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
        self.assertIn("libjasperengine.a", out)
        self.assertIn("3 members", out)
        self.assertIn("per-game units: core/pool/ShaderPool.cpp", out)

    def test_a_broken_r6_list_fails(self):
        # AC9's red control: ShaderPool left off the list, so it was compiled into the library
        archive(self.dir, "linux-x64-glcore-release", {"libjasperengine.a": gnu_ar({**ENGINE, "ShaderPool.cpp.o": b"o"})},
                per_game=[u for u in PER_GAME if "ShaderPool" not in u])
        code, out = self.run_check("--no-coverage")
        self.assertEqual(code, 1, out)
        self.assertIn("perGameUnits lacks ShaderPool", out)
        self.assertIn("holds the per-game unit ShaderPool.cpp.o", out)
        # a unit the list names, found in any library (an MSVC path, a long name)
        for d in self.dir.glob("*.zip"):
            d.unlink()
        archive(self.dir, "linux-x64-glcore-release",
                {"libjasperengine.a": gnu_ar({**ENGINE, r"engine\CMakeFiles\jasperengine.dir\platform\linux\main.cpp.obj": b"o"})})
        code, out = self.run_check("--no-coverage")
        self.assertEqual(code, 1, out)
        self.assertIn("main.cpp.obj (R6", out)

    def test_windows_objects_without_debug_information(self):
        clean = gnu_ar({"Scene.cpp.obj": coff([".text", ".data"]), "Big.cpp.obj": coff([".text$mn", ".rdata"], bigobj=True)})
        archive(self.dir, "windows-x64-d3d11-release", {"jasperengine.lib": clean})
        code, out = self.run_check("--no-coverage")
        self.assertEqual(code, 0, out)
        for big in (False, True):
            for d in self.dir.glob("*.zip"):
                d.unlink()
            archive(self.dir, "windows-x64-d3d11-release",
                    {"jasperengine.lib": gnu_ar({"Scene.cpp.obj": coff([".text", ".debug$S", ".debug$T"], bigobj=big)})})
            code, out = self.run_check("--no-coverage")
            self.assertEqual(code, 1, out)
            self.assertIn("Scene.cpp.obj holds a .debug$S section", out)

    def test_sizes(self):
        archive(self.dir, "linux-x64-glcore-release", {"libjasperengine.a": gnu_ar(ENGINE)})
        saved = ce.ARCHIVE_LIMIT, ce.ASSET_LIMIT
        try:
            ce.ARCHIVE_LIMIT = 100
            code, out = self.run_check("--no-coverage")
            self.assertEqual(code, 1, out)
            self.assertIn("over R14's 100", out)
            ce.ARCHIVE_LIMIT = saved[0]
            ce.ASSET_LIMIT = 50
            player(self.dir, "linux-x64-glcore-release", symbols=True).write_bytes(b"x" * 60)
            code, out = self.run_check("--no-coverage")
            self.assertIn("-symbols.zip: 60 bytes, over the 50", out)
        finally:
            ce.ARCHIVE_LIMIT, ce.ASSET_LIMIT = saved

    def test_the_files_are_enginelib_info_json_s(self):
        for tamper, text in (("hash", "sha256 or size is not"), ("unlisted", "stray.a is not in enginelib-info.json"),
                             ("missing", "names lib/gone.a, which the archive lacks")):
            for d in self.dir.glob("*.zip"):
                d.unlink()
            archive(self.dir, "linux-x64-glcore-release", {"libjasperengine.a": gnu_ar(ENGINE)}, tamper=tamper)
            code, out = self.run_check("--no-coverage")
            self.assertEqual(code, 1, (tamper, out))
            self.assertIn(text, out)
        for d in self.dir.glob("*.zip"):
            d.unlink()
        archive(self.dir, "linux-x64-glcore-release", {"libjasperengine.a": gnu_ar(ENGINE)}, extra={"../escape.txt": b"x"})
        code, out = self.run_check("--no-coverage")
        self.assertIn("leaves the archive's directory", out)

    def test_the_toolchain_is_r8_s_pin(self):
        for archive_id, toolchain, ok in (("windows-x64-glcore-release", {"version": "14.43.34808"}, False),
                                          ("windows-x64-glcore-release", {"version": "14.44.35207"}, True),
                                          ("macos-universal-metal-release", {"xcode": "26.0"}, False),
                                          ("ios-universal-metal-release", {"xcode": "26.6"}, False),
                                          ("android-arm64-v8a-gles3-release", {"ndk": "28.1.13356709"}, False),
                                          ("web-wasm32-gles3-release", {"emsdk": "6.0.9"}, False),
                                          ("linux-x64-vulkan-release", {"kind": "gcc", "glibcFloor": "2.35"}, False)):
            for d in self.dir.glob("*.zip"):
                d.unlink()
            platform = archive_id.split("-")[0]
            per_game = PER_GAME[:2] + {"linux": ["main.cpp"], "windows": ["main.cpp"], "web": ["main.cpp"],
                                       "android": ["AndroidMain.cpp"]}.get(platform, [])
            lib = {"windows": "jasperengine.lib"}.get(platform, "libjasperengine.a")
            archive(self.dir, archive_id, {lib: bsd_ar(ENGINE) if platform in ("macos", "ios") else gnu_ar(ENGINE)},
                    per_game=per_game, toolchain=toolchain)
            code, out = self.run_check("--no-coverage")
            self.assertEqual(code == 0, ok, (archive_id, toolchain, out))
            if not ok:
                self.assertIn("not R8's", out)

    def test_every_release_player_has_its_archive(self):
        for pid in ("linux-x64-glcore-release", "linux-x64-glcore-release-lite3d", "android-universal-gles3-release"):
            player(self.dir, pid)
        archive(self.dir, "linux-x64-glcore-release", {"libjasperengine.a": gnu_ar(ENGINE)})
        archive(self.dir, "android-arm64-v8a-gles3-release", {"libjasperengine.a": gnu_ar(ENGINE)},
                per_game=PER_GAME[:2] + ["AndroidMain.cpp"], toolchain={"ndk": "28.2.13676358"})
        code, out = self.run_check("--android-abis", "arm64-v8a x86_64")
        self.assertEqual(code, 1, out)
        self.assertIn("jasperengine-enginelib-linux-x64-glcore-release-lite3d: missing", out)
        self.assertIn("jasperengine-enginelib-android-x86_64-gles3-release: missing", out)
        self.assertNotIn("android-arm64-v8a-gles3-release: missing", out)
        # and no engine library archive at all
        for d in self.dir.glob("jasperengine-enginelib-*"):
            d.unlink()
        code, out = self.run_check()
        self.assertIn("no jasperengine-enginelib-*.zip", out)


class Formats(unittest.TestCase):
    def test_ar_flavours(self):
        members = {"A.cpp.o": b"aa", "AVeryLongSourceFileNameIndeed.cpp.o": b"bbb"}
        self.assertEqual(ce.ar_members(gnu_ar(members)), list(members.items()))
        self.assertEqual(ce.ar_members(bsd_ar(members)), list(members.items()))
        # an Apple universal library: each slice's members
        self.assertEqual([n for n, _ in ce.ar_members(fat(bsd_ar(members), bsd_ar({"C.o": b"c"})))],
                         ["A.cpp.o", "AVeryLongSourceFileNameIndeed.cpp.o", "C.o"])
        with self.assertRaises(ValueError):
            ce.ar_members(b"\x7fELF")

    def test_coff_sections(self):
        self.assertEqual(ce.coff_sections(coff([".text", ".debug$S"])), [".text", ".debug$S"])
        self.assertEqual(ce.coff_sections(coff([".text", ".a_very_long_section"])), [".text", ".a_very_long_section"])
        self.assertEqual(ce.coff_sections(coff([".text", ".debug$S"], bigobj=True)), [".text", ".debug$S"])
        # an import object (version 0) has none
        self.assertEqual(ce.coff_sections(struct.pack("<HHHH", 0, 0xFFFF, 0, 0x8664) + b"\0" * 40), [])

    def test_names(self):
        for name, archive_id, version in (
                ("jasperengine-enginelib-linux-x64-glcore-release-nightly-20261129.zip", "linux-x64-glcore-release", "nightly-20261129"),
                ("jasperengine-enginelib-linux-x64-glcore-release-lite3d-v0.7.1-3-gabc-dirty.zip", "linux-x64-glcore-release-lite3d", "v0.7.1-3-gabc-dirty"),
                ("jasperengine-enginelib-android-armeabi-v7a-gles3-release-ui-v1.0.0.zip", "android-armeabi-v7a-gles3-release-ui", "v1.0.0")):
            m = ce.NAME.match(name)
            self.assertEqual((m.group("id"), m.group("version")), (archive_id, version), name)
        self.assertEqual(ce.expected_ids(["android-universal-gles3-release-core", "web-wasm32-gles3-release"], ["arm64-v8a", "x86_64"]),
                         ["android-arm64-v8a-gles3-release-core", "android-x86_64-gles3-release-core", "web-wasm32-gles3-release"])


if __name__ == "__main__":
    unittest.main(verbosity=2)
