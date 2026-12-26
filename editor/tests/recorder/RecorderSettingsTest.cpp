// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The Recorder's pure parts (docs/specs/S27-editor-tools.md R24-R30)

#include "audio/AudioClock.h"
#include "recorder/LinearFrame.h"
#include "recorder/RecorderSettings.h"
#include "texture/TexturePrepare.h"
#include "util/FloatImage.h"

#include "support/TestTempDir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace RecorderSettingsTest_cpp {

using namespace jasperengine::editor;
using namespace jasperengine::editor::recorder;
using jasperengine::test::TestTempDir;
namespace fs = std::filesystem;

TEST(RecorderSettings, FrameRanges) {
    Settings s;
    int64_t first, last;
    frameRange(s, first, last);
    EXPECT_EQ(first, 0);
    EXPECT_EQ(last, -1);   // manual: until stopped
    s.mode = Mode::SingleFrame;
    s.singleFrame = 12;
    frameRange(s, first, last);
    EXPECT_EQ(first, 12);
    EXPECT_EQ(last, 12);
    s.mode = Mode::FrameInterval;
    s.frameStart = 30;
    s.frameEnd = 59;
    frameRange(s, first, last);
    EXPECT_EQ(last - first + 1, 30);
    // [1 s, 2 s) at 30 fps: frames 30-59
    s.mode = Mode::TimeInterval;
    s.timeStart = 1.0f;
    s.timeEnd = 2.0f;
    s.frameRate = 30;
    frameRange(s, first, last);
    EXPECT_EQ(first, 30);
    EXPECT_EQ(last, 59);
}

TEST(RecorderSettings, OutputSizes) {
    Settings s;
    int w, h;
    s.resolution = Resolution::P720;
    outputSize(s, 100, 100, 0, w, h);
    EXPECT_EQ(w, 1280);
    EXPECT_EQ(h, 720);
    s.resolution = Resolution::MatchGameView;
    s.kind = Kind::Movie;
    outputSize(s, 641, 361, 0, w, h);
    EXPECT_EQ(w, 640);   // even for 4:2:0
    EXPECT_EQ(h, 360);
    s.kind = Kind::ImageSequence;
    outputSize(s, 641, 361, 0, w, h);
    EXPECT_EQ(w, 641);
    s.resolution = Resolution::Custom;
    s.customWidth = 20000;
    s.customHeight = 4;
    outputSize(s, 0, 0, 4096, w, h);
    EXPECT_EQ(w, 4096);   // the device's largest texture
    EXPECT_EQ(h, kMinSize);
}

TEST(RecorderSettings, Names) {
    Settings s;
    NameContext c;
    c.scene = "Level1";
    c.take = 7;
    c.date = "2026-10-30";
    c.time = "14-05-09";
    c.width = 640;
    c.height = 360;
    EXPECT_EQ(expandName("<Scene>_<Take>", c), "Level1_007");
    c.frame = 42;
    EXPECT_EQ(expandName("<Scene>_<Take>/frame_<Frame>", c), "Level1_007/frame_0042");
    EXPECT_EQ(expandName("<Date> <Time> <Resolution>", c), "2026-10-30 14-05-09 640x360");
    const fs::path project = "/game";
    EXPECT_EQ(outputFile(s, project, c), fs::path("/game/Recordings/Level1_007/frame_0042.png"));
    s.imageFormat = ImageFormat::Exr;
    EXPECT_EQ(outputFile(s, project, c), fs::path("/game/Recordings/Level1_007/frame_0042.exr"));
    s.kind = Kind::Movie;
    c.frame = -1;
    EXPECT_EQ(outputFile(s, project, c), fs::path("/game/Recordings/Level1_007.mp4"));
    s.format = Format::Mov;
    s.outputFolder = "/out";
    EXPECT_EQ(outputFile(s, project, c), fs::path("/out/Level1_007.mov"));
}

TEST(RecorderSettings, Encoders) {
    const std::string output =
        "Encoders:\n V..... = Video\n ------\n V....D a64multi             Multicolor charset for Commodore 64\n"
        " V....D libopenh264          OpenH264 H.264 / AVC\n V....D h264_nvenc           NVIDIA NVENC H.264 encoder\n"
        " V..... prores_ks            Apple ProRes (iCodec Pro)\n A....D aac                  AAC\n";
    const std::vector<std::string> encoders = parseEncoders(output);
    EXPECT_EQ(encoders.size(), 5u);
    EXPECT_EQ(pickH264(encoders), "h264_nvenc");   // before libopenh264 in the preference list
    EXPECT_TRUE(hasProRes(encoders));
    EXPECT_EQ(pickH264({"libx264", "h264_nvenc"}), "libx264");
    EXPECT_EQ(pickH264({"aac"}), "");
    EXPECT_EQ(h264Encoders({"aac", "h264_nvenc", "h264_vaapi", "libx264"}), (std::vector<std::string>{"libx264", "h264_nvenc"}));
}

TEST(RecorderSettings, ChoosesTheEncoderAskedForOrFails) {
    const std::vector<std::string> present = {"libx264", "h264_mf", "h264_nvenc"};
    Settings s;
    std::string error;
    EXPECT_EQ(chooseH264(s, present, error), "libx264");
    s.encoder = "h264_nvenc";
    EXPECT_EQ(chooseH264(s, present, error), "h264_nvenc");
    s.constantQuality = 20;
    s.chroma = Chroma::Yuv444;
    EXPECT_EQ(chooseH264(s, present, error), "h264_nvenc");
    EXPECT_EQ(error, "");
    // never another in its place: the error names those there are
    s.encoder = "h264_qsv";
    EXPECT_EQ(chooseH264(s, present, error), "");
    EXPECT_NE(error.find("libx264, h264_mf, h264_nvenc"), std::string::npos) << error;
    // and those that can do what was asked
    s.encoder = "h264_mf";
    EXPECT_EQ(chooseH264(s, present, error), "");
    EXPECT_NE(error.find("constant quality"), std::string::npos) << error;
    EXPECT_NE(error.find("libx264, h264_nvenc"), std::string::npos) << error;
    s.constantQuality = 0;
    EXPECT_EQ(chooseH264(s, present, error), "");
    EXPECT_NE(error.find("4:4:4"), std::string::npos) << error;
    // auto keeps its order, and fails too when its encoder cannot
    s.encoder = "auto";
    EXPECT_EQ(chooseH264(s, {"libopenh264"}, error), "");
    EXPECT_NE(error.find("these do: none"), std::string::npos) << error;
}

TEST(RecorderSettings, FfmpegArguments) {
    const std::vector<std::string> x264 = movieArguments("libx264", Format::Mp4, Quality::Medium, 640, 360, 30, "/o/a.mp4");
    auto has = [](const std::vector<std::string>& args, const std::string& a, const std::string& b) {
        for (size_t i = 0; i + 1 < args.size(); i++) {
            if (args[i] == a && args[i + 1] == b) return true;
        }
        return false;
    };
    EXPECT_TRUE(has(x264, "-f", "rawvideo"));
    EXPECT_TRUE(has(x264, "-pix_fmt", "rgba"));
    EXPECT_TRUE(has(x264, "-s", "640x360"));
    EXPECT_TRUE(has(x264, "-i", "pipe:0"));
    EXPECT_TRUE(has(x264, "-crf", "23"));
    EXPECT_TRUE(has(x264, "-movflags", "+faststart"));
    EXPECT_TRUE(has(x264, "-colorspace", "bt709"));
    EXPECT_TRUE(has(x264, "-pix_fmt", "yuv420p"));
    EXPECT_EQ(x264.back(), "/o/a.mp4");
    const std::vector<std::string> nvenc = movieArguments("h264_nvenc", Format::Mp4, Quality::High, 100, 100, 10, "/o/a.mp4");
    EXPECT_TRUE(has(nvenc, "-b:v", "20000"));   // 100 x 100 x 10 x 0.2
    // a constant quality in each encoder's own terms, and 4:4:4
    const auto constant = [](const char* encoder) { return movieArguments(encoder, Format::Mp4, Quality::Low, 100, 100, 10, "/o/a.mp4", 21, Chroma::Yuv444); };
    EXPECT_TRUE(has(constant("libx264"), "-crf", "21"));
    EXPECT_TRUE(has(constant("libx264"), "-pix_fmt", "yuv444p"));
    EXPECT_TRUE(has(constant("h264_nvenc"), "-cq", "21"));
    EXPECT_TRUE(has(constant("h264_nvenc"), "-b:v", "0"));
    EXPECT_TRUE(has(constant("h264_qsv"), "-global_quality", "21"));
    EXPECT_TRUE(has(constant("h264_amf"), "-qp_i", "21"));
    // the test encode is the movie's own, to nowhere
    Settings test;
    test.constantQuality = 21;
    test.chroma = Chroma::Yuv444;
    const std::vector<std::string> tried = encoderTestArguments("h264_nvenc", test, 100, 100);
    EXPECT_TRUE(has(tried, "-cq", "21"));
    EXPECT_TRUE(has(tried, "-pix_fmt", "yuv444p"));
    EXPECT_TRUE(has(tried, "-f", "null"));
    EXPECT_EQ(tried.back(), "-");
    const std::vector<std::string> prores = movieArguments("", Format::Mov, Quality::High, 64, 64, 24, "/o/a.mov");
    EXPECT_TRUE(has(prores, "-c:v", "prores_ks"));
    EXPECT_TRUE(has(prores, "-pix_fmt", "yuv422p10le"));
    const std::vector<std::string> mux = muxArguments(Format::Mp4, "/o/v.mp4", "/o/a.wav", "/o/out.mp4");
    EXPECT_TRUE(has(mux, "-c:v", "copy"));
    EXPECT_TRUE(has(mux, "-c:a", "aac"));
    EXPECT_TRUE(has(mux, "-b:a", "192k"));
    EXPECT_TRUE(has(muxArguments(Format::Mov, "v", "a", "o"), "-c:a", "pcm_s16le"));
    // the outputs have temporary names: the container is named
    EXPECT_TRUE(has(x264, "-f", "mp4"));
    EXPECT_TRUE(has(prores, "-f", "mov"));
    EXPECT_TRUE(has(mux, "-f", "mp4"));
    EXPECT_TRUE(has(muxArguments(Format::Mov, "v", "a", "o"), "-f", "mov"));
}

// what the deterministic driver's pump mixes in a game frame is what the Recorder writes for it
TEST(RecorderSettings, FramesMatchAudioClock) {
    for (int fps : {24, 30, 60, 144}) {
        jasperengine::AudioClock clock;
        clock.reset((unsigned int)kAudioRate);
        for (int64_t k = 0; k < fps * 600; k++) {
            ASSERT_EQ(clock.advance(1.0 / fps), audioFramesOf(k, fps)) << fps << " fps, frame " << k;
        }
    }
}

TEST(RecorderSettings, DecodeCheck) {
    const std::vector<std::string> args = decodeCheckArguments("/o/a.mp4");
    EXPECT_NE(std::find(args.begin(), args.end(), "/o/a.mp4"), args.end());
    EXPECT_EQ(args.back(), "-");
    EXPECT_EQ(parseDecodedFrames("frame=12\nfps=0.0\nprogress=continue\nframe=90\nfps=0.0\nprogress=end\n"), 90);
    EXPECT_EQ(parseDecodedFrames("progress=end\n"), -1);
    EXPECT_EQ(parseDecodedFrames(""), -1);
}

TEST(RecorderSettings, PartialPath) {
    EXPECT_EQ(partialPath("/o/take.mp4").generic_string(), "/o/take.partial.mp4");
    EXPECT_EQ(partialPath("/o/my.take.mov").generic_string(), "/o/my.take.partial.mov");
}

TEST(RecorderSettings, Estimates) {
    Settings settings;
    settings.frameRate = 30;
    settings.kind = Kind::ImageSequence;
    // 100 frames of RGBA at a third
    EXPECT_NEAR((double)estimateRecordingBytes(settings, 1000, 1000, 100), 100 * 1000 * 1000 * 4 * 0.35, 1000.0);
    settings.imageFormat = ImageFormat::Exr;
    EXPECT_NEAR((double)estimateRecordingBytes(settings, 1000, 1000, 100), 100 * 1000 * 1000 * 6 * 0.6, 1000.0);
    settings.kind = Kind::Movie;
    settings.format = Format::Mp4;
    settings.quality = Quality::High;
    const uint64_t oneMinute = estimateRecordingBytes(settings, 1920, 1080, 1800);
    EXPECT_EQ(estimateRecordingBytes(settings, 1920, 1080, -1), oneMinute) << "no set end: its first minute";
    EXPECT_GT(oneMinute, 50ull * 1024 * 1024);
    EXPECT_LT(oneMinute, 500ull * 1024 * 1024);
    settings.quality = Quality::Low;
    EXPECT_LT(estimateRecordingBytes(settings, 1920, 1080, 1800), oneMinute);
    settings.format = Format::Mov;
    EXPECT_GT(estimateRecordingBytes(settings, 1920, 1080, 1800), oneMinute * 5) << "ProRes 422 HQ";
    settings.format = Format::Mp4;
    settings.quality = Quality::High;
    settings.captureAudio = true;
    // the video twice (its temporary and the mux), the WAV of 60 s and the AAC of 60 s
    EXPECT_NEAR((double)estimateRecordingBytes(settings, 1920, 1080, 1800), 2.0 * oneMinute + 60 * 192000 + 60 * 24000, 1000.0);
}

// the frames waiting for their encoder: eight, fewer when they would hold more than half a gigabyte
TEST(RecorderSettings, QueueLimit) {
    Settings settings;
    EXPECT_EQ(queueLimit(settings, 1920, 1080), 8u);
    EXPECT_EQ(queueLimit(settings, 3840, 2160), 8u);
    settings.imageFormat = ImageFormat::Exr;
    EXPECT_EQ(queueLimit(settings, 1920, 1080), 8u);
    EXPECT_EQ(queueLimit(settings, 3840, 2160), 8u);
    EXPECT_EQ(queueLimit(settings, 8192, 4320), 2u);
    EXPECT_EQ(queueLimit(settings, 8192, 8192), 2u) << "one encodes while the next is read";
}

// an EXR frame: the engine's 2.2 power undone, R G B in halves, what a half cannot hold counted
TEST(RecorderSettings, LinearExrFrame) {
    const float encoded[4][4] = {{std::pow(6.0f, 1.0f / 2.2f), std::pow(0.5f, 1.0f / 2.2f), 0.0f, 1.0f},
                                 {std::pow(0.02f, 1.0f / 2.2f), 1.0f, std::pow(1000.0f, 1.0f / 2.2f), 0.0f},
                                 {std::numeric_limits<float>::quiet_NaN(), -0.5f, 1.0f, 1.0f},
                                 {std::numeric_limits<float>::infinity(), 200.0f, 1.0f, 1.0f}};
    std::vector<uint8_t> frame(4 * 8);
    for (int p = 0; p < 4; p++) {
        for (int c = 0; c < 4; c++) {
            const uint16_t half = jasperengine::floatToHalf(encoded[p][c]);
            std::memcpy(&frame[(size_t)(p * 8 + c * 2)], &half, 2);
        }
    }
    std::string bytes, error;
    LinearFrameStats stats;
    ASSERT_TRUE(encodeLinearExr(frame, 2, 2, bytes, stats, error)) << error;
    EXPECT_EQ(stats.invalid, 1u);
    EXPECT_EQ(stats.clamped, 1u);
    FloatImage image;
    ASSERT_TRUE(readFloatImageFromMemory(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), "frame.exr", image, &error)) << error;
    EXPECT_EQ(image.width, 2);
    EXPECT_EQ(image.height, 2);
    EXPECT_EQ(image.sourceChannels, 3);
    EXPECT_EQ(image.sourceBits, 16);
    EXPECT_TRUE(image.sourceFloat);
    const float expected[4][3] = {{6.0f, 0.5f, 0.0f}, {0.02f, 1.0f, 1000.0f}, {0.0f, 0.0f, 1.0f}, {kMaxHalf, kMaxHalf, 1.0f}};
    for (int p = 0; p < 4; p++) {
        for (int c = 0; c < 3; c++)
            EXPECT_NEAR(image.rgba[(size_t)(p * 4 + c)], expected[p][c], expected[p][c] * 0.003f) << "pixel " << p << " channel " << c;
    }
    EXPECT_FALSE(encodeLinearExr(frame, 3, 2, bytes, stats, error)) << "a frame of another size";
}

TEST(RecorderSettings, SizesAndReasons) {
    EXPECT_EQ(formatSize(950 * 1024), "950 KB");
    EXPECT_EQ(formatSize(340ull * 1024 * 1024), "340 MB");
    EXPECT_EQ(formatSize(1288490189ull), "1.2 GB");
    EXPECT_EQ(diskFullReason(3ull * 1024 * 1024 + 5), "disk full, 3 MB free");
    EXPECT_EQ(diskFullReason(0), "disk full, 0 MB free");
    EXPECT_TRUE(isDiskFullMessage("av_interleaved_write_frame(): No space left on device"));
    EXPECT_TRUE(isDiskFullMessage("Error writing trailer: There is not enough space on the disk"));
    EXPECT_TRUE(isDiskFullMessage("write failed: Disk quota exceeded"));
    EXPECT_FALSE(isDiskFullMessage("Invalid data found when processing input"));
}

TEST(RecorderSettings, TestFaults) {
    const TestFaults none = parseTestFaults(nullptr);
    EXPECT_EQ(none.audioWrite, -1);
    EXPECT_EQ(none.videoWrite, -1);
    EXPECT_EQ(none.encoderKill, -1);
    EXPECT_EQ(none.pngWrite, -1);
    EXPECT_EQ(none.holdLimitMs, -1);
    EXPECT_EQ(none.stallLimitMs, -1);
    EXPECT_EQ(none.freeBytes, -1);
    EXPECT_FALSE(none.audioHeader || none.mux || none.publish);
    const TestFaults many = parseTestFaults("audio@5,video@7,encoder-kill@8,png@9,audio-header,mux,publish,hold-limit=1500,stall-limit=900,free=2");
    EXPECT_EQ(many.audioWrite, 5);
    EXPECT_EQ(many.videoWrite, 7);
    EXPECT_EQ(many.encoderKill, 8);
    EXPECT_EQ(many.pngWrite, 9);
    EXPECT_TRUE(many.audioHeader && many.mux && many.publish);
    EXPECT_EQ(many.holdLimitMs, 1500);
    EXPECT_EQ(many.stallLimitMs, 900);
    EXPECT_EQ(many.freeBytes, 2 * 1024 * 1024);
}

TEST(RecorderSettings, AudioFramesSumExactly) {
    // 90 frames at 30 fps: exactly 3 s of 48 kHz, whatever the rounding per frame
    for (int fps : {24, 25, 30, 60, 7}) {
        uint64_t total = 0;
        for (int64_t k = 0; k < fps * 3; k++) total += audioFramesOf(k, fps);
        EXPECT_EQ(total, (uint64_t)(3 * kAudioRate)) << fps;
    }
    EXPECT_EQ(audioFramesOf(0, 30), 1600u);
}

TEST(RecorderSettings, Persist) {
    TestTempDir dir("recorder-settings");
    Settings s;
    s.kind = Kind::Movie;
    s.resolution = Resolution::Custom;
    s.customWidth = 800;
    s.frameRate = 60;
    s.mode = Mode::TimeInterval;
    s.timeEnd = 3.5f;
    s.take = 9;
    s.format = Format::Mov;
    s.imageFormat = ImageFormat::Exr;
    s.captureAudio = true;
    s.encoder = "h264_nvenc";
    s.constantQuality = 19;
    s.chroma = Chroma::Yuv444;
    s.movieName = "<Scene>-<Date>";
    s.overwrite = true;
    // editor only, as the Scene view's: never saved
    s.shadowDebugView = 2;
    const fs::path file = settingsFile(dir.path());
    EXPECT_EQ(file, dir.path() / ".jasperengine" / "user" / "recorder.yaml");
    std::string error;
    ASSERT_TRUE(save(file, s, error)) << error;
    Settings read;
    ASSERT_TRUE(load(file, read, error)) << error;
    EXPECT_TRUE(read == s);
    EXPECT_TRUE(read.overwrite);
    EXPECT_EQ(read.encoder, "h264_nvenc");
    EXPECT_EQ(read.constantQuality, 19);
    EXPECT_EQ(read.chroma, Chroma::Yuv444);
    EXPECT_EQ(read.shadowDebugView, 0);
    // a missing file: the defaults
    Settings defaults;
    ASSERT_TRUE(load(dir.path() / "none.yaml", defaults, error));
    EXPECT_TRUE(defaults == Settings());
}

}  // namespace RecorderSettingsTest_cpp
