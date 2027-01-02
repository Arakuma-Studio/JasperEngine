#!/usr/bin/env python3
"""Tests of tools/ci/release.sh (python3 -I tools/ci/test_release.py), against a stand-in gh on PATH
that keeps its releases in a scratch directory: a release is a draft until every asset is on it at
its size, a group of files whose upload broke is sent again and no other, a dry run stays a draft of its own tag, a re-run takes a failed run's draft at its own commit or
re-uploads to a release of the same commit and refuses one of another, nightlies past the newest 14 go with their tags while
stable and toolchain releases stay, and the version, channel and commit checks.
"""

from __future__ import annotations

import hashlib
import json
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
SCRIPT = HERE / "release.sh"
COMMIT = "0123456789abcdef0123456789abcdef01234567"
VERSION = "nightly-20261112"

# releases.txt: "<tag> <draft> <commit>" lines; assets.txt: "<name> <size>" of the one release in play;
# starter.txt: "<id> <name>" of what a broken upload left, which GitHub shows in the asset list alone.
# An upload with the file FAKE_BREAK breaks off at it, FAKE_BREAKS times
FAKE_GH = r"""#!/usr/bin/env bash
S="$FAKE_STATE"
echo "gh $*" >> "$S/calls.log"
case "$1 $2" in
"release list")
    while read -r tag draft commit; do echo "$tag $draft"; done < "$S/releases.txt"; true ;;
"release view")
    line="$(grep "^$3 " "$S/releases.txt")" || { echo "release not found" >&2; exit 1; }
    if [[ "$*" == *databaseId* ]]; then echo 7; elif [[ "$*" == *assets* ]]; then cat "$S/assets.txt" 2>/dev/null; true; else echo "$line" | awk '{print $2}'; fi ;;
"release create")
    commit=""; args=("$@"); for i in "${!args[@]}"; do [[ "${args[$i]}" == --target ]] && commit="${args[$((i+1))]}"; done
    echo "$3 true $commit" >> "$S/releases.txt" ;;
"release edit")
    args=("$@"); for i in "${!args[@]}"; do [[ "${args[$i]}" == --target ]] && sed -i "s/^\($3 [a-z]*\) .*/\1 ${args[$((i+1))]}/" "$S/releases.txt"; done
    if [[ "$*" == *--draft=false* ]]; then sed -i "s/^$3 true /$3 false /" "$S/releases.txt"; fi ;;
"release upload")
    seen=0
    for a in "$@"; do
        if [[ $seen == 1 && "$a" != "${FAKE_SKIP:-none}" ]]; then
            if grep -q " $a$" "$S/starter.txt" 2>/dev/null; then echo "HTTP 422: ReleaseAsset.name already exists" >&2; exit 1; fi
            broken="$(cat "$S/broken" 2>/dev/null || echo 0)"
            if [[ "$a" == "${FAKE_BREAK:-none}" && $broken -lt ${FAKE_BREAKS:-0} ]]; then
                echo $((broken + 1)) > "$S/broken"
                echo "$((broken + 100)) $a" >> "$S/starter.txt"
                echo "HTTP 408: Upload body timed out due to inactivity" >&2; exit 1
            fi
            if grep -q "^$a " "$S/assets.txt" 2>/dev/null; then
                [[ "$*" == *--clobber* ]] || { echo "asset under the same name already exists: [$a]" >&2; exit 1; }
                sed -i "/^$a /d" "$S/assets.txt"
            fi
            echo "$a $(stat -c %s "$a")" >> "$S/assets.txt"
        fi
        [[ "$a" == -- ]] && seen=1
        true
    done ;;
"release delete")
    sed -i "/^$3 /d" "$S/releases.txt" ;;
"api repos/o/r/releases/generate-notes")
    echo "## What's Changed" ;;
"api repos/o/r/releases/7/assets"*)
    cat "$S/starter.txt" 2>/dev/null; true ;;
"api repos/o/r/releases/assets/"*)
    [[ "$*" == *"-X DELETE"* ]] || exit 3
    sed -i "/^${2##*/} /d" "$S/starter.txt" ;;
api*)
    awk -v t="${2##*/}" '$1 == t { print $3 }' "$S/releases.txt" ;;
*) echo "fake gh: unhandled $*" >&2; exit 3 ;;
esac
"""

EDITORS = ("windows-x64.zip", "linux-x86_64.AppImage", "linux-x86_64.AppImage.zsync", "linux-x86_64.zip",
           "macos-universal.zip", "macos-universal.dmg")


class ReleaseTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="release-test-"))
        (self.tmp / "bin").mkdir()
        gh = self.tmp / "bin" / "gh"
        gh.write_text(FAKE_GH)
        gh.chmod(0o755)
        self.state = self.tmp / "state"
        self.state.mkdir()
        (self.state / "releases.txt").write_text("")
        self.assets = self.tmp / "assets"
        self.assets.mkdir()
        for name in EDITORS:
            (self.assets / f"JasperEngine-{VERSION}-{name}").write_text(name)
        (self.assets / f"jasperengine-player-linux-x64-glcore-release-{VERSION}.zip").write_text("player")

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def run_script(self, *args: str, **env: str) -> subprocess.CompletedProcess:
        environ = dict(os.environ, PATH=f"{self.tmp / 'bin'}:{os.environ['PATH']}", FAKE_STATE=str(self.state),
                       GITHUB_REPOSITORY="o/r", RETRY_DELAY="0", **env)
        return subprocess.run(["bash", str(SCRIPT), *args], capture_output=True, text=True, env=environ, timeout=60)

    def releases(self) -> dict[str, tuple[str, str]]:
        lines = (self.state / "releases.txt").read_text().split("\n")
        return {tag: (draft, commit) for tag, draft, commit in (line.split() for line in lines if line.strip())}

    def calls(self) -> str:
        return (self.state / "calls.log").read_text()

    def test_publish_drafts_uploads_every_asset_then_publishes(self):
        p = self.run_script("publish", "nightly", VERSION, COMMIT, str(self.assets))
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertEqual(self.releases()[VERSION], ("false", COMMIT))
        sums = (self.assets / "SHA256SUMS").read_text()
        self.assertEqual(len(sums.splitlines()), len(EDITORS) + 1)
        self.assertNotIn("/", sums)
        uploaded = {line.split()[0] for line in (self.state / "assets.txt").read_text().splitlines()}
        self.assertEqual(uploaded, {p.name for p in self.assets.iterdir()})
        calls = self.calls()
        self.assertIn(f"release create {VERSION} --repo o/r --draft --target {COMMIT}", calls)
        self.assertIn("--prerelease", calls)
        self.assertIn("--draft=false --prerelease --latest=false", calls)
        self.assertLess(calls.index("release upload"), calls.index("--draft=false"))

    def uploads(self) -> list[tuple[str, ...]]:
        """The files of each `gh release upload`, in the order they were sent."""
        return [tuple(line.split(" -- ", 1)[1].split()) for line in self.calls().splitlines() if line.startswith("gh release upload ")]

    def more_archives(self) -> str:
        """Enough files for three groups; the name of one in the middle."""
        for n in range(18):
            (self.assets / f"jasperengine-enginelib-{n:02d}-{VERSION}.zip").write_text("library" * (n + 1))
        return f"jasperengine-enginelib-05-{VERSION}.zip"

    def test_an_upload_that_breaks_once_is_sent_again_with_its_group_alone(self):
        broken = self.more_archives()
        p = self.run_script("publish", "nightly", VERSION, COMMIT, str(self.assets), FAKE_BREAK=broken, FAKE_BREAKS="1")
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertEqual(self.releases()[VERSION], ("false", COMMIT))
        uploads = self.uploads()
        groups = set(uploads)
        self.assertEqual(len(groups), 3, uploads)
        self.assertEqual(sorted(name for group in groups for name in group), sorted(p.name for p in self.assets.iterdir()))
        for group in groups:
            self.assertEqual(uploads.count(group), 2 if broken in group else 1, group)
        # what the broken one left had to go first: GitHub keeps its name, and --clobber does not see it
        self.assertEqual((self.state / "starter.txt").read_text(), "")
        listed = (self.state / "assets.txt").read_text().splitlines()
        self.assertEqual(len(listed), len(set(listed)))

    def test_an_upload_that_always_breaks_leaves_the_draft(self):
        broken = self.more_archives()
        p = self.run_script("publish", "nightly", VERSION, COMMIT, str(self.assets), FAKE_BREAK=broken, FAKE_BREAKS="99")
        self.assertNotEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertEqual(sum(broken in group for group in self.uploads()), 5)
        self.assertIn("gave up after 5 tries", p.stderr)
        self.assertEqual(self.releases()[VERSION], ("true", COMMIT))
        self.assertNotIn("--draft=false", self.calls())

    def test_a_missing_upload_leaves_the_draft(self):
        p = self.run_script("publish", "nightly", VERSION, COMMIT, str(self.assets), FAKE_SKIP="SHA256SUMS")
        self.assertEqual(p.returncode, 1, p.stdout + p.stderr)
        self.assertIn("SHA256SUMS", p.stderr)
        self.assertEqual(self.releases()[VERSION], ("true", COMMIT))

    def test_a_missing_editor_package_publishes_nothing(self):
        (self.assets / f"JasperEngine-{VERSION}-macos-universal.dmg").unlink()
        p = self.run_script("publish", "nightly", VERSION, COMMIT, str(self.assets))
        self.assertEqual(p.returncode, 1, p.stdout + p.stderr)
        self.assertIn("macos-universal.dmg", p.stderr)
        self.assertNotIn(VERSION, self.releases())

    def test_an_archive_that_is_not_the_recorded_one_publishes_nothing(self):
        # the editors were built with the recorded hashes, and refuse any other archive
        player = f"jasperengine-player-linux-x64-glcore-release-{VERSION}.zip"
        library = f"jasperengine-enginelib-linux-x64-glcore-release-{VERSION}.zip"
        (self.assets / library).write_text("library")
        (self.assets / library.replace(".zip", "-symbols.zip")).write_text("not installed, so not recorded")

        def record(kind: str, name: str, text: str) -> dict:
            return {"file": name, "kind": kind, "id": "linux-x64-glcore-release", "version": VERSION,
                    "sha256": hashlib.sha256(text.encode()).hexdigest(), "bytes": len(text)}

        good = [record("player", player, "player"), record("enginelib", library, "library")]
        records = self.tmp / "records"
        records.mkdir()
        for archives, said in (([good[0]], f"{library}: its player job recorded no hash"),
                               ([good[0], record("enginelib", library, "another")], f"{library}: sha256 "),
                               ([*good, dict(good[0], id="gone", file=f"jasperengine-player-gone-{VERSION}.zip")],
                                f"jasperengine-player-gone-{VERSION}.zip: recorded, but not among the release's files"),
                               (None, "recorded no hash"), (good, "")):
            (records / "linux.json").unlink(missing_ok=True)
            if archives:
                (records / "linux.json").write_text(json.dumps({"format": 1, "archives": archives}))
            p = self.run_script("publish", "nightly", VERSION, COMMIT, str(self.assets), ARCHIVE_RECORDS=str(records))
            self.assertEqual(p.returncode, 1 if said else 0, p.stdout + p.stderr)
            self.assertIn(said, p.stderr)
            self.assertEqual(VERSION in self.releases(), not said)

    def test_a_dry_run_leaves_a_draft_of_its_own(self):
        # (its own tag: dry runs of two branches, and that night's nightly, shared nightly-<today>, and the
        # newest pending of them cancelled the others, dry run 46138345724)
        p = self.run_script("publish", "nightly", VERSION, "b" * 40, str(self.assets), "--dry-run", GITHUB_RUN_ID="77")
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertEqual(self.releases(), {f"{VERSION}-dry-run-77": ("true", "b" * 40)})
        self.assertNotIn("--draft=false", self.calls())
        self.assertIn(f"gh release delete {VERSION}-dry-run-77", p.stdout)
        # the assets keep the version's names
        self.assertIn(f"JasperEngine-{VERSION}-linux-x86_64.AppImage", (self.state / "assets.txt").read_text())
        # and the real run of the version makes its own, at its own commit
        p = self.run_script("publish", "nightly", VERSION, COMMIT, str(self.assets))
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertEqual(self.releases()[VERSION], ("false", COMMIT))
        self.assertEqual(self.releases()[f"{VERSION}-dry-run-77"], ("true", "b" * 40))

    def test_a_failed_runs_draft_is_taken_at_this_commit(self):
        # (an earlier run of the day, of another commit of main, stopped after its draft: this one takes it
        # and tags its own commit)
        (self.state / "releases.txt").write_text(f"{VERSION} true {'b' * 40}\n")
        p = self.run_script("publish", "nightly", VERSION, COMMIT, str(self.assets))
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertEqual(self.calls().count("release create"), 0)
        self.assertEqual(self.releases()[VERSION], ("false", COMMIT))

    def test_a_published_release_of_another_commit_is_refused(self):
        (self.state / "releases.txt").write_text(f"{VERSION} false {'f' * 40}\n")
        p = self.run_script("publish", "nightly", VERSION, COMMIT, str(self.assets))
        self.assertEqual(p.returncode, 1, p.stdout + p.stderr)
        self.assertIn("already published", p.stderr)
        self.assertNotIn("release upload", self.calls())

    def test_stable_is_latest(self):
        for name in EDITORS:
            (self.assets / f"JasperEngine-{VERSION}-{name}").rename(self.assets / f"JasperEngine-v1.2.3-{name}")
        (self.assets / f"jasperengine-player-linux-x64-glcore-release-{VERSION}.zip").rename(
            self.assets / "jasperengine-player-linux-x64-glcore-release-v1.2.3.zip")
        p = self.run_script("publish", "stable", "v1.2.3", COMMIT, str(self.assets))
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertIn("--draft=false --latest", self.calls())
        self.assertNotIn("--prerelease", self.calls())

    def test_newest_nightly_and_prune(self):
        lines = [f"nightly-202610{d:02d} false {str(d) * 40}"[:60] for d in range(1, 17)]
        lines.append("nightly-20261020 true x")
        lines.append("v0.7.1 false y")
        # the permanent toolchain releases (S102 R18), older than every nightly and sorting after them
        lines.append("toolchain-linux-x64-clang-23.1.6-r1 false z")
        lines.append("toolchain-linux-x64-clang-22.1.0-r1 false z")
        (self.state / "releases.txt").write_text("\n".join(lines) + "\n")
        p = self.run_script("newest-nightly")
        self.assertEqual(p.stdout.split()[0], "nightly-20261016")
        p = self.run_script("prune", "14", VERSION)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        left = self.releases()
        self.assertEqual(sorted(t for t in left if t.startswith("nightly-")), [f"nightly-202610{d:02d}" for d in range(3, 17)])
        self.assertIn("v0.7.1", left)
        self.assertIn("toolchain-linux-x64-clang-23.1.6-r1", left)
        self.assertIn("toolchain-linux-x64-clang-22.1.0-r1", left)
        self.assertNotIn("toolchain-", self.calls())
        self.assertIn("release delete nightly-20261001 --repo o/r --cleanup-tag --yes", self.calls())

    def test_check(self):
        for args, code in ((("nightly", VERSION, COMMIT), 0), (("stable", "v1.2.3", COMMIT), 0),
                           (("stable", "v1.2", COMMIT), 2), (("stable", VERSION, COMMIT), 2),
                           (("nightly", "nightly-2026111", COMMIT), 2), (("nightly", VERSION, "abc1234"), 2),
                           (("beta", "v1.2.3", COMMIT), 2)):
            with self.subTest(args=args):
                self.assertEqual(self.run_script("check", *args).returncode, code)


if __name__ == "__main__":
    unittest.main()
