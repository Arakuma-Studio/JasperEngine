"""S27 Recorder for agents (docs/specs/S27-editor-tools.md AC21-AC26; jasper://docs/editor-tools).

A 2D scene of 640x360 points (canvas = output size) with a red square moved by a script at 60
points per game second. record_game:
- png 90 frames at 30 fps: exactly 90 PNGs of 640x360, the sidecar says 90, and the square in
  frame k sits k x 60/30 points from frame 0 (frame k is game time k/30);
- the same recording twice gives identical bytes (fixed timestep);
- Frame Interval [30, 59]: 30 frames named frame_0030..frame_0059, and Exit Play Mode stops Play;
- the encoder, constant quality and chroma asked for are the movie's, or the call fails (#1470);
- mp4 through FFmpeg (when the host has one with an H.264 encoder): ffprobe says h264, 90 frames,
  30 fps, 640x360, BT.709; mov is ProRes 422 HQ (yuv422p10le); with audio an AAC stream of 3 s;
- without FFmpeg (JASPER_FFMPEG=/nonexistent) a movie fails pointing at Preferences, png works;
- throughput: 1080p30 PNG keeps >= 10 recorded frames per wall second (perf_slack applies) and the
  queue never holds more than 8 frames;
- the editor_tools group is not listed until tool_groups enables it;
- S99 AC4: an estimate at submit (a corrupt job history tolerated), a report on completion, the
  next estimate from the history, the clamps it took as fallbacks;
- a movie whose name exists is named "<name> (2)" with a fallback and a `next` saying so, and
  overwrite replaces it (#84);
- a Lua file saved during a blocking take reloads in it, with no other call to pick it up (#85);
- every Play state a take starts in (auto_pause, running, paused, after a step, resumed, the same batch, a start frame):
  the frames asked for, the game clock drawn by the scene one step a frame (frozen and said when paused) (#86);
- get_job's progress counts the frames, and MCP calls during a take change no frame (#87);
- a take Play ends early (a script error) fails naming the error; an error that leaves Play running is named in
  the text and `next` (#88);
- exr: linear half-float frames of the scene without its post-processing, highlights above 1 kept, the
  size and count of a PNG take, what they leave out named; a fixed resolution is refused (#1468);
- shadows_debug_view shadow_factor records a grey shadow mask and leaves the scene's own view (#79).
"""

import array
import json
import math
import shutil
import struct
import subprocess
import zlib
from functools import cache
from pathlib import Path

import harness
import pngdiff
import ui_input
from audio_refs import capture_sessions, read_float_wav, write_tone
from harness import Editor

CI = True
EDITOR = {"create": True, "name": "Recorder"}
TIMEOUT = 1800

SPEED = 60
MOVER = """---@class Mover : ScriptInstance
local Mover = { properties = {} }

function Mover:init()
    self.go = GameObject(self.scene, self.entity)
    self.time = 0
    RegisterEngineEvent(self, "onUpdate")
end

function Mover:onUpdate()
    -- the game time since this Play started (fixed 1/fps steps while recording)
    self.go.position = Vector3(SPEED_START + self.time * SPEED, 180, 0)
    self.time = self.time + Engine.deltatime
end

return Mover
"""

S: dict = {}


async def setup(ed: Editor) -> dict:
    if S.get("ed") is ed:
        return S
    S.clear()
    S["ed"] = ed
    await ed.call("set_project_settings", values={"graphics.canvas_width": 640, "graphics.canvas_height": 360,
                                                   "graphics.scaling_mode": "letterbox"})
    made = await ed.call("create_scene", name="Rec", type="2D", path="scenes/Rec")
    S["scene"] = made["scene"]["id"]
    # a 2D scene draws its sprites through a camera of its own (no-camera spec)
    await ed.call("create_entity", scene=S["scene"], type="camera", name="Main Camera")
    square = (await ed.call("create_entity", scene=S["scene"], type="sprite", name="Square", position=[0, 180, 0],
                            values={"sprite": {"width": 32, "height": 32},
                                    "mesh": {"submeshes[0].material.baseColorFactor": [1, 0, 0, 1]}}))["entity_id"]
    await ed.call("create_script", kind="lua", name="Mover", content=MOVER.replace("SPEED_START", "0").replace("SPEED", str(SPEED)), scene=S["scene"], entity=square)
    await ed.call("save_scene", scene=S["scene"])
    return S


async def script_scene(ed: Editor, name: str, script: str) -> tuple[int, str]:
    """A 2D scene of a red square running `script` (class `name`): its id and the script's path"""
    made = await ed.call("create_scene", name=name, type="2D", path=f"scenes/{name}")
    scene = made["scene"]["id"]
    await ed.call("create_entity", scene=scene, type="camera", name="Main Camera")
    square = (await ed.call("create_entity", scene=scene, type="sprite", name="Square", position=[320, 180, 0],
                            values={"sprite": {"width": 32, "height": 32},
                                    "mesh": {"submeshes[0].material.baseColorFactor": [1, 0, 0, 1]}}))["entity_id"]
    made = await ed.call("create_script", kind="lua", name=name, content=script, scene=scene, entity=square)
    await ed.call("save_scene", scene=scene)
    return scene, made["path"]


async def back_to(ed: Editor, scene: int) -> None:
    state = await ed.call("get_play_state")
    if state.get("state") not in (None, "stopped"):
        await ed.call("play", action="stop", auto_pause=False, fixed_fps=0)
    await ed.call("select_scene", scene=scene)


async def record(ed: Editor, **args) -> dict:
    args.setdefault("timeout_seconds", 900)
    r = await ed.call("record_game", **args)
    state = await ed.call("get_play_state")
    if state.get("state") not in (None, "stopped"):
        await ed.call("play", action="stop")
    return r


def red_centre(png: bytes) -> tuple[float, int, int]:
    width, height, rgba = pngdiff.decode(png)
    xs = []
    for y in range(height):
        row = y * width * 4
        for x in range(width):
            i = row + x * 4
            if rgba[i] > 200 and rgba[i + 1] < 60 and rgba[i + 2] < 60:
                xs.append(x)
    return (sum(xs) / len(xs) if xs else -1.0), width, height


def read_exr(data: bytes) -> tuple[int, int, dict]:
    """A ZIP scanline EXR of half channels, as the Recorder writes: width, height, {channel: rows of floats}"""
    assert struct.unpack_from("<II", data) == (20000630, 2), "an EXR, version 2, one scanline part"
    at, attributes = 8, {}
    while data[at]:
        name_end = data.index(0, at)
        type_end = data.index(0, name_end + 1)
        size, = struct.unpack_from("<i", data, type_end + 1)
        attributes[data[at:name_end].decode()] = data[type_end + 5:type_end + 5 + size]
        at = type_end + 5 + size
    at += 1
    assert attributes["compression"][0] == 3, "ZIP"
    x0, y0, x1, y1 = struct.unpack("<4i", attributes["dataWindow"])
    width, height = x1 - x0 + 1, y1 - y0 + 1
    names, rest = [], attributes["channels"]
    while rest[0]:
        end = rest.index(0)
        assert struct.unpack_from("<i", rest, end + 1)[0] == 1, "half"
        names.append(rest[:end].decode())
        rest = rest[end + 17:]
    channels: dict = {name: [None] * height for name in names}
    line = width * 2 * len(names)
    for offset in struct.unpack_from(f"<{(height + 15) // 16}Q", data, at):
        y, size = struct.unpack_from("<ii", data, offset)
        rows = min(16, y1 - y + 1)
        block = data[offset + 8:offset + 8 + size]
        if size < line * rows:
            coded = bytearray(zlib.decompress(block))
            for i in range(1, len(coded)):
                coded[i] = (coded[i - 1] + coded[i] - 128) & 255
            half = (len(coded) + 1) // 2
            raw = bytearray(len(coded))
            raw[0::2], raw[1::2] = coded[:half], coded[half:]
            block = bytes(raw)
        for r in range(rows):
            for c, name in enumerate(names):
                channels[name][y - y0 + r] = struct.unpack_from(f"<{width}e", block, r * line + c * width * 2)
    return width, height, channels


async def test_tool_group(ed: Editor):
    listed = {t.name for t in await ed.tools(groups=None)}
    ed.check("record_game" not in listed, "editor_tools is not listed by default")
    ed.check("list_project_templates" in listed and "import_project" in listed, "the hub tools are core")
    await ed.call("tool_groups", enable=["editor_tools"])
    listed = {t.name for t in await ed.tools(groups=None)}
    for name in ("record_game", "sample_view_color", "edit_swatches", "list_curve_presets", "evaluate_curve"):
        ed.check(name in listed, f"{name} listed once enabled")


async def test_png_sequence(ed: Editor):
    await setup(ed)
    out = ed.scratch.root / "rec-png"
    r = await record(ed, frames=90, fps=30, format="png", width=640, height=360, output=str(out))
    ed.check_eq(r["frames"], 90, f"{json.dumps(r)[:600]}")
    files = sorted(out.rglob("*.png"))
    ed.check_eq(len(files), 90, "90 PNGs")
    ed.check_eq(len(r["files"]), 90)
    ed.check_eq(files[0].name, "frame_0000.png")
    ed.check_eq(files[-1].name, "frame_0089.png")
    sidecar = json.loads(Path(r["sidecar"]).read_text())
    ed.check_eq((sidecar["frames"], sidecar["fps"], sidecar["width"], sidecar["height"]), (90, 30, 640, 360))
    ed.check(sidecar["maxQueued"] <= 8, f"the queue held at most 8: {sidecar}")
    centres = {}
    for k in (0, 15, 45, 89):
        c, w, h = red_centre(files[k].read_bytes())
        ed.check((w, h) == (640, 360), f"frame {k} is 640x360: {w}x{h}")
        ed.check(c >= 0, f"frame {k} shows the square")
        centres[k] = c
    for k in (15, 45, 89):
        expected = k * SPEED / 30
        ed.check(abs((centres[k] - centres[0]) - expected) <= 1.5,
                 f"frame {k} is game time {k}/30: the square moved {centres[k] - centres[0]:.2f}, expected {expected:.2f}")
    S["first"] = [f.read_bytes() for f in files]


async def test_deterministic(ed: Editor):
    await setup(ed)
    if "first" not in S:
        await test_png_sequence(ed)
    out = ed.scratch.root / "rec-png-again"
    r = await record(ed, frames=90, fps=30, format="png", width=640, height=360, output=str(out))
    files = sorted(out.rglob("*.png"))
    ed.check_eq(len(files), 90, f"{r}")
    same = sum(1 for a, b in zip(S["first"], (f.read_bytes() for f in files)) if a == b)
    ed.check_eq(same, 90, "two recordings at a fixed fps are byte-identical")


async def finished_job(ed: Editor, job_id: str) -> dict:
    for _ in range(600):
        state = await ed.call("get_job", job_id=job_id)
        if state.get("status") not in ("running", "pending"):
            break
        # exit_play can stop game frames before the next status receipt.
        await ui_input.frames(ed, 4)
    play = await ed.call("get_play_state")
    if play.get("state") not in (None, "stopped"):
        await ed.call("play", action="stop")
    return state


async def test_estimate_and_report(ed: Editor):
    """S99 R13-R16 (AC4): record_game estimates at submit and reports on completion. A corrupt
    job history is tolerated (the cost model), the completion replaces it with a good one, and the
    next recording of the format is estimated from it; the clamps it took are its fallbacks."""
    await setup(ed)
    history = ed.project / ".jasperengine" / "user" / "job-history.json"
    history.parent.mkdir(parents=True, exist_ok=True)
    history.write_bytes(b"\x01 not json {")
    started = await ed.call("record_game", frames=6, fps=30, format="png", width=320, height=180,
                            output=str(ed.scratch.root / "rec-estimate"), wait=False)
    estimate = started.get("estimate")
    ed.check(isinstance(estimate, dict), f"an estimate at submit: {json.dumps(started)[:600]}")
    ed.check_eq((estimate["basis"], estimate["confidence"]), ("model", "low"), f"a corrupt history: the model alone: {estimate}")
    ed.check(estimate["seconds"] > 0 and estimate["bytes"] > 0, f"seconds and bytes: {estimate}")
    ed.check(started["status"] == "succeeded" or started.get("remaining_seconds", -1) >= 0, f"the time left while it runs: {started}")
    state = await finished_job(ed, started["job_id"])
    ed.check_eq(state["status"], "succeeded", f"{json.dumps(state)[:800]}")
    report = state["result"].get("report")
    ed.check(isinstance(report, dict), f"a report on completion: {json.dumps(state['result'])[:800]}")
    ed.check(report["seconds"] > 0, f"the time measured: {report}")
    ed.check_eq(report["estimated_seconds"], estimate["seconds"], "against the estimate given at submit")
    # (each rounded: seconds to 0.1, the ratio to 0.01)
    ed.check(abs(report["ratio"] * report["estimated_seconds"] - report["seconds"]) <= 0.06 + 0.005 * report["estimated_seconds"], f"ratio: {report}")
    ed.check_eq(report["fallbacks"], [], "nothing was downgraded")
    stored = json.loads(history.read_text())
    ed.check_eq(len(stored["kinds"]["record_game:png"]), 1, f"the completion replaced the corrupt history: {stored}")

    # fps and width past the Recorder's limits: clamped, and listed as fallbacks
    started = await ed.call("record_game", frames=4, fps=5000, format="png", width=8, height=180,
                            output=str(ed.scratch.root / "rec-clamped"), wait=False)
    ed.check_eq(started["estimate"]["basis"], "history", f"estimated from the last recording: {started['estimate']}")
    state = await finished_job(ed, started["job_id"])
    ed.check_eq(state["status"], "succeeded", f"{json.dumps(state)[:800]}")
    fallbacks = {f["step"]: f for f in state["result"]["report"]["fallbacks"]}
    ed.check_eq((fallbacks.get("frame_rate", {}).get("from"), fallbacks.get("frame_rate", {}).get("to")), ("5000", "3840"), f"{fallbacks}")
    ed.check_eq((fallbacks.get("resolution", {}).get("from"), fallbacks.get("resolution", {}).get("to")), ("8x180", "16x180"), f"{fallbacks}")
    ed.check_eq((state["result"]["fps"], state["result"]["width"]), (3840, 16), "what was recorded is what the fallbacks say")
    # samples and shutter the same (their schema limits are not enforced on a call)
    started = await ed.call("record_game", frames=1, fps=30, samples=300, shutter=3, format="png", width=64, height=36,
                            output=str(ed.scratch.root / "rec-clamped-samples"), wait=False)
    state = await finished_job(ed, started["job_id"])
    ed.check_eq(state["status"], "succeeded", f"{json.dumps(state)[:800]}")
    fallbacks = {f["step"]: (f["from"], f["to"]) for f in state["result"]["report"]["fallbacks"]}
    ed.check_eq((fallbacks.get("samples"), fallbacks.get("shutter")), (("300", "256"), ("3", "1")), f"{fallbacks}")
    ed.check_eq((state["result"]["samples"], state["result"]["shutter"]), (256, 1), "what was averaged is what the fallbacks say")


async def test_frame_interval(ed: Editor):
    await setup(ed)
    out = ed.scratch.root / "rec-interval"
    try:
        r = await ed.call("record_game", frames=30, start_frame=30, fps=30, format="png", width=640, height=360,
                          output=str(out), exit_play=True, timeout_seconds=900)
        names = sorted(f.name for f in out.rglob("*.png"))
        ed.check_eq(len(names), 30, f"{r}")
        ed.check_eq((names[0], names[-1]), ("frame_0030.png", "frame_0059.png"))
        ed.check_eq(r["startFrame"], 30)
        state = await ed.call("get_play_state")
        ed.check_eq(state["state"], "stopped", f"Exit Play Mode stopped Play: {state}")
    finally:
        state = await ed.call("get_play_state")
        if state["state"] != "stopped":
            await ed.call("play", action="stop")


def ffprobe(path: Path) -> dict:
    out = subprocess.run(["ffprobe", "-v", "error", "-show_streams", "-count_frames", "-of", "json", str(path)],
                         capture_output=True, text=True, timeout=120)
    return json.loads(out.stdout or "{}")


@cache
def has_h264() -> bool:
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg or not shutil.which("ffprobe"):
        return False
    encoders = subprocess.run([ffmpeg, "-hide_banner", "-encoders"], capture_output=True, text=True, timeout=60).stdout
    return any(name in encoders for name in ("libx264", "h264_nvenc", "h264_qsv", "h264_amf", "libopenh264"))


async def test_mp4(ed: Editor):
    if not has_h264():
        harness.skip("no ffmpeg/ffprobe with an H.264 encoder on this host")
    await setup(ed)
    movie = ed.scratch.root / "rec.mp4"
    r = await record(ed, frames=90, fps=30, format="mp4", width=640, height=360, output=str(movie))
    ed.check(movie.is_file() and r["movie"].endswith("rec.mp4"), f"{r}")
    streams = ffprobe(movie)["streams"]
    video = [s for s in streams if s["codec_type"] == "video"][0]
    ed.check_eq(video["codec_name"], "h264")
    ed.check_eq((video["width"], video["height"]), (640, 360))
    ed.check_eq(int(video["nb_read_frames"]), 90)
    ed.check_eq(video["r_frame_rate"], "30/1")
    ed.check_eq(video.get("color_space"), "bt709", f"BT.709 tagged: {video}")
    ed.check(Path(str(movie) + ".recording.json").is_file(), "the sidecar")


@cache
def h264_encoders() -> list[str]:
    out = subprocess.run([shutil.which("ffmpeg"), "-hide_banner", "-encoders"], capture_output=True, text=True, timeout=60).stdout
    return [name for name in ("libx264", "h264_nvenc", "h264_qsv", "h264_amf") if f" {name} " in out]


def encodes(name: str) -> bool:
    """Whether the encoder works on this computer: FFmpeg lists h264_nvenc with no card in it"""
    return subprocess.run(["ffmpeg", "-v", "error", "-f", "rawvideo", "-pix_fmt", "rgba", "-s", "640x360", "-i", "pipe:0", "-c:v", name,
                           "-pix_fmt", "yuv420p", "-f", "null", "-"], input=bytes(640 * 360 * 4), capture_output=True, timeout=60).returncode == 0


async def test_mp4_encoder_choice(ed: Editor):
    """The encoder asked for records or the call fails naming the others, never another one (#1470)"""
    if not has_h264() or "libx264" not in h264_encoders():
        harness.skip("no ffmpeg/ffprobe with libx264 on this host")
    await setup(ed)
    movie = ed.scratch.root / "rec-444.mp4"
    r = await record(ed, frames=6, fps=30, format="mp4", width=640, height=360, output=str(movie), encoder="libx264", constant_quality=12, chroma="444")
    ed.check_eq(r["encoder"], "libx264")
    video = ffprobe(movie)["streams"][0]
    ed.check_eq((video["codec_name"], video["pix_fmt"], int(video["nb_read_frames"])), ("h264", "yuv444p", 6), f"4:4:4: {video}")
    # the CRF is x264's own note in the stream
    ed.check(b"crf=12.0" in movie.read_bytes(), "constant_quality is the encoder's CRF")
    small = {"frames": 6, "fps": 30, "width": 640, "height": 360}
    missing = ed.scratch.root / "missing.mp4"
    msg = await ed.call("record_game", **small, format="mp4", output=str(missing), encoder="h264_nothing", expect_error=True)
    ed.check("h264_nothing" in msg and "libx264" in msg, f"the error names those there are: {msg}")
    for name in [n for n in h264_encoders() if not encodes(n)]:
        msg = await ed.call("record_game", **small, format="mp4", output=str(missing), encoder=name, expect_error=True)
        ed.check(name in msg and "libx264" in msg, f"listed, but not working here: {msg}")
    ed.check(not missing.exists(), "nothing was recorded with another encoder")
    msg = await ed.call("record_game", **small, format="mov", encoder="libx264", expect_error=True)
    ed.check("mp4" in msg, f"a MOV is ProRes: {msg}")
    ed.check_eq((await ed.call("get_play_state"))["state"], "stopped", "a refused take does not enter Play")


async def test_mov(ed: Editor):
    if not has_h264():
        harness.skip("no ffmpeg/ffprobe with an H.264 encoder on this host")
    await setup(ed)
    movie = ed.scratch.root / "rec.mov"
    r = await record(ed, frames=30, fps=30, format="mov", width=640, height=360, output=str(movie))
    ed.check(movie.is_file(), f"{r}")
    video = [s for s in ffprobe(movie)["streams"] if s["codec_type"] == "video"][0]
    ed.check_eq((video["codec_name"], video["pix_fmt"], int(video["nb_read_frames"])), ("prores", "yuv422p10le", 30),
                f"ProRes 422 HQ: {video}")


async def test_mp4_audio(ed: Editor):
    if not has_h264():
        harness.skip("no ffmpeg/ffprobe with an H.264 encoder on this host")
    await setup(ed)
    movie = ed.scratch.root / "rec-audio.mp4"
    await record(ed, frames=90, fps=30, format="mp4", width=640, height=360, output=str(movie), audio=True)
    streams = ffprobe(movie)["streams"]
    audio = [s for s in streams if s["codec_type"] == "audio"]
    ed.check(audio and audio[0]["codec_name"] == "aac", f"an AAC stream: {streams}")
    duration = float(audio[0]["duration"])
    ed.check(abs(duration - 3.0) <= 1024 / 48000 + 1e-3, f"3 s of audio (one AAC frame of slack): {duration}")


async def test_movie_audio_matches_capture():
    """S35 AC6: one tap: a movie's PCM audio is the capture's master.wav, quantised the same way, frame
    for frame; the mixer's effect is in it (MOV: its audio is PCM, an MP4's AAC is lossy)."""
    if not has_h264():
        harness.skip("no ffmpeg/ffprobe with an H.264 encoder on this host")
    async with Editor(create=True, name="Recorder Capture") as ed:
        await ed.call("tool_groups", enable=["editor_tools"])
        await ed.call("audio_mixer", action="edit", ops=[{"op": "add_group", "name": "Music"}])
        await ed.call("audio_mixer", action="edit", ops=[{"op": "add_effect", "group": "Music", "type": "lowpass", "params": {"cutoff": 200}}])
        write_tone(ed.project / "sounds/tone.wav", seconds=2.0, frequency=4000.0, amplitude=0.5, rate=48000)
        await ed.call("sync_files")
        made = await ed.call("create_scene", name="Rec", type="2D", path="scenes/Rec")
        scene = made["scene"]["id"]
        await ed.call("create_entity", scene=scene, name="Source", type="audio_source")
        await ed.call("set_properties", scene=scene, entity="Source", values={"audiosource": {
            "filename": "sounds/tone.wav", "looping": True, "outputGroup": "Music", "state": "playing"}})
        await ed.call("save_scene", scene=scene)

        # 7 sub-frames a frame, 228.57 audio frames each, and the same game at 7 times the rate
        takes = []
        for name, args in (("sub", {"frames": 15, "fps": 30, "samples": 7}), ("single", {"frames": 105, "fps": 210})):
            movie = ed.scratch.root / f"rec-{name}.mov"
            await record(ed, format="mov", width=64, height=64, output=str(movie), audio=True, **args)
            pcm = movie.with_suffix(".pcm")
            subprocess.run(["ffmpeg", "-y", "-v", "error", "-i", str(movie), "-f", "s16le", "-acodec", "copy", str(pcm)], check=True)
            takes.append(array.array("h"))
            takes[-1].frombytes(pcm.read_bytes())
        ed.check_eq([len(take) // 2 for take in takes], [15 * 1600] * 2, "0.5 s of audio with sub-frames and without")
        ed.check(max(takes[0]) > 0, "the tone is in it")
        different = next((i for i in range(len(takes[0])) if takes[0][i] != takes[1][i]), -1)
        ed.check_eq(different, -1, "sub-frames sound as the game they are of: nothing lost or doubled between them")

        movie = ed.scratch.root / "rec-capture.mov"
        await ed.call("record_game", frames=60, fps=30, format="mov", width=64, height=64, output=str(movie), audio=True, timeout_seconds=900)
        if (await ed.call("get_play_state"))["state"] != "stopped":
            await ed.call("play", action="stop")
        pcm = ed.scratch.root / "rec-capture.pcm"
        subprocess.run(["ffmpeg", "-y", "-v", "error", "-i", str(movie), "-f", "s16le", "-acodec", "copy", str(pcm)], check=True)
        movie_audio = array.array("h")
        movie_audio.frombytes(pcm.read_bytes())
        ed.check_eq(len(movie_audio) // 2, 60 * 1600, "2 s of audio at 30 fps: 1600 frames a frame")

        session = capture_sessions(ed.project)[-1]
        _, channels, master = read_float_wav(session / "master.wav")
        ed.check_eq(channels, 2, "stereo")
        ed.check(len(master) >= len(movie_audio), f"the capture has them all: {len(master)} of {len(movie_audio)}")

        def quantised(x: float) -> int:
            scaled = max(-1.0, min(1.0, x)) * 32767.0
            return int(math.floor(scaled + 0.5)) if scaled >= 0 else int(math.ceil(scaled - 0.5))

        different = next((i for i, v in enumerate(movie_audio) if v != quantised(master[i])), -1)
        ed.check_eq(different, -1, "the movie's samples are the capture's")
        peak = max(abs(v) for v in movie_audio[len(movie_audio) // 2:]) / 32767.0
        ed.check(0.0 < peak < 0.05, f"the group's low-pass is in the movie: a 4 kHz tone reads {peak}")


async def test_no_ffmpeg():
    async with Editor(create=True, name="No FFmpeg", env={"JASPER_FFMPEG": "/nonexistent"}) as ed:
        await ed.call("tool_groups", enable=["editor_tools"])
        await ed.call("create_scene", name="Rec", type="2D", path="scenes/Rec")
        msg = await ed.call("record_game", frames=5, format="mp4", width=64, height=64, expect_error=True)
        ed.check("Preferences" in msg and "png" in msg, f"the movie fails with the hint: {msg}")
        out = ed.scratch.root / "png"
        r = await ed.call("record_game", frames=5, format="png", width=64, height=64, output=str(out), timeout_seconds=600)
        ed.check_eq(r["frames"], 5, "png needs no FFmpeg")


async def test_throughput(ed: Editor):
    await setup(ed)
    out = ed.scratch.root / "rec-1080"
    r = await record(ed, frames=60, fps=30, format="png", width=1920, height=1080, output=str(out))
    ed.check_eq(r["frames"], 60)
    fps = r["frames"] / max(r["wallSeconds"], 1e-6)
    ed.check(r["maxQueued"] <= 8, f"queue <= 8: {r['maxQueued']}")
    print(f"[recorder] 1080p PNG: {fps:.1f} recorded frames per wall second (max queued {r['maxQueued']})")
    # R37's budget is enforced on the benchmark run (harness.perf_slack), printed otherwise
    if harness.perf_slack() > 0:
        ed.check(fps * harness.perf_slack() >= 10, f"1080p PNG >= 10 frames per wall second: {fps:.1f}")
    if has_h264():
        movie = ed.scratch.root / "rec-1080.mp4"
        r = await record(ed, frames=60, fps=30, format="mp4", width=1920, height=1080, output=str(movie))
        fps = r["frames"] / max(r["wallSeconds"], 1e-6)
        print(f"[recorder] 1080p H.264: {fps:.1f} recorded frames per wall second (max queued {r['maxQueued']})")
        ed.check(r["frames"] == 60 and r["maxQueued"] <= 8, f"{r}")
        if harness.perf_slack() > 0:
            ed.check(fps * harness.perf_slack() >= 20, f"1080p H.264 >= 20 frames per wall second: {fps:.1f}")


# ---- the movie's name (#84)

async def test_movie_name_taken_and_overwrite(ed: Editor):
    if not has_h264():
        harness.skip("no ffmpeg/ffprobe with an H.264 encoder on this host")
    await setup(ed)
    movie = ed.scratch.root / "shot.mp4"
    first = await record(ed, frames=6, fps=30, format="mp4", width=64, height=64, output=str(movie))
    ed.check(first["movie"].endswith("/shot.mp4") and "next" not in first, f"a free name is taken as asked: {json.dumps(first)[:600]}")
    r = await ed.call_raw("record_game", {"frames": 9, "fps": 30, "format": "mp4", "width": 64, "height": 64, "output": str(movie),
                                          "timeout_seconds": 900}, timeout=1200)
    await back_to(ed, S["scene"])
    second = r.structured
    renamed = ed.scratch.root / "shot (2).mp4"
    ed.check(not r.is_error and second["movie"].endswith("/shot (2).mp4") and renamed.is_file(), f"{r.text[:600]}")
    ed.check("shot.mp4 existed" in r.text, f"the text says the name was taken: {r.text[:600]}")
    ed.check("overwrite" in second.get("next", ""), f"next names overwrite: {second.get('next')}")
    fallbacks = {f["step"]: f for f in second["report"]["fallbacks"]}
    ed.check(fallbacks.get("output", {}).get("to", "").endswith("shot (2).mp4"), f"the rename is a fallback: {fallbacks}")
    ed.check_eq(second["renamed_from"], str(movie).replace("\\", "/"), "the sidecar names what was asked for")
    ed.check_eq(int(ffprobe(movie)["streams"][0]["nb_read_frames"]), 6, "the first take is left as it was")

    third = await record(ed, frames=12, fps=30, format="mp4", width=64, height=64, output=str(movie), overwrite=True)
    ed.check(third["movie"].endswith("/shot.mp4") and "next" not in third and "renamed_from" not in third, f"{json.dumps(third)[:600]}")
    ed.check_eq(int(ffprobe(movie)["streams"][0]["nb_read_frames"]), 12, "overwrite replaced the movie")
    ed.check_eq(json.loads(Path(str(movie) + ".recording.json").read_text())["frames"], 12, "and its sidecar")
    ed.check(not (ed.scratch.root / "shot (3).mp4").exists(), "no other name was taken")
    ed.check_eq(sorted(p.name for p in ed.scratch.root.glob(".shot*")), [], "no temporary file stays")


# ---- a script saved during a take (#85)

RELOADED = """---@class ReloadTake : ScriptInstance
local ReloadTake = { properties = {} }

function ReloadTake:init()
    RegisterEngineEvent(self, "onUpdate")
end

function ReloadTake:onUpdate()
    BODY
end

return ReloadTake
"""


async def test_script_saved_during_a_take_reloads_in_it(ed: Editor):
    """No MCP call during the take: one would pick the save up itself (its auto-sync). The saved code
    errors, which ends Play: the take ends there, long before the frames asked for."""
    s = await setup(ed)
    try:
        await ed.call("set_script_settings", changes_while_playing="reload")
        _, path = await script_scene(ed, "ReloadTake", RELOADED.replace("BODY", "self.updates = (self.updates or 0) + 1"))
        out = ed.scratch.root / "rec-reload"
        saved = False

        async def change_script(progress, total, message):
            nonlocal saved
            if not saved and total and 0 < progress < total:
                target = ed.project / path
                temp = target.with_suffix(".tmp")
                temp.write_text(RELOADED.replace("BODY", 'error("saved during the take")'))
                temp.replace(target)
                saved = True

        # A progress notification marks a recorded frame without a second auto-syncing MCP call.
        r = await ed.call_raw("record_game", {"frames": 6000, "fps": 30, "format": "png", "width": 64, "height": 64,
                                              "output": str(out), "timeout_seconds": 1200}, progress=change_script, timeout=1500)
        ed.check(saved, "the running take reported a frame before it ended")
        ed.check(r.is_error and "saved during the take" in r.text,
                 f"the new code ran during the take (its error ended Play): {r.text[:600]}")
        ed.check(0 < r.structured.get("frames", 0) < 6000, f"the take ended early: {r.structured.get('frames')}")
    finally:
        await back_to(ed, s["scene"])


# ---- the Play states a take starts in (#86)

# A clock drawn by the scene: the square sits COUNTER_STEP points further right for each 1/30 s of game time
# (it wraps every COUNTER_PERIOD steps), so frame k of a take at 30 fps is told apart from k +- 1 by its pixels
COUNTER_STEP = 2
COUNTER_PERIOD = 280
COUNTER = """---@class GameClock : ScriptInstance
local GameClock = { properties = {} }

function GameClock:init()
    self.go = GameObject(self.scene, self.entity)
    self.time = 0
    RegisterEngineEvent(self, "onUpdate")
end

function GameClock:onUpdate()
    local steps = math.floor(self.time * 30 + 0.5) % PERIOD
    self.go.position = Vector3(20 + steps * STEP, 180, 0)
    self.time = self.time + Engine.deltatime
end

return GameClock
""".replace("PERIOD", str(COUNTER_PERIOD)).replace("STEP", str(COUNTER_STEP))


def clock_steps(ed: Editor, files: list, label: str) -> list:
    """Each frame's step of the drawn clock (the view is half the canvas: 1 px a step)"""
    steps = []
    for path in files:
        centre, _, _ = red_centre(Path(path).read_bytes())
        ed.check(centre >= 0, f"{label}: {Path(path).name} shows the clock")
        # (the 16 px square's centre sits on a half pixel: k + 0.5 px from its left edge's step, never a tie)
        steps.append(round(centre - (20 + 16) / 2 - 0.5))
    return steps


def check_frame_exact(ed: Editor, r: dict, frames: int, label: str, first: int = 0, frozen: bool = False) -> None:
    """N distinct files named from frame_<first>, in order, the clock one 1/30 s step further in each (or the same in
    each: a frozen game)"""
    names = [Path(p).name for p in r["files"]]
    ed.check_eq(names, [f"frame_{k:04d}.png" for k in range(first, first + frames)], f"{label}: the frames asked for, in order")
    steps = clock_steps(ed, r["files"], label)
    deltas = [(b - a) % COUNTER_PERIOD for a, b in zip(steps, steps[1:])]
    expected = 0 if frozen else 1
    wrong = [(k + 1, d) for k, d in enumerate(deltas) if d != expected]
    ed.check_eq(wrong, [], f"{label}: the game clock moves {expected} step(s) between recorded frames (frame, steps): {steps[:6]}...")


async def test_play_states_frame_exact(ed: Editor):
    """#86, every Play state a take can start in (exit_play false), as the issue drove them: auto_pause with a
    fixed_fps, running, paused (frozen, said), paused after a step, resumed, Play started in the same batch, a start
    frame, a movie; each take N distinct frames with the game clock one step a frame"""
    await setup(ed)
    scene, _ = await script_scene(ed, "GameClock", COUNTER)
    await ed.call("save_scene", scene=scene)
    n = 120   # the issue's frames:120
    args = {"frames": n, "fps": 30, "format": "png", "width": 320, "height": 180, "exit_play": False, "timeout_seconds": 300}

    async def take(label: str, **extra) -> dict:
        r = await ed.call("record_game", output=str(ed.scratch.root / f"rec-state-{label}"), **{**args, **extra})
        ed.check_eq(r["frames"], extra.get("frames", n), f"{label}: {json.dumps(r)[:400]}")
        return r

    async def stop() -> None:
        await ed.call("play", action="stop", auto_pause=False, fixed_fps=0)

    try:
        # 1. play {auto_pause, fixed_fps: 60}, as the issue, then a take
        await ed.call("play", action="start", scene=scene, auto_pause=True, fixed_fps=60)
        r = await take("auto-pause")
        check_frame_exact(ed, r, n, "auto_pause")
        ed.check((await ed.call("get_play_state"))["time"]["held"], "auto_pause holds the game again after the take")
        # ... and the frames after a wait advanced it
        await ed.call("wait", frames=7)
        check_frame_exact(ed, await take("auto-pause-after-wait", frames=30), 30, "auto_pause after wait")
        await stop()

        # 2. running (play start)
        await ed.call("play", action="start", scene=scene)
        await ed.call("wait", frames=5)
        r = await take("running")
        check_frame_exact(ed, r, n, "running")
        ed.check(not any("paused" in w for w in r["warnings"]), f"running: {r['warnings']}")
        # a start frame on a running Play: frames [10, 39]
        check_frame_exact(ed, await take("running-start-frame", frames=30, start_frame=10), 30, "running, start_frame 10", first=10)

        # 3. paused: the game frozen, its UI going on, and said
        await ed.call("play", action="pause")
        r = await take("paused", frames=30)
        check_frame_exact(ed, r, 30, "paused", frozen=True)
        ed.check(any("Play is paused" in w for w in r["warnings"]), f"paused: said: {r['warnings']}")
        ed.check("paused" in r.get("next", ""), f"paused: next says it: {r.get('next')}")

        # 4. paused after a step, still frozen
        await ed.call("play", action="step", frames=3)
        check_frame_exact(ed, await take("paused-after-step", frames=30), 30, "paused after step", frozen=True)

        # 5. resumed: running again, every frame a step
        await ed.call("play", action="resume")
        check_frame_exact(ed, await take("resumed", frames=30), 30, "resumed")
        await stop()

        # 6. Play started in the same batch as the take
        batch = await ed.call("batch", calls=[
            {"tool": "play", "arguments": {"action": "start", "scene": scene}},
            {"tool": "record_game", "arguments": {**args, "frames": 30, "output": str(ed.scratch.root / "rec-state-batch")}}], timeout=600)
        ed.check(batch["succeeded"] == 2, f"batch: {json.dumps(batch)[:600]}")
        check_frame_exact(ed, batch["results"][1]["structured"], 30, "Play started in the same batch")
        await stop()

        # 7. the take starts Play itself (the issue's workaround)
        check_frame_exact(ed, await take("starts-play", frames=30), 30, "record_game starts Play")
        await stop()
    finally:
        await back_to(ed, (await setup(ed))["scene"])


# ---- progress, and MCP calls during a take (#87)

async def test_progress_and_calls_during_a_take(ed: Editor):
    s = await setup(ed)
    args = {"frames": 90, "fps": 30, "format": "png", "width": 320, "height": 180}
    quiet = await record(ed, output=str(ed.scratch.root / "rec-quiet"), **args)
    started = await ed.call("record_game", output=str(ed.scratch.root / "rec-busy"), wait=False, **args)
    seen = []
    state = started
    for _ in range(20000):
        state = await ed.call("get_job", job_id=started["job_id"])
        if state["status"] not in ("running", "pending"):
            break
        if isinstance(state.get("progress"), (int, float)):
            seen.append((state["progress"], state.get("message", "")))
        # MCP traffic during the take (a failure once Play ended is fine)
        await ed.call_raw("eval_lua", {"code": "return Engine.deltatime"})
    await back_to(ed, s["scene"])
    ed.check_eq(state["status"], "succeeded", f"{json.dumps(state)[:600]}")
    ed.check(any(0.0 < p < 1.0 and " of 90 frames" in m for p, m in seen), f"get_job counts the frames while it records: {seen[:5]}")
    ed.check(all(a <= b for (a, _), (b, _) in zip(seen, seen[1:])), "and only goes up")
    busy = state["result"]
    ed.check_eq(busy["warnings"], [], "no game frame ran unrecorded")
    ed.check_eq([Path(p).name for p in busy["files"]], [Path(p).name for p in quiet["files"]], "the same frames")
    different = [k for k, (a, b) in enumerate(zip(quiet["files"], busy["files"])) if Path(a).read_bytes() != Path(b).read_bytes()]
    ed.check_eq(different, [], "MCP calls during a take change no frame")


# ---- Play ending early (#88)

CRASHER = """---@class NAME : ScriptInstance
local NAME = { properties = {} }

function NAME:init()
    self.frame = 0
    INIT
    RegisterEngineEvent(self, "onUpdate")
end

function NAME:onUpdate()
    self.frame = self.frame + 1
    if self.frame == AT then error("crashed on purpose at frame " .. self.frame) end
end

return NAME
"""


async def test_play_ending_early_fails(ed: Editor):
    s = await setup(ed)
    try:
        for name, init, at, message in (("CrashLater", "", 15, "crashed on purpose at frame 15"),
                                        ("CrashAtInit", 'error("init failed on purpose")', -1, "init failed on purpose")):
            await script_scene(ed, name, CRASHER.replace("NAME", name).replace("INIT", init).replace("AT", str(at)))
            out = ed.scratch.root / f"rec-{name}"
            r = await ed.call_raw("record_game", {"frames": 90, "fps": 30, "format": "png", "width": 64, "height": 64, "output": str(out),
                                                  "timeout_seconds": 600}, timeout=900)
            ed.check(message in r.text, f"{name}: the error is in the text: {r.text[:600]}")
            data = r.structured or {}
            frames = data.get("frames", -1)
            if at < 0:
                # an error in init leaves Play running: the take is whole, the error said in the text and next
                ed.check(not r.is_error and frames == 90 and message in data.get("next", ""), f"{name}: {r.text[:600]}")
                await back_to(ed, s["scene"])
                continue
            ed.check(r.is_error, f"{name}: a take Play ended early is not a success: {r.text[:600]}")
            ed.check(0 <= frames < 90, f"{name}: {frames} frames")
            if frames > 0:
                ed.check("of 90 frames" in r.text and data.get("play_ended") is True, f"{name}: {r.text[:600]}")
                ed.check_eq(len(data.get("files", [])), frames, f"{name}: what was recorded is kept")
            await back_to(ed, s["scene"])
    finally:
        await back_to(ed, s["scene"])


# ---- linear frames (#1468)

async def test_exr_sequence(ed: Editor):
    s = await setup(ed)
    made = await ed.call("create_scene", name="ExrRec", type="3D", path="scenes/ExrRec")
    scene = made["scene"]["id"]
    try:
        camera = (await ed.call("create_entity", scene=scene, type="camera", name="Camera", position=[0, 0, 6]))["entity_id"]
        await ed.call("set_main_camera", scene=scene, entity=camera)
        await ed.call("set_properties", scene=scene, entity=camera, values={"camera": {"useTarget": True, "target": [0, 0, 0]}})
        await ed.call("create_entity", scene=scene, type="cube", name="Lamp", position=[1.2, 0.8, 0], scale=[1.4, 1.4, 1.4], select=False,
                      values={"mesh": {"submeshes[0].material.baseColorFactor": [6, 1.5, 0.25, 1], "submeshes[0].material.lighting": "none"}})
        await ed.call("set_scene_settings", scene=scene, settings={"post_processing": {"tonemap": "aces", "exposure": -1.0, "fxaa_enabled": True}})
        await ed.call("save_scene", scene=scene)
        args = {"frames": 3, "fps": 30, "width": 160, "height": 90}
        png = await record(ed, format="png", output=str(ed.scratch.root / "rec-exr-png"), **args)
        exr = await record(ed, format="exr", output=str(ed.scratch.root / "rec-exr"), **args)
        ed.check_eq([Path(f).name for f in exr["files"]], ["frame_0000.exr", "frame_0001.exr", "frame_0002.exr"], f"{json.dumps(exr)[:600]}")
        ed.check_eq(exr["encoder"], "exr")
        ed.check(any("post-processing" in what for what in exr["left_out"]), f"says what the files leave out: {exr.get('left_out')}")
        width, height, channels = read_exr(Path(exr["files"][-1]).read_bytes())
        ed.check_eq((width, height, sorted(channels)), (160, 90, ["B", "G", "R"]))
        in_exr = {(x, y) for y in range(height) for x in range(width)
                  if all(abs(channels[c][y][x] - want) <= 0.01 * want for c, want in zip("RGB", (6, 1.5, 0.25)))}
        ed.check(200 < len(in_exr) < width * height // 2, f"the lamp's own linear colour, highlights and all: {len(in_exr)} pixels, "
                 f"the brightest {max(max(row) for row in channels['R'])}")
        # the same picture as the PNG's: the lamp, up and to the right, covers the same pixels
        cx, cy = (sum(at[axis] for at in in_exr) // len(in_exr) for axis in (0, 1))
        ed.check(cx > 85 and cy < 40, f"the lamp is up and to the right: {cx}, {cy}")
        w, h, rgba = pngdiff.decode(Path(png["files"][-1]).read_bytes())
        ed.check_eq((w, h), (width, height), "the size of the PNG take")
        graded = rgba[(cy * w + cx) * 4:(cy * w + cx) * 4 + 3]
        in_png = {(x, y) for y in range(h) for x in range(w) if max(abs(a - b) for a, b in zip(rgba[(y * w + x) * 4:(y * w + x) * 4 + 3], graded)) <= 8}
        differs = sorted(in_png ^ in_exr)
        ed.check(len(differs) <= w + h,
                 f"the lamp is where the PNG shows it: {len(in_png)} pixels there, {len(in_exr)} here, {len(differs)} differ: " +
                 str([(at, list(rgba[(at[1] * w + at[0]) * 4:(at[1] * w + at[0]) * 4 + 3]), [round(channels[c][at[1]][at[0]], 3) for c in "RGB"]) for at in differs[:4]]))
        # a take after it is a graded PNG again
        again = await record(ed, format="png", output=str(ed.scratch.root / "rec-exr-png2"), **args)
        ed.check_eq(Path(again["files"][-1]).read_bytes(), Path(png["files"][-1]).read_bytes(), "a PNG take after it is as before it")

        # refused before Play starts
        await ed.call("set_scene_settings", scene=scene, settings={"fixed_resolution_enabled": True, "fixed_resolution_width": 160, "fixed_resolution_height": 90})
        r = await ed.call_raw("record_game", {"format": "exr", "output": str(ed.scratch.root / "rec-exr-fixed"), **args})
        ed.check(r.is_error and "Fixed Resolution" in r.text and "PNG" in r.text, f"a fixed resolution is refused: {r.text[:400]}")
        state = await ed.call("get_play_state")
        ed.check(state.get("state") in (None, "stopped"), f"Play did not start: {state}")
        r = await ed.call_raw("record_game", {"format": "exr", "encoder": "libx264", **args})
        ed.check(r.is_error and "MP4" in r.text, f"an encoder is a movie's: {r.text[:300]}")
    finally:
        await back_to(ed, s["scene"])


# ---- sub-frames (#1469)

async def test_sub_frames_average(ed: Editor):
    s = await setup(ed)
    # (8 canvas pixels, 2 of the take, from one sub-frame to the next)
    await script_scene(ed, "Fast", MOVER.replace("Mover", "Fast").replace("SPEED_START", "100").replace("SPEED", "1920"))
    size = {"width": 160, "height": 90}
    # the sub-frames themselves: the same game at 8 times the rate
    plain = await record(ed, frames=24, fps=240, format="png", output=str(ed.scratch.root / "rec-sub-plain"), **size)
    blurred = await record(ed, frames=3, fps=30, samples=8, format="png", output=str(ed.scratch.root / "rec-sub"), **size)
    ed.check_eq((blurred["frames"], blurred["fps"], blurred["samples"], blurred["shutter"]), (3, 30, 8, 0.5), f"{json.dumps(blurred)[:600]}")
    ed.check_eq([Path(f).name for f in blurred["files"]], ["frame_0000.png", "frame_0001.png", "frame_0002.png"])
    singles = [pngdiff.decode(Path(f).read_bytes())[2] for f in plain["files"]]
    linear = [(v / 255) ** 2.2 for v in range(256)]
    for k, file in enumerate(blurred["files"]):
        average = pngdiff.decode(Path(file).read_bytes())[2]
        inside = singles[8 * k:8 * k + 4]
        wrong = partial = 0
        for i in range(0, len(average), 4):
            for c in range(3):
                values = [frame[i + c] for frame in inside]
                want = 255 * (sum(linear[v] for v in values) / 4) ** (1 / 2.2)
                wrong += abs(average[i + c] - want) > 1
                partial += len(set(values)) > 1
        ed.check(partial > 0, f"frame {k}: the square moves while the shutter is open")
        ed.check_eq(wrong, 0, f"frame {k} is the linear average of sub-frames {8 * k}-{8 * k + 3}")

    # half floats the same way
    plain = await record(ed, frames=2, fps=60, format="exr", output=str(ed.scratch.root / "rec-sub-exr-plain"), **size)
    blurred = await record(ed, frames=1, fps=30, samples=2, shutter=1, format="exr", output=str(ed.scratch.root / "rec-sub-exr"), **size)
    one, two = (read_exr(Path(f).read_bytes())[2] for f in plain["files"])
    average = read_exr(Path(blurred["files"][0]).read_bytes())[2]
    wrong = sum(abs(average[c][y][x] - (one[c][y][x] + two[c][y][x]) / 2) > 0.004 * max(1, average[c][y][x])
                for c in "RGB" for y in range(90) for x in range(160))
    ed.check_eq(wrong, 0, "an EXR of 2 sub-frames is their average")

    # Sub-Pixel Jitter: the edges of a picture that does not move are smoothed
    scene, _ = await script_scene(ed, "Still", "local Still = {}\nfunction Still:init()\n    GameObject(self.scene, self.entity).rotation = Quaternion(0, 0, 20)\nend\nreturn Still\n")
    try:
        args = {"frames": 1, "fps": 30, "format": "png", **size}
        hard = await record(ed, samples=16, output=str(ed.scratch.root / "rec-hard"), **args)
        soft = await record(ed, samples=16, jitter=True, output=str(ed.scratch.root / "rec-soft"), **args)
        # (a paused Play still draws every sub-frame)
        await ed.call("play", action="start", scene=scene)
        await ed.call("wait", frames=5)
        await ed.call("play", action="pause")
        paused = await record(ed, samples=16, jitter=True, output=str(ed.scratch.root / "rec-soft-paused"), **args)
        shades = [len({pixels[i:i + 3] for i in range(0, len(pixels), 4)}) for pixels in
                  (bytes(pngdiff.decode(Path(take["files"][0]).read_bytes())[2]) for take in (hard, soft, paused))]
        ed.check(min(shades[1:]) >= shades[0] + 5, f"the jittered edge has the shades between: {shades[0]} colours, then {shades[1:]}")
    finally:
        await back_to(ed, s["scene"])

    for args, said in (({"samples": 256, "fps": 3840}, "sub-frames"), ({"shutter": 0.5}, "samples"), ({"jitter": True}, "samples")):
        r = await ed.call_raw("record_game", {"frames": 1, "format": "png", "output": str(ed.scratch.root / "rec-refused"), **size, **args})
        ed.check(r.is_error and said in r.text, f"{args} is refused: {r.text[:300]}")


# ---- a shadow mask (#79)

async def test_shadow_factor_take(ed: Editor):
    s = await setup(ed)
    made = await ed.call("create_scene", name="ShadowRec", type="3D", path="scenes/ShadowRec")
    scene = made["scene"]["id"]
    try:
        found = harness.find_entities(await ed.call("find_entities", scene=scene, component="light"))
        sun = harness.entity_id_of(found[0])
        await ed.call("set_properties", scene=scene, entity=sun, values={"light": {"shadows": True, "direction": [-0.4, -0.8, -0.45]}})
        await ed.call("create_entity", scene=scene, type="plane", name="Ground", scale=[2, 1, 2], select=False)
        await ed.call("create_entity", scene=scene, type="cube", name="Box", position=[0, 1, 0], select=False)
        camera = (await ed.call("create_entity", scene=scene, type="camera", name="Camera"))["entity_id"]
        await ed.call("set_main_camera", scene=scene, entity=camera)
        await ed.call("set_transform", scene=scene, entity=camera, position=[0, 7, 9])
        await ed.call("set_properties", scene=scene, entity=camera, values={"camera": {"useTarget": True, "target": [0, 0, 0]}})
        await ed.call("save_scene", scene=scene)
        args = {"frames": 2, "fps": 30, "format": "png", "width": 160, "height": 90}
        plain = await record(ed, output=str(ed.scratch.root / "rec-lit"), **args)
        mask = await record(ed, output=str(ed.scratch.root / "rec-mask"), shadows_debug_view="shadow_factor", **args)
        w, h, lit = pngdiff.decode(Path(plain["files"][-1]).read_bytes())
        _, _, grey = pngdiff.decode(Path(mask["files"][-1]).read_bytes())
        changed = [i for i in range(0, w * h * 4, 4) if lit[i:i + 3] != grey[i:i + 3]]
        ed.check(len(changed) >= w * h // 5, f"the mask replaces the lit surfaces: {len(changed)} of {w * h} pixels")
        greys = [grey[i + 1] for i in changed if max(grey[i:i + 3]) - min(grey[i:i + 3]) <= 3]
        ed.check(len(greys) >= 0.95 * len(changed), f"the mask is grey: {len(greys)} of {len(changed)}")
        ed.check(min(greys) < 80 and max(greys) > 170, f"shadowed and lit: {min(greys)}..{max(greys)}")
        view = (await ed.call("get_scene_settings", scene=scene, names=["shadows_debug_view"]))["settings"]["shadows_debug_view"]
        ed.check_eq(view, "none", "the scene's own debug view is left as it was")
    finally:
        await back_to(ed, s["scene"])
