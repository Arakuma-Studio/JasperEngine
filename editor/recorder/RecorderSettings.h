// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The Recorder's settings and the pure parts of a recording (docs/specs/S27-editor-tools.md
// R24-R30): Unity Recorder's options (Image Sequence / Movie, Output Resolution, Frame Rate,
// Recording Mode, Exit Play Mode, Output and file name wildcards, Take), stored per project in
// .jasperengine/user/recorder.yaml; the output size, the recorded frame range, the file names,
// the H.264 encoder pick and the FFmpeg command lines (the editor pipes raw frames to the user's
// FFmpeg executable: no libav is linked and no FFmpeg ships). The resolution and bitrate presets
// follow OpenEngine's MovieRecorderController.cpp and the encoder preference list its
// VideoWriterFFmpeg.cpp (MIT, NOTICE.md).

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace jasperengine::editor::recorder {

    enum class Kind : uint8_t { ImageSequence, Movie };
    enum class Resolution : uint8_t { MatchGameView, P480, P720, P1080, P1440, P2160, Custom };
    enum class Mode : uint8_t { Manual, SingleFrame, FrameInterval, TimeInterval };
    enum class Format : uint8_t { Mp4, Mov };
    enum class ImageFormat : uint8_t { Png, Exr };
    enum class Quality : uint8_t { Low, Medium, High };
    enum class Chroma : uint8_t { Yuv420, Yuv444 };

    struct Settings {
        Kind kind = Kind::ImageSequence;
        Resolution resolution = Resolution::P1080;
        int customWidth = 1920;
        int customHeight = 1080;
        int frameRate = 30;               // 24, 25, 30, 50, 60 or a custom one (maxFrameRate)
        // Game frames run for each frame written, 1 / (frameRate * samples) apart (1: none more). Those
        // of the shutter, open from the frame's start for this part of it, are averaged in linear light;
        // with subPixelJitter each looks through another point of the pixel
        int samples = 1;
        float shutter = 0.5f;
        bool subPixelJitter = false;
        Mode mode = Mode::Manual;
        int singleFrame = 0;
        int frameStart = 0;
        int frameEnd = 99;
        float timeStart = 0.0f;
        float timeEnd = 5.0f;
        bool exitPlayMode = true;
        bool recordOnPlay = false;
        std::string outputFolder = "Recordings";   // relative to the project, or absolute
        std::string movieName = "<Scene>_<Take>";
        std::string sequenceName = "<Scene>_<Take>/frame_<Frame>";
        int take = 1;
        Format format = Format::Mp4;
        // a sequence's files: PNG, the Game view as it looks; EXR, its scene in linear half float
        // before exposure, tone mapping and full-screen effects (RenderSystem::setFloatSceneCapture)
        ImageFormat imageFormat = ImageFormat::Png;
        Quality quality = Quality::High;
        // MP4 only (a MOV is ProRes 422 HQ)
        std::string encoder = "auto";     // or one of h264Encoders: that one or an error, never another
        int constantQuality = 0;          // the encoder's CRF / CQ in place of quality (1-51, lower is better); 0: quality
        Chroma chroma = Chroma::Yuv420;
        bool captureAudio = false;
        // a movie replaces an existing file of its name instead of taking "name (2).mp4"
        bool overwrite = false;
        // what replaces the shading of lit surfaces in the recorded Game view: a ShadowDebugView of
        // SceneSettings.h, ATLAS aside (0: none). Editor only, never saved, as the Scene view's
        int shadowDebugView = 0;

        // (shadowDebugView aside: it is not saved)
        bool operator==(const Settings& other) const;
    };

    constexpr int kMinSize = 16;
    constexpr int kMaxSize = 8192;
    constexpr int kMinFrameRate = 1;
    constexpr int kMaxFrameRate = 240;
    constexpr int kMaxSequenceFrameRate = 3840;       // no encoder limits an image sequence
    constexpr int kMaxSamples = 256;
    constexpr float kMinShutter = 0.01f;
    constexpr int kMaxGameRate = kMaxFrameRate * kMaxSamples;   // frameRate * samples
    constexpr int kMaxConstantQuality = 51;
    constexpr int kAudioRate = 48000;
    constexpr int kAudioChannels = 2;
    constexpr size_t kQueueFrames = 8;
    constexpr size_t kQueueBytes = (size_t)512 * 1024 * 1024;

    std::filesystem::path settingsFile(const std::filesystem::path& projectPath);
    bool load(const std::filesystem::path& file, Settings& settings, std::string& error);
    bool save(const std::filesystem::path& file, const Settings& settings, std::string& error);

    // the size of a preset (0 for Match Game View and Custom)
    void presetSize(Resolution resolution, int& width, int& height);
    const char* resolutionLabel(Resolution resolution);

    // the recorded size: the preset's, the Game view's, or the custom one, kept within 16-8192 and
    // the device's largest texture, even on both sides for a movie
    void outputSize(const Settings& settings, int gameWidth, int gameHeight, int maxTextureSize, int& width, int& height);

    int maxFrameRate(Kind kind);
    // the game frames a second of game time: frameRate * samples
    int gameRate(const Settings& settings);
    // the sub-frames of each frame the shutter is open for, its first ones (1..samples)
    int shutterSamples(const Settings& settings);
    // The offset of sub-frame `sample` of those, in pixels: within half a pixel each way, spread over it,
    // their mean zero (no offset for one alone)
    void jitterOffset(int sample, int averaged, float& x, float& y);

    // the frames waiting for their encoder at most: kQueueFrames, fewer where they are big (an EXR's
    // at 4K are 66 MB each), never under 2
    size_t queueLimit(const Settings& settings, int width, int height);
    bool isExr(const Settings& settings);

    // the game frames recorded, first and last (last -1: until stopped); frame 0 is the first
    // game frame of the recording (of Play when it starts with Play)
    void frameRange(const Settings& settings, int64_t& first, int64_t& last);

    struct NameContext {
        std::string scene;
        int take = 1;
        std::string date;    // "2026-10-30"
        std::string time;    // "14-05-09"
        int width = 0;
        int height = 0;
        int64_t frame = -1;  // the sequence's <Frame> (from the first recorded frame); -1 for a movie
    };
    // <Scene>, <Take> (3 digits), <Date>, <Time>, <Resolution> (1920x1080) and <Frame> (4 digits)
    std::string expandName(const std::string& pattern, const NameContext& context);
    // the folder of a recording and its file (".png", ".exr", ".mp4" or ".mov" appended)
    std::filesystem::path outputFolder(const Settings& settings, const std::filesystem::path& projectPath);
    std::filesystem::path outputFile(const Settings& settings, const std::filesystem::path& projectPath, const NameContext& context);

    // the encoders of `ffmpeg -hide_banner -encoders` output, by name
    std::vector<std::string> parseEncoders(const std::string& encodersOutput);
    // those of libx264, h264_videotoolbox, h264_mf, h264_nvenc, h264_qsv, h264_amf and libopenh264
    // present, in that order of preference
    std::vector<std::string> h264Encoders(const std::vector<std::string>& encoders);
    // the first of them ("": none)
    std::string pickH264(const std::vector<std::string>& encoders);
    bool takesConstantQuality(const std::string& encoder);
    bool takesChroma444(const std::string& encoder);
    // The encoder of an MP4 with these settings, of those `present` (h264Encoders): "auto" is the first.
    // "" with `error`, which names those that can, when the one asked for is not there or cannot do the
    // constant quality or the chroma
    std::string chooseH264(const Settings& settings, const std::vector<std::string>& present, std::string& error);
    bool hasProRes(const std::vector<std::string>& encoders);

    // The arguments (argv after the executable) streaming raw RGBA frames from stdin into
    // `output`, which may be a temporary name (the container is named, not taken from it): BT.709
    // tagged, yuv420p (or yuv444p) H.264 with +faststart, or yuv422p10le ProRes 422 HQ
    std::vector<std::string> movieArguments(const std::string& encoder, Format format, Quality quality, int width, int height,
                                            int frameRate, const std::filesystem::path& output, int constantQuality = 0,
                                            Chroma chroma = Chroma::Yuv420);
    // The same encode of an MP4, to nowhere: one raw frame on stdin tells whether the encoder works here
    // (an FFmpeg lists h264_nvenc with no NVIDIA card in the computer)
    std::vector<std::string> encoderTestArguments(const std::string& encoder, const Settings& settings, int width, int height);
    // the second pass muxing `audio` (16-bit WAV) into `video`: AAC 192 kb/s (MP4) or PCM (MOV)
    std::vector<std::string> muxArguments(Format format, const std::filesystem::path& video, const std::filesystem::path& audio,
                                          const std::filesystem::path& output);
    // the audio sample frames of game frame k: round((k+1) rate / fps) - round(k rate / fps)
    uint32_t audioFramesOf(int64_t frame, int frameRate, int sampleRate = kAudioRate);

    // ---- integrity (docs/specs/S62-recorder-integrity.md)

    // The arguments decoding a movie's video to nowhere, its frames counted on stdout
    std::vector<std::string> decodeCheckArguments(const std::filesystem::path& movie);
    // the last "frame=N" of that output (-1: none)
    int64_t parseDecodedFrames(const std::string& progressOutput);

    // "x.mp4" -> "x.partial.mp4"
    std::filesystem::path partialPath(const std::filesystem::path& output);

    // The disk a recording of these frames needs at its peak, roughly (frames < 0: a recording with
    // no set end, its first minute): the free-space warning's estimate. A movie with audio holds
    // the video, the WAV and the muxed copy at once before the temporaries go.
    uint64_t estimateRecordingBytes(const Settings& settings, int width, int height, int64_t frames);
    // "950 KB", "340 MB", "1.2 GB"
    std::string formatSize(uint64_t bytes);
    // "disk full, 3 MB free"
    std::string diskFullReason(uint64_t freeBytes);
    // FFmpeg's words for a full disk, on any platform's C library
    bool isDiskFullMessage(const std::string& line);

    // JASPER_TEST_RECORDER_FAIL: failures forced at chosen writes, for tests (docs/testing.md). A
    // comma-separated list of: audio@N (the N-th audio chunk's write), audio-header, video@N (the
    // N-th frame to the encoder), encoder-kill@N (the encoder killed there, so its file has no end),
    // mux, png@N, publish, hold-limit=<ms> (the wait for loads), stall-limit=<ms> (the wait for a
    // game frame), free=<MB> (the free space seen).
    // Numbers count from 0. A forced write failure reads as a full disk.
    struct TestFaults {
        int64_t audioWrite = -1;
        bool audioHeader = false;
        int64_t videoWrite = -1;
        int64_t encoderKill = -1;
        bool mux = false;
        int64_t pngWrite = -1;
        bool publish = false;
        int64_t holdLimitMs = -1;
        int64_t stallLimitMs = -1;
        int64_t freeBytes = -1;
    };
    TestFaults parseTestFaults(const char* text);

}
