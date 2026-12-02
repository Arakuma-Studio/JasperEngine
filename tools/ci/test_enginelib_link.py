"""Tests of tools/ci/enginelib_link.py and tools/ci/enginelib_fetch.py (python3 -I tools/ci/test_enginelib_link.py;
stdlib only, no build, no editor).

docs/specs/S102-prebuilt-engine-library.md AC3, AC6: the binary facts of synthetic ELF, PE, Mach-O (and universal)
and wasm files; the comparison that fails another export, another linker or a section more than 1 % apart (and
ignores debug sections); Ninja's log read for the units a prebuilt build compiled, which may not be the archive's;
the archives unpacked into the editor's layout, a tampered or escaping one refused with nothing left behind.
"""

from __future__ import annotations

import hashlib
import json
import struct
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import enginelib_fetch as ef  # noqa: E402
import enginelib_link as el  # noqa: E402


def elf(sections: dict[str, bytes], exports: list[str], hidden: list[str] = (), comment: bytes = b"clang version 20.1.8\0Linker: LLD 20.1.8\0") -> bytes:
    """A 64-bit little-endian ELF: the given sections, .dynsym/.dynstr defining the exports (and hidden ones)."""
    dynstr = b"\0"
    syms = [b"\0" * 24]
    for name, vis in [(n, 0) for n in exports] + [(n, 2) for n in hidden]:
        syms.append(struct.pack("<IBBHQQ", len(dynstr), (1 << 4) | 2, vis, 1, 0, 0))
        dynstr += name.encode() + b"\0"
    syms.append(struct.pack("<IBBHQQ", len(dynstr), (1 << 4) | 2, 0, 0, 0, 0))   # an undefined import
    dynstr += b"puts\0"
    named = [(".text", 1, sections.get(".text", b"\x90" * 64)), *[(n, 1, b) for n, b in sections.items() if n != ".text"],
             (".comment", 1, comment), (".dynstr", 3, dynstr), (".dynsym", 11, b"".join(syms))]
    shstr = b"\0"
    offsets = []
    body = b""
    for name, _t, data in named:
        offsets.append((len(shstr), 64 + len(body)))
        shstr += name.encode() + b"\0"
        body += data
    shstr_name = len(shstr)
    shstr += b".shstrtab\0"
    shstr_off = 64 + len(body)
    body += shstr
    shoff = 64 + len(body)
    headers = [b"\0" * 64]
    dynstr_index = 1 + [n for n, _t, _d in named].index(".dynstr")
    for (name, typ, data), (noff, off) in zip(named, offsets):
        link = dynstr_index if typ == 11 else 0
        headers.append(struct.pack("<IIQQQQIIQQ", noff, typ, 2, 0, off, len(data), link, 0, 1, 24 if typ == 11 else 0))
    headers.append(struct.pack("<IIQQQQIIQQ", shstr_name, 3, 0, 0, shstr_off, len(shstr), 0, 0, 1, 0))
    ident = b"\x7fELF" + bytes([2, 1, 1]) + b"\0" * 9
    header = ident + struct.pack("<HHIQQQIHHHHHH", 3, 62, 1, 0, 0, shoff, 0, 64, 0, 0, 64, len(headers), len(headers) - 1)
    return header + body + b"".join(headers)


def pe(sections: dict[str, int], exports: list[str], linker=(14, 44)) -> bytes:
    """A PE32+ image: its sections' virtual sizes, an export table in .edata, the linker version."""
    names = b"".join(n.encode() + b"\0" for n in exports)
    edata_rva = 0x1000
    name_ptrs_rva = edata_rva + 40
    strings_rva = name_ptrs_rva + 4 * len(exports)
    offs, pos = [], 0
    for n in exports:
        offs.append(strings_rva + pos)
        pos += len(n) + 1
    edata = struct.pack("<IIHHIIIIIII", 0, 0, 0, 0, 0, 1, 0, len(exports), 0, name_ptrs_rva, 0) + b"".join(struct.pack("<I", o) for o in offs) + names
    all_sections = {".edata": len(edata), **sections}
    nsec = len(all_sections)
    opt = struct.pack("<HBB", 0x20B, *linker) + b"\0" * (112 - 4) + struct.pack("<II", edata_rva if exports else 0, len(edata)) + b"\0" * 120
    pe_off = 64
    headers_size = pe_off + 24 + len(opt) + 40 * nsec
    raw_start = (headers_size + 0x1FF) & ~0x1FF
    table, raw = b"", b""
    rva = edata_rva
    for name, vsize in all_sections.items():
        data = edata if name == ".edata" else b"\0" * min(vsize, 16)
        table += name.encode().ljust(8, b"\0") + struct.pack("<IIIIIIHHI", vsize, rva, len(data), raw_start + len(raw), 0, 0, 0, 0, 0)
        raw += data + b"\0" * ((-len(data)) % 0x200)
        rva += 0x1000 * (1 + vsize // 0x1000)
    dos = b"MZ" + b"\0" * 58 + struct.pack("<I", pe_off)
    coff = b"PE\0\0" + struct.pack("<HHIIIHH", 0x8664, nsec, 0, 0, 0, len(opt), 0x22)
    head = dos + coff + opt + table
    return head + b"\0" * (raw_start - len(head)) + raw


def macho(sections: dict[str, int], exports: list[str], ld=(1167, 4, 1)) -> bytes:
    """A 64-bit Mach-O: one segment of the given sections (seg,sect: size), a symtab of external defined symbols
    (and a local one), LC_BUILD_VERSION with ld's version."""
    segs = {}
    for key, size in sections.items():
        seg, sect = key.split(",")
        segs.setdefault(seg, []).append((sect, size))
    cmds = b""
    for seg, sects in segs.items():
        body = b"".join(s.encode().ljust(16, b"\0") + seg.encode().ljust(16, b"\0") + struct.pack("<QQIIIIIIII", 0, size, 0, 0, 0, 0, 0, 0, 0, 0)
                        for s, size in sects)
        cmds += struct.pack("<II", 0x19, 72 + len(body)) + seg.encode().ljust(16, b"\0") + struct.pack("<QQQQiiII", 0, 0, 0, 0, 7, 7, len(sects), 0) + body
    version = (ld[0] << 16) | (ld[1] << 8) | ld[2]
    cmds += struct.pack("<IIIIIIII", 0x32, 32, 1, 0, 0, 1, 3, version)
    strtab = b"\0"
    symbols = []
    for name, ntype in [(n, 0x0F) for n in exports] + [("_local", 0x0E)]:
        symbols.append(struct.pack("<IBBHQ", len(strtab), ntype, 1, 0, 0))
        strtab += name.encode() + b"\0"
    symoff = 32 + len(cmds) + 24
    cmds += struct.pack("<IIIIII", 0x2, 24, symoff, len(symbols), symoff + 16 * len(symbols), len(strtab))
    header = struct.pack("<IiiIIIII", 0xFEEDFACF, 0x0100000C, 0, 2, len(segs) + 2, len(cmds), 0, 0)
    return header + cmds + b"".join(symbols) + strtab


def universal(*slices: bytes) -> bytes:
    out = struct.pack(">II", 0xCAFEBABE, len(slices))
    offset = 8 + 20 * len(slices)
    body = b""
    for i, s in enumerate(slices):
        out += struct.pack(">iiIII", (0x0100000C, 0x01000007)[i], 0, offset + len(body), len(s), 3)
        body += s
    return out + body


def leb(n: int) -> bytes:
    out = b""
    while True:
        byte = n & 0x7F
        n >>= 7
        out += bytes([byte | (0x80 if n else 0)])
        if not n:
            return out


def wasm(sections: dict[int, int], exports: list[str], producers: bytes = b"\x01\x0cprocessed-by\x01\x05clang\x0620.1.8") -> bytes:
    out = b"\0asm\x01\0\0\0"
    for sid, size in sections.items():
        out += bytes([sid]) + leb(size) + b"\0" * size
    exp = leb(len(exports)) + b"".join(leb(len(n)) + n.encode() + b"\0" + leb(0) for n in exports)
    out += b"\x07" + leb(len(exp)) + exp
    name = b"producers"
    custom = leb(len(name)) + name + producers
    return out + b"\0" + leb(len(custom)) + custom


class Facts(unittest.TestCase):
    def test_elf(self):
        facts = el.elf_facts(elf({".rodata": b"x" * 100}, ["main", "jasperengine_entry"], hidden=["internal"]))
        self.assertEqual(facts["format"], "elf")
        self.assertEqual(facts["sections"][".rodata"], 100)
        self.assertEqual(facts["exports"], ["jasperengine_entry", "main"])   # not hidden, not undefined
        self.assertEqual(facts["linker"], "Linker: LLD 20.1.8; clang version 20.1.8")

    def test_pe(self):
        facts = el.pe_facts(pe({".text": 5000, ".rdata": 1200}, ["NvOptimusEnablement", "AmdPowerXpressRequestHighPerformance"]))
        self.assertEqual((facts["sections"][".text"], facts["sections"][".rdata"]), (5000, 1200))
        self.assertEqual(facts["exports"], ["AmdPowerXpressRequestHighPerformance", "NvOptimusEnablement"])
        self.assertEqual(facts["linker"], "14.44")

    def test_macho_and_universal(self):
        one = macho({"__TEXT,__text": 4096, "__DATA,__data": 128}, ["_main"])
        facts = el.macho_facts(one)
        self.assertEqual(facts["sections"], {"__TEXT,__text": 4096, "__DATA,__data": 128})
        self.assertEqual((facts["exports"], facts["linker"]), (["_main"], "ld 1167.4.1"))
        both = el.binary_facts_bytes(universal(one, macho({"__TEXT,__text": 5000}, ["_main"])))
        self.assertEqual(both["sections"]["16777228:__TEXT,__text"], 4096)
        self.assertEqual(both["sections"]["16777223:__TEXT,__text"], 5000)
        self.assertEqual(both["exports"], ["16777223:_main", "16777228:_main"])

    def test_wasm(self):
        facts = el.wasm_facts(wasm({1: 10, 10: 300, 11: 50}, ["_start", "malloc"]))
        self.assertEqual((facts["sections"]["code"], facts["sections"]["data"]), (300, 50))
        self.assertEqual(facts["exports"], ["_start", "malloc"])
        self.assertIn("clang", facts["linker"])


class Compare(unittest.TestCase):
    base = {"sections": {".text": 1_000_000, ".rodata": 200_000, ".debug_info": 9_000_000}, "exports": ["main"], "linker": "LLD 20"}

    def test_the_same_game(self):
        local = {**self.base, "sections": {".text": 1_009_000, ".rodata": 200_000, ".debug_info": 1}}
        self.assertEqual(el.compare(self.base, local), [])   # 0.9 %; debug sections differ per build

    def test_what_fails(self):
        cases = ({**self.base, "sections": {**self.base["sections"], ".text": 1_011_000}}, "section .text"),
        cases += ({**self.base, "exports": ["main", "extra"]}, "exported dynamic symbols differ"),
        cases += ({**self.base, "linker": "GNU ld 2.38"}, "another linker"),
        cases += ({**self.base, "sections": {".text": 1_000_000}}, "section .rodata only in the prebuilt build"),
        for local, text in cases:
            problems = el.compare(self.base, local)
            self.assertTrue(any(text in p for p in problems), (text, problems))


    def test_the_relro_page_padding_is_not_compared(self):
        # (the run that found it: every section within 0.16 %, .relro_padding 3,488 against 2,992)
        a = {**self.base, "sections": {**self.base["sections"], ".relro_padding": 3488}}
        b = {**self.base, "sections": {**self.base["sections"], ".relro_padding": 2992}}
        self.assertEqual(el.compare(a, b), [])


class Units(unittest.TestCase):
    def test_only_the_games_units(self):
        with tempfile.TemporaryDirectory() as d:
            log = Path(d) / ".ninja_log"
            log.write_text("# ninja log v6\n"
                           "0\t10\t1\tCMakeFiles/game.dir/cpp/Spinner.cpp.o\tab\n"
                           "0\t10\t1\tengine/CMakeFiles/jasperengine.dir/core/pool/ShaderPool.cpp.o\tcd\n"
                           "0\t10\t1\tCMakeFiles/game.dir/generated/MainScene.cpp.o\tef\n"
                           "0\t10\t1\tjasperengine-project\t01\n")
            objects = el.ninja_objects(log)
            self.assertEqual(len(objects), 3)
            info = {"files": {"lib/libjasperengine.a": {}, "lib/librmlui.a": {}}, "perGameUnits": ["core/pool/ShaderPool.cpp"]}
            targets = el.library_targets(info)
            self.assertEqual(targets, {"jasperengine", "rmlui"})
            self.assertEqual(el.foreign_objects(objects, targets, info["perGameUnits"]), [])
            # an engine unit the archive holds, compiled again (Windows' paths too): not the game's only
            more = objects + ["engine/CMakeFiles/jasperengine.dir/core/Scene.cpp.o", r"libs\CMakeFiles\rmlui.dir\Core\Box.cpp.obj"]
            self.assertEqual(el.foreign_objects(more, targets, info["perGameUnits"]),
                             ["engine/CMakeFiles/jasperengine.dir/core/Scene.cpp.o", r"libs\CMakeFiles\rmlui.dir\Core\Box.cpp.obj"])
            # Xcode's log: CompileC <object> <source>; an engine source compiled is the engine's, whatever its target
            xcode = ("CompileC /d/Build/Player.build/Objects/arm64/Scene.o /p/engine/core/Scene.cpp normal arm64 c++\n"
                     "CompileC /d/Build/Player.build/Objects/arm64/ShaderPool.o /p/engine/core/pool/ShaderPool.cpp normal arm64 c++\n"
                     "CompileC /d/Build/Player.build/Objects/arm64/Spinner.o /p/cpp/Spinner.cpp normal arm64 c++\n")
            sources = el.xcode_sources(xcode)
            self.assertEqual(len(sources), 3)
            self.assertEqual(el.foreign_sources(sources, ["core/pool/ShaderPool.cpp"]), ["/p/engine/core/Scene.cpp"])


def enginelib_zip(directory: Path, archive_id: str, files: dict[str, bytes], tamper: bool = False, extra: dict | None = None) -> Path:
    listed = {rel: {"sha256": hashlib.sha256(b).hexdigest(), "size": len(b)} for rel, b in files.items()}
    if tamper:
        listed[next(iter(listed))]["sha256"] = "0" * 64
    path = directory / f"jasperengine-enginelib-{archive_id}-nightly-20261129.zip"
    with zipfile.ZipFile(path, "w") as z:
        z.writestr(f"{archive_id}/enginelib-info.json", json.dumps({"schemaVersion": 1, "id": archive_id, "files": listed}))
        for rel, data in files.items():
            z.writestr(f"{archive_id}/{rel}", data)
        for rel, data in (extra or {}).items():
            z.writestr(rel, data)
    return path


class LikeWithLike(unittest.TestCase):
    """AC6's shared-tree build compiles the modules of the archive the prebuilt build linked."""

    def result(self, text: str):
        build = el.Build.__new__(el.Build)
        build.result = el.subprocess.CompletedProcess([], 0, stdout=text, stderr="")
        return build

    def test_every_module_for_the_full_archive(self):
        full = el.all_modules()
        prebuilt = self.result("engine_library: prebuilt linux-x64-glcore-release\nmodules: " + " ".join(full) + "\n")
        self.assertEqual(el.archive_modules(prebuilt, [{"id": "linux-x64-glcore-release", "modules": full}]), sorted(full))
        with tempfile.TemporaryDirectory() as d:
            for text, expected in (("name: A\nexport:\n  assetStripping: referencedOnly\n",
                                    "name: A\nexport:\n  stripEngineCode: false\n  assetStripping: referencedOnly\n"),
                                   ("name: A\n", "name: A\nexport:\n  stripEngineCode: false\n")):
                (Path(d) / "project.yaml").write_text(text)
                el.compile_every_module(Path(d))
                self.assertEqual((Path(d) / "project.yaml").read_text(), expected)

    def test_a_smaller_archive_or_a_game_shipping_other_modules_fails(self):
        lite = ["physics3d", "navigation", "soundlayer", "dialogue"]
        prebuilt = self.result("engine_library: prebuilt linux-x64-glcore-release-lite3d\nmodules: " + " ".join(lite) + "\n")
        with self.assertRaises(el.Failure):
            el.archive_modules(prebuilt, [{"id": "linux-x64-glcore-release-lite3d", "modules": lite}])
        prebuilt = self.result("engine_library: prebuilt linux-x64-glcore-release\nmodules: htmlui\n")
        with self.assertRaises(el.Failure):
            el.archive_modules(prebuilt, [{"id": "linux-x64-glcore-release", "modules": el.all_modules()}])


class Fetch(unittest.TestCase):
    def test_extract_into_the_editors_layout(self):
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            z = enginelib_zip(d, "linux-x64-glcore-release", {"lib/libjasperengine.a": b"!<arch>\n"})
            infos = ef.extract([z], d / "libs")
            self.assertEqual(infos[0]["id"], "linux-x64-glcore-release")
            self.assertEqual((d / "libs/linux-x64-glcore-release/lib/libjasperengine.a").read_bytes(), b"!<arch>\n")
            self.assertTrue((d / "libs/linux-x64-glcore-release/enginelib-info.json").is_file())

    def test_a_tampered_or_escaping_archive_leaves_nothing(self):
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            for z in (enginelib_zip(d, "linux-x64-vulkan-release", {"lib/libjasperengine.a": b"x"}, tamper=True),
                      enginelib_zip(d, "linux-x64-gles3-release", {"lib/libjasperengine.a": b"x"}, extra={"../evil": b"x"})):
                with self.assertRaises(ef.Refused):
                    ef.extract([z], d / "libs")
            self.assertEqual(list((d / "libs").iterdir()), [])

    def test_the_symbols_archive_beside_it_is_not_taken(self):
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            z = enginelib_zip(d, "linux-x64-glcore-release", {"lib/libjasperengine.a": b"!<arch>\n"})
            with zipfile.ZipFile(d / "jasperengine-enginelib-linux-x64-glcore-release-1-symbols.zip", "w") as s:
                s.writestr("libjasperengine.debug", b"dwarf")
            enginelib_zip(d, "web-wasm32-gles3-release", {"lib/libjasperengine.a": b"!<arch>\n"})
            self.assertEqual(el.platform_archives(d, "linux"), [z])
            self.assertEqual(ef.extract(el.platform_archives(d, "linux"), d / "libs")[0]["id"], "linux-x64-glcore-release")

    def test_the_game_binary(self):
        with tempfile.TemporaryDirectory() as d:
            out = Path(d) / "game-out"
            (out / "x.app/Contents/MacOS").mkdir(parents=True)
            (out / "x.app/Contents/MacOS/Game").write_bytes(b"\xcf\xfa\xed\xfe")
            (out / "player.wasm").write_bytes(b"\0asm")
            self.assertEqual(ef.game_binary(out, "macos").name, "Game")
            self.assertEqual(ef.game_binary(out, "web").name, "player.wasm")
            with zipfile.ZipFile(out / "game.apk", "w") as z:
                z.writestr("lib/armeabi-v7a/libjasperengine-android.so", b"32")
                z.writestr("lib/arm64-v8a/libjasperengine-android.so", b"64")
            self.assertEqual(ef.game_binary(out, "android").read_bytes(), b"64")
            self.assertEqual(ef.sha256sums(self.sums(Path(d))), {"a.zip": "ab" * 32, "b.zip": "cd" * 32})

    def sums(self, d: Path) -> Path:
        p = d / "SHA256SUMS"
        p.write_text(f"{'ab' * 32}  a.zip\n{'cd' * 32} *b.zip\n")
        return p


if __name__ == "__main__":
    unittest.main(verbosity=2)
