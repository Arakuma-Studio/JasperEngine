#!/usr/bin/env python3
"""Tests of tools/ci/platform-common.sh (python3 -I tools/ci/test_platform_common.py): cache_has finds a
cache entry in a CMakeCache.txt larger than a pipe's buffer under pipefail (the platform scripts' setting),
with Unix or Windows line ends, and not a line that is only a prefix of one. And of macos.sh package, with
Apple's tools stubbed: the .dmg's format.
"""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
COMMON = HERE / "platform-common.sh"


class CacheHas(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="platform-common-test-"))

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def cache_has(self, text: str, line: str) -> int:
        cache = self.tmp / "CMakeCache.txt"
        cache.write_bytes(text.encode())
        return subprocess.run(["bash", "-c", 'set -euo pipefail; . "$1"; cache_has "$2" "$3"', "_", str(COMMON), str(cache), line],
                              capture_output=True, text=True, timeout=60).returncode

    def test_an_early_entry_of_a_large_cache(self):
        # (a 2 MB cache with the entry near its top: grep -q stopped there and tr died of SIGPIPE, so the
        # macOS editor's package step said "the editor was built with its tests", release dry run 46114356440)
        filler = "".join(f"SOME_ENTRY_{i}:STRING=value\n" for i in range(80_000))
        for end in ("\n", "\r\n"):
            text = f"JASPERENGINE_TESTS:BOOL=OFF{end}" + filler.replace("\n", end)
            self.assertEqual(self.cache_has(text, "JASPERENGINE_TESTS:BOOL=OFF"), 0, repr(end))
            self.assertNotEqual(self.cache_has(text, "JASPERENGINE_TESTS:BOOL=ON"), 0, repr(end))
            self.assertNotEqual(self.cache_has(text, "JASPERENGINE_TESTS:BOOL=OF"), 0, repr(end))


class JobsArgs(unittest.TestCase):
    """The platform scripts' build parallelism: JOBS, else tools/ci/build_jobs.py's (the memory's), as
    tools/build.sh; before, Ninja's default (cores + 2) whatever the memory."""

    def jobs_args(self, **env) -> str:
        env = {**{k: v for k, v in os.environ.items() if k not in ("JOBS", "UNITY", "SANITIZE", "KEEP_GOING")}, **env}
        return subprocess.run(["bash", "-c", 'set -euo pipefail; . "$1"; echo "${JOBS_ARGS[*]}"', "_", str(COMMON)],
                              capture_output=True, text=True, timeout=60, env=env, check=True).stdout.strip()

    def test_jobs_else_the_memory(self):
        self.assertEqual(self.jobs_args(JOBS="5"), "-j 5")
        rule = subprocess.run([sys.executable, "-I", str(HERE / "build_jobs.py")], capture_output=True, text=True,
                              env={k: v for k, v in os.environ.items() if k not in ("UNITY", "SANITIZE")},
                              check=True, timeout=60).stdout.strip()
        self.assertEqual(self.jobs_args(), f"-j {rule}")
        self.assertEqual(self.jobs_args(KEEP_GOING="1"), f"-j {rule} -- -k 0")


class MacosPackage(unittest.TestCase):
    """macos.sh package's .dmg: LZMA, converted from an uncompressed image. hdiutil create, compressing by itself,
    leaves gaps in the file it compresses (44 MB of nightly-20261228's 379 MB; none after a convert)."""

    # a stub image's text is its history: "<format> of <what it was made from>"
    STUBS = {
        "lipo": "echo x86_64 arm64",
        "codesign": "exit 0",
        "ditto": 'if [[ "$1" == -c ]]; then echo zip > "${@: -1}"; else cp -R "$1" "$2"; fi',
        "hdiutil": '''verb="$1"; shift
while [[ $# -gt 0 ]]; do
    case "$1" in
        -format) format="$2"; shift 2 ;;
        -srcfolder) from="$(ls "$2" | xargs)"; shift 2 ;;
        -o) out="$2"; shift 2 ;;
        -volname) shift 2 ;;
        -ov) shift ;;
        *) if [[ "$verb" == convert ]]; then from="$(cat "$1")"; else out="$1"; fi; shift ;;
    esac
done
echo "$format of $from" > "$out"''',
    }

    def test_the_dmg_is_converted_to_lzma(self):
        with tempfile.TemporaryDirectory(prefix="macos-package-test-") as tmp:
            root, stubs = Path(tmp, "checkout"), Path(tmp, "stubs")
            (root / "tools/ci").mkdir(parents=True)
            for script in ("macos.sh", "platform-common.sh", "build_jobs.py"):
                shutil.copy(HERE / script, root / "tools/ci" / script)
            editor = root / "instdir/bin/JasperEngine.app/Contents/MacOS/JasperEngine"
            editor.parent.mkdir(parents=True)
            editor.touch(mode=0o755)
            cache = root / "build/macos/editor/CMakeCache.txt"
            cache.parent.mkdir(parents=True)
            cache.write_text("JASPERENGINE_TESTS:BOOL=OFF\nJASPERENGINE_EDITOR_VERSION:STRING=v1.2.3\n")
            stubs.mkdir()
            for name, body in self.STUBS.items():
                (stubs / name).write_text(f"#!/usr/bin/env bash\nset -eu\n{body}\n")
                (stubs / name).chmod(0o755)
            env = {k: v for k, v in os.environ.items() if not k.startswith(("MACOS_SIGN_", "APPLE_API_", "CI_"))}
            p = subprocess.run(["bash", str(root / "tools/ci/macos.sh"), "package", "v1.2.3"], capture_output=True, text=True,
                               timeout=60, env={**env, "PATH": f"{stubs}{os.pathsep}{env['PATH']}"})
            self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
            base = "JasperEngine-v1.2.3-macos-universal"
            self.assertEqual(sorted(f.name for f in (root / "dist").iterdir()), [f"{base}.dmg", f"{base}.zip"])
            self.assertEqual((root / f"dist/{base}.dmg").read_text(), "ULMO of UDRO of Applications JasperEngine.app\n")
            self.assertEqual(list((root / "build/macos").glob("dmg-*")), [])


if __name__ == "__main__":
    unittest.main()
