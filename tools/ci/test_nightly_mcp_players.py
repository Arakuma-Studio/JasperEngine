#!/usr/bin/env python3
"""Tests of tools/ci/nightly-mcp-players.sh (python3 -I tools/ci/test_nightly_mcp_players.py), against the stand-in
gh of test_nightly_smoke_players.py: a run's Linux player archive is fetched once its artifact is there, waited
for while its job runs, given up when that job ended without it or the wait ran out; a published release's only
at the hashes of its SHA256SUMS; status.json says what came and why not, whatever happened. And the nightly's
wiring: the shards fetch the release decide names without waiting for the release job, and their editor is
stamped with that release's version.
"""

from __future__ import annotations

import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
sys.path.insert(0, str(HERE))
from test_nightly_smoke_players import FAKE_GH, job  # noqa: E402

VERSION = "nightly-20261129"
GLCORE = "linux-x64-glcore-release"
# state/jobs/<run>: the run's "<name>\t<status>\t<conclusion>" lines (gh api .../jobs --jq ...)
JOBS_GH = FAKE_GH.replace('case "$1 $2" in\n', 'case "$1 $2" in\n'
                          '"api repos/o/r/actions/runs/"*/jobs)\n'
                          '    run="${2#repos/o/r/actions/runs/}"; cat "$S/jobs/${run%/jobs}" 2>/dev/null; true ;;\n', 1)


def archive(player_id: str) -> str:
    return f"jasperengine-player-{player_id}-{VERSION}.zip"


class NightlyMcpPlayersTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="nightly-mcp-players-test-"))
        self.repo = self.tmp / "repo"
        (self.repo / "tools/ci").mkdir(parents=True)
        for script in ("nightly-mcp-players.sh", "retry.sh"):
            shutil.copy2(HERE / script, self.repo / "tools/ci" / script)
        (self.tmp / "bin").mkdir()
        gh = self.tmp / "bin" / "gh"
        gh.write_text(JOBS_GH)
        gh.chmod(0o755)
        self.state = self.tmp / "state"
        for d in ("artifacts", "jobs"):
            (self.state / d).mkdir(parents=True)
        (self.state / "releases.txt").write_text("")
        self.out = self.tmp / "players"

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def run_script(self, *args: str, **env: str) -> subprocess.CompletedProcess:
        environ = dict(os.environ, PATH=f"{self.tmp / 'bin'}:{os.environ['PATH']}", FAKE_STATE=str(self.state),
                       GITHUB_REPOSITORY="o/r", RETRY_ATTEMPTS="1", MCP_PLAYERS_POLL="1", **env)
        environ.pop("GITHUB_ACTIONS", None)
        return subprocess.run(["bash", str(self.repo / "tools/ci/nightly-mcp-players.sh"), *args], capture_output=True,
                              text=True, env=environ, timeout=60)

    def status(self) -> dict:
        return json.loads((self.out / "status.json").read_text())

    def add_artifact(self, run: str, backend: str) -> None:
        folder = self.state / "artifacts" / run / f"player-archives-linux-{backend}"
        folder.mkdir(parents=True)
        for suffix in ("", "-core", "-lite2d"):
            (folder / archive(f"linux-x64-{backend}-release{suffix}")).write_text(backend + suffix)
        (folder / archive(f"linux-x64-{backend}-release").replace(".zip", "-symbols.zip")).write_text("symbols")

    def set_job(self, run: str, backend: str, status: str, conclusion: str = "") -> None:
        (self.state / "jobs" / run).write_text(f"Nightly release / Players (Linux {backend})\t{status}\t{conclusion}\n")

    def test_a_runs_archive_is_fetched_alone(self):
        self.add_artifact("42", "glcore")
        p = self.run_script("run", "42", VERSION, str(self.out))
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual((self.out / "pending").read_text().split(), [GLCORE])
        self.assertEqual(self.status(), {"version": VERSION, "from": "run 42", "archives": {GLCORE: f"archives/{archive(GLCORE)}"},
                                         "why": ""})
        # the full runtime only: no module variant, no symbols
        self.assertEqual(sorted(p.name for p in (self.out / "archives").iterdir()), [archive(GLCORE)])
        self.assertEqual((self.out / "archives" / archive(GLCORE)).read_text(), "glcore")
        self.assertFalse((self.out / "download").exists())

    def test_the_full_runtime_uploaded_alone_is_taken_while_the_job_still_builds(self):
        # (nightly 46746928762: the whole artifact came at the job's end, 57 min into the shards)
        folder = self.state / "artifacts" / "42" / "player-full-release-linux-glcore"
        folder.mkdir(parents=True)
        (folder / archive(GLCORE)).write_text("glcore early")
        self.set_job("42", "glcore", "in_progress")
        p = self.run_script("run", "42", VERSION, str(self.out), MCP_PLAYERS_WAIT_MINUTES="0")
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(self.status()["archives"], {GLCORE: f"archives/{archive(GLCORE)}"}, self.status()["why"])
        self.assertEqual((self.out / "archives" / archive(GLCORE)).read_text(), "glcore early")
        self.assertNotIn("-n player-archives-linux-glcore", (self.state / "calls.log").read_text())

    def test_a_runs_archive_is_waited_for_while_its_job_runs(self):
        self.set_job("42", "glcore", "in_progress")
        later = threading.Timer(2.5, self.add_artifact, args=("42", "glcore"))
        later.start()
        t0 = time.monotonic()
        try:
            p = self.run_script("run", "42", VERSION, str(self.out))
        finally:
            later.join()
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertGreaterEqual(time.monotonic() - t0, 2.5)
        self.assertEqual(list(self.status()["archives"]), [GLCORE])

    def test_a_job_that_ended_without_it_or_the_wait_running_out_gives_none(self):
        self.set_job("42", "glcore", "completed", "failure")
        p = self.run_script("run", "42", VERSION, str(self.out))
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(self.status()["archives"], {})
        self.assertIn("Players (Linux glcore) job ended without player-archives-linux-glcore", self.status()["why"])
        self.set_job("42", "glcore", "queued")
        p = self.run_script("run", "42", VERSION, str(self.out), MCP_PLAYERS_WAIT_MINUTES="0")
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(self.status()["archives"], {})
        self.assertIn(f"not in run 42 after 0 min: {GLCORE}", self.status()["why"])

    def test_several_ids_each_from_its_backends_artifact_downloaded_once(self):
        self.add_artifact("42", "glcore")
        self.set_job("42", "vulkan", "completed", "failure")
        p = self.run_script("run", "42", VERSION, str(self.out), GLCORE, "linux-x64-glcore-development", "linux-x64-vulkan-release")
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(list(self.status()["archives"]), [GLCORE])
        self.assertIn("linux-x64-vulkan-release", self.status()["why"])
        self.assertIn(f"linux-x64-glcore-development: no {archive('linux-x64-glcore-development')}", self.status()["why"])
        calls = (self.state / "calls.log").read_text()
        self.assertEqual(calls.count("run download 42 --repo o/r -n player-archives-linux-glcore"), 1, calls)

    def publish(self, tamper: bool = False) -> None:
        assets = self.state / "releases" / VERSION
        assets.mkdir(parents=True)
        files = {archive(GLCORE): b"glcore", archive(GLCORE + "-core"): b"core", archive("linux-x64-vulkan-release"): b"vulkan"}
        (assets / "SHA256SUMS").write_text("".join(f"{hashlib.sha256(d).hexdigest()}  {n}\n" for n, d in sorted(files.items())))
        for name, data in files.items():
            (assets / name).write_bytes(data + (b"!" if tamper else b""))

    def test_a_published_archive_is_fetched_against_its_sums(self):
        self.publish()
        p = self.run_script("published", VERSION, str(self.out))
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(self.status()["archives"], {GLCORE: f"archives/{archive(GLCORE)}"})
        self.assertEqual(self.status()["from"], "published")

    def test_a_published_archive_off_its_sum_is_not_taken(self):
        self.publish(tamper=True)
        p = self.run_script("published", VERSION, str(self.out))
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(self.status()["archives"], {})
        self.assertIn("do not match its SHA256SUMS", self.status()["why"])
        self.assertFalse(list((self.out / "archives").iterdir()))

    def test_a_missing_release_gives_none(self):
        p = self.run_script("published", VERSION, str(self.out))
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(self.status()["archives"], {})
        self.assertIn(f"the release {VERSION} did not download", self.status()["why"])

    def test_bad_arguments(self):
        for args in (("run", "x", VERSION, str(self.out)), ("run", "42", VERSION), ("published", VERSION, str(self.out), "web-wasm32"),
                     ("published", "bad version", str(self.out)), ("nothing", VERSION, str(self.out))):
            self.assertEqual(self.run_script(*args).returncode, 2, args)


class ShardExitTest(unittest.TestCase):
    """mcp_shard.sh with MCP_RELEASE_PLAYERS exits with its gate's verdict whether the fetcher has ended or still runs
    (nightly 46746928762: 8 shards that passed their gate failed, the trap's kill of the ended fetcher exiting 1)."""

    def setUp(self):
        self.repo = Path(tempfile.mkdtemp(prefix="mcp-shard-exit-test-"))
        (self.repo / "tools/ci").mkdir(parents=True)
        shutil.copy2(HERE / "mcp_shard.sh", self.repo / "tools/ci/mcp_shard.sh")
        stubs = {"tools/build.sh": "#!/bin/bash\nexit 0\n",
                 "tools/ci/mcp_gate.py": "import sys\nsys.exit(0)\n",
                 "tools/ci/nightly-mcp-players.sh": '#!/bin/bash\nexec sleep "$MCP_STUB_FETCH_SECONDS"\n',
                 "build/linux/editor-install/bin/jasperengine-editor": "#!/bin/bash\n",
                 "plan/mcp-plan/plan-1.json": "{}\n"}
        for name, text in stubs.items():
            (self.repo / name).parent.mkdir(parents=True, exist_ok=True)
            (self.repo / name).write_text(text)
            (self.repo / name).chmod(0o755)

    def tearDown(self):
        shutil.rmtree(self.repo, ignore_errors=True)

    def shard(self, fetch_seconds: str) -> subprocess.CompletedProcess:
        environ = dict(os.environ, MCP_RELEASE_PLAYERS=f"run 42 {VERSION}", MCP_STUB_FETCH_SECONDS=fetch_seconds)
        return subprocess.run(["bash", str(self.repo / "tools/ci/mcp_shard.sh"), "1", "plan"], capture_output=True, text=True,
                              env=environ, timeout=60)

    def test_a_passed_shard_passes_after_the_fetcher_ended(self):
        p = self.shard("0")
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)

    def test_a_passed_shard_passes_and_stops_a_fetcher_still_waiting(self):
        t0 = time.monotonic()
        p = self.shard("30")
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertLess(time.monotonic() - t0, 20)


class NightlyWiringTest(unittest.TestCase):
    """The shards take the players of the release decide names, without waiting for the release job."""

    nightly = (ROOT / ".github/workflows/nightly.yml").read_text()

    def test_decide_names_the_release_of_this_commit(self):
        decide = job(self.nightly, "decide")
        self.assertIn('echo "players=run $GITHUB_RUN_ID $version"; echo "players_version=$version"', decide)
        self.assertIn('echo "players=published $newest"; echo "players_version=$newest"', decide)
        # (the published one only when main is still its commit)
        self.assertLess(decide.index('if [[ "$commit" == "$GITHUB_SHA" ]]'), decide.index("players=published"))

    def test_the_shards_editor_is_stamped_with_it(self):
        editor = job(self.nightly, "mcp-editor")
        self.assertIn("needs: [runners, decide]", editor)
        self.assertIn("JASPERENGINE_VERSION: ${{ needs.decide.outputs.players_version }}", editor)
        # it runs when decide was skipped (a dispatch off main): unstamped, the shards build their runtimes
        self.assertIn("!cancelled()", editor)

    def test_the_shards_fetch_it_and_do_not_wait_for_the_release(self):
        mcp = job(self.nightly, "mcp")
        self.assertIn("needs: [plan, mcp-editor, decide]", mcp)
        self.assertNotIn("release", mcp.split("needs:")[1].split("\n")[0])
        self.assertIn("MCP_RELEASE_PLAYERS: ${{ needs.decide.outputs.players }}", mcp)
        self.assertIn("actions: read", mcp)
        self.assertIn("GH_TOKEN: ${{ github.token }}", mcp)
        shard = (ROOT / "tools/ci/mcp_shard.sh").read_text()
        self.assertIn('tools/ci/nightly-mcp-players.sh "${players_from[@]}" "$JASPER_MCP_RELEASE_PLAYERS" &', shard)

    def test_what_it_waits_for_is_what_the_release_builds(self):
        release = (ROOT / ".github/workflows/build-release.yml").read_text()
        players = job(release, "players-linux")
        self.assertIn("name: player-archives-linux-${{ matrix.backend }}", players)
        self.assertIn("name: Players (Linux ${{ matrix.backend }})", players)
        # the player archives; the engine library archives of the same folder (S102 R1) go in an artifact of their own
        upload = players.split("name: player-archives-linux-${{ matrix.backend }}")[1]
        self.assertIn("build/players/archives/*.zip", upload)
        # the full release runtime is built and uploaded alone before the job's other runtimes
        early = "name: player-full-release-linux-${{ matrix.backend }}\n"
        self.assertIn(early + "          path: build/players/archives/jasperengine-player-linux-x64-${{ matrix.backend }}-release-"
                      "${{ inputs.version }}.zip\n", players)
        first = players.index("name: Build the full release runtime")
        self.assertIn("PLAYER_FLAVOURS=release PLAYER_VARIANTS=full ", players[first:players.index(early)])
        self.assertLess(players.index(early), players.index("name: Build the other runtimes"))
        # (not a player-archives-* artifact: the release's hashes and assets take those, and would take it twice)
        self.assertFalse(early.split(": ")[1].startswith("player-archives-"))
        # (the caller's job name prefixes the reusable workflow's: "Nightly release / Players (Linux glcore)")
        self.assertIn("\n  release:\n    name: Nightly release\n", self.nightly)


if __name__ == "__main__":
    unittest.main()
