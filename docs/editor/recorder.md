# Recorder

**Window > General > Recorder** records the Game view to a PNG or EXR sequence or a movie at a fixed
frame rate, like Unity Recorder (docs/specs/S27-editor-tools.md R24-R31).

## Settings

- **Recorder**: Image Sequence or Movie. **Capture**: Game View.
- **Shadow Debug View**: None, or what the Scene view's shadow debug views show (Cascades,
  Shadow Factor, Texel Density, Cache) in place of the shading of lit surfaces, in the recording
  only: Shadow Factor is a grey mask of where the main light reaches. Not saved.
- **Output Resolution**: Match Game View, 480p, 720p, 1080p, 1440p, 2160p, or Custom (16-8192
  and at most the GPU's largest texture; movies round to even sizes).
- **Frame Rate**: 24, 25, 30, 50, 60 or Custom (1-240; to 3840 for an image sequence).
- **Sub-Frame Samples** (1-256, 1 is off), **Shutter** and **Sub-Pixel Jitter**: see
  [Sub-frames](#sub-frames).
- **Recording Mode**: Manual (until you stop), Single Frame, Frame Interval [first, last] or
  Time Interval [start, end) seconds. Frame 0 is the first game frame after Play starts.
- **Exit Play Mode** when the recording ends; **Record on Play** starts recording whenever Play
  starts.
- **Output Folder** (default `<project>/Recordings`, left out of version control and exports, and
  never assets: no `.meta` is written there; takes outside `Recordings/` are assets unless their
  folder is in Project Settings > Editor > Excluded Folders) and **File Name** with `<Scene>`,
  `<Take>`, `<Date>`, `<Time>`, `<Resolution>` and, for
  sequences, `<Frame>` (4 digits from the first recorded frame). Defaults: `<Scene>_<Take>` and
  `<Scene>_<Take>/frame_<Frame>`. A movie whose name is taken gets `<name> (2)` unless
  **Overwrite Existing** is on: then the finished movie replaces the old file (in one rename, so
  the name never holds half of either). A sequence writes its frames over the files of their names.
- **Take** goes up after each recording.
- Image sequences: **Format** PNG (the Game view as it looks) or EXR (Linear, 16-bit Float), for
  grading and compositing: see [EXR sequences](#exr-sequences).
- Movies: **Format** MP4 (H.264) or MOV (ProRes 422 HQ, when your FFmpeg has `prores_ks`),
  **Quality** Low/Medium/High (CRF 28/23/18 for libx264; a bitrate for hardware encoders),
  **Capture Audio**. An MP4 also has:
  - **Encoder**: Auto, or one your FFmpeg has: `h264_nvenc` encodes on an NVIDIA card and leaves the
    CPU to the game. FFmpeg lists encoders this computer may not have the hardware for, so one frame
    is encoded first: when that fails the recording does not start, and the message says why and names
    the others. It never records with another one.
  - **Constant Quality**: the encoder's CRF / CQ, 1 (best, largest) to 51, in place of Quality; 0 is
    off. libx264, h264_nvenc, h264_qsv and h264_amf take it.
  - **Chroma**: 4:2:0, or 4:4:4, which keeps the colour of thin lines and text (libx264 and
    h264_nvenc; many players and phones show only 4:2:0).

The settings are the project's (`.jasperengine/user/recorder.yaml`).

## Sub-frames

With **Sub-Frame Samples** N, the game runs N frames, each 1 / (Frame Rate x N) long, for every frame
written, and those drawn while the shutter is open are averaged in linear light: motion blur of
everything that moves, whatever moves it.

- **Shutter** is the part of the frame that is averaged, from its start: 0.5 (a film camera's 180
  degrees) with 16 samples averages the first 8. The others still run: the game needs their time.
- **Sub-Pixel Jitter** moves the main camera by a part of a pixel on each sample, always the same
  points: every edge is antialiased, those of textures and shadows too. Overlay UI, scenes over the main
  one and a Pixel Perfect Camera do not move.
- A take lasts about N times as long. A frame is about 33 MB more memory at 1080p, once for the take.
- **The game sees N times the frame rate.** What uses the clock (`Engine.deltatime`, physics, animation,
  particles) runs at its speed; a script that counts frames runs N times as fast. A simulation that
  depends on its step may differ a little from a take without samples.
- Few samples of a fast object show as separate copies: raise them until the copies are closer than its
  detail.
- PNG and movie frames are averaged after exposure and tone mapping, so a highlight blurs as white. An
  EXR sequence averages the scene's own light.
- Frame Rate x samples is at most 61440. The sound is the same as without samples.

## EXR sequences

Each frame is an OpenEXR file (RGB half float, ZIP, linear sRGB primaries) of the scene **before**
exposure, tone mapping, grading and every full-screen effect, so a light at 40 is 40 in the file and
a compositor can do those steps.

- **In the file**: everything the main camera draws, fog and volumetric fog, order-independent
  transparency, MSAA, UI components.
- **Not in it**: post-processing, screen-space reflections, custom post-process passes, overlay UI
  documents (`UIRenderMode` other than Camera), scene layers over the main scene and VFX screen
  effects. The result and the sidecar's `left_out` list the ones the scene has. `render_scale` and
  dynamic resolution do not apply: the frame is drawn at the output resolution.
- **Accuracy.** Shaders write display-encoded values that the Recorder converts (power 2.2). An opaque
  pixel is exact to half-float precision; what is blended, antialiased or fogged was blended in encoded
  values, as in the Game view. Planar mirrors, reflection probes and cameras that render to a texture keep
  their own 8-bit or clamped images, so a highlight seen in one of those stops at 1.
- A channel that is negative or not a number is written as 0, and one over 65504 as 65504; the sidecar
  counts those pixels (`invalid_pixels`, `clamped_pixels`) and a warning says so.
- **While it records** the Game view shows the ungraded picture. Recording PNG again shows the effects.
- **Refused**, with the reason, when the device cannot blend into half-float targets, or the scene has a
  Pixel Perfect Camera, a Fixed Resolution or a main camera that renders to a texture. Record PNG there.
- A 1080p frame takes 16 MB of memory while it waits to be written; the queue holds at most 512 MB.

## FFmpeg

Movies are encoded by **your** FFmpeg: the editor pipes the frames to it and links no codec.
It uses `JASPER_FFMPEG`, Preferences > External Tools > FFmpeg, or `ffmpeg` on `PATH`. Auto's
H.264 encoder is the first present of libx264, h264_videotoolbox, h264_mf, h264_nvenc, h264_qsv,
h264_amf and libopenh264. Without FFmpeg or an H.264 encoder Movie is disabled with the reason
(**Open Preferences...**, **Look Again**). Image sequences always work.

## Recording

- **Start Recording** (the window's button, the ● button next to Play, or F10) enters Play if
  needed. **Stop Recording**, F10, stopping Play or the end of the Recording Mode finishes it.
- While recording the game runs at exactly 1 / Frame Rate per frame (with samples, 1 / (Frame Rate x samples)), VSync is off and every
  editor frame renders one game frame, so a recording is the same however fast the computer is.
  A paused Play records the frozen game with its UI still running (a pause menu), with a
  warning; Step advances it one frame. The Game view shows "REC 00:12 · frame 734" (not in the
  recording). A recording no game frame reaches for 30 s (the app paused) fails, saying why.
- Frames are never dropped: when the encoder falls behind, the editor waits for it.
- **Capture Audio** takes the game's sound from the deterministic audio driver, in step with the frames (you hear nothing
  while it records; the window says so) and muxes it in at the end (AAC 192 kb/s in MP4, PCM in
  MOV). It needs the recording to start with Play; started mid-play, audio is off with a warning.
- While it records, the Project window's thumbnails wait (their preview scenes and shaders would hold the frames
  back: a large project makes them for minutes after it opens); they go on when the recording ends.
- No frame shows a stand-in: a frame drawn while a shader, pipeline, texture or model was still
  loading is drawn again with the game held (in game time: the recording's clock does not move)
  until one is drawn with everything ready. A load that finishes nothing for 120 s fails the
  recording, naming it; a texture that is still cooking is waited for however long it takes, and
  `record_game`'s job names it meanwhile. Objects that never report loaded are waited for 6 s once, with a warning.
- At the end the Console says "Recorded N frames to <path>", and `<output>.recording.json` holds
  `{frames, fps, width, height, encoder, scene, take, startFrame, warnings}`.
- Play ending before the Frame Interval or Time Interval does (a script error stops it, or you do)
  keeps the frames recorded, with a warning: "Recorded only 209 of 900 frames ... Play ended
  first" (`record_game` fails, naming the last error logged).

## When a recording fails

A recording that reports success is a good recording, and the output's name only ever holds a
complete one: a movie and its audio are written under hidden temporary names (`.<name>.<pid>-<n>.je-tmp`),
as are the frames of a sequence, and take their real names at the very end (a crash leaves those
hidden files, never a damaged movie under its name).

- **Start.** When the estimated size does not fit the free space the window and the Console warn
  ("This recording needs about 1.2 GB and the disk has 300 MB free"); it still starts. A recording
  with no set end is estimated by its first minute.
- **Every write is checked**: the audio chunks and the WAV header, the frames to the encoder, the
  encoder's and the mux's output, each PNG or EXR. The first failure stops the recording. Play goes on and
  your Exit Play Mode does not apply: only the recording ended.
- **The result** says what failed and why, in the window, the Console and `record_game`'s failed
  job: "Recording failed: the audio write failed: disk full, 3 MB free; 412 frames were kept as
  Recordings/Rec_004.partial.mp4 (no audio)". FFmpeg's last lines are in the Console.
- **What was recorded is kept only if it decodes**, as `<name>.partial.<ext>` (checked by decoding
  it: an MP4 FFmpeg could not finish has no index and is removed, which is what a disk that filled
  up under the video gives; an audio failure keeps the video, without sound). A sequence's frames
  before the failure go to `<folder>.partial/`, without gaps; the folder you chose is left as it was.

## From scripts and CI

There is no separate command: record through MCP's `record_game` with `call`:

```sh
jasperengine-editor call --project MyGame record_game --frames 90 --format mp4 --output out.mp4
```

`record_game` takes `frames` or `seconds`, `start_frame`, `fps`, `samples`, `shutter`, `jitter`, `width`/`height`, `format`
(png, exr, mp4, mov), `quality`, `encoder`, `constant_quality`, `chroma` (420, 444), `audio`, `output`, `overwrite`, `shadows_debug_view` (none, shadow_factor, cascades) and `exit_play`,
and returns the sidecar with the files (`jasper://docs/editor-tools`).
