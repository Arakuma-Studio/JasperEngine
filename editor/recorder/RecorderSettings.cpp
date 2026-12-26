// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
//
// The resolution and bitrate presets follow OpenEngine's Apps/Editor/Source/
// MovieRecorderController.cpp and the H.264 encoder preference list its Engine/Source/Engine/
// Video/VideoWriterFFmpeg.cpp, Copyright (c) 2026 Gamecrafters Guild Limited and contributors,
// MIT License. See NOTICE.md.

#include "recorder/RecorderSettings.h"

#include "io/AtomicFile.h"

#include "yaml-cpp/yaml.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace jasperengine::editor::recorder {

namespace fs = std::filesystem;

namespace {

    template <typename E>
    struct Token {
        E value;
        const char* name;
    };

    constexpr Token<Kind> kKinds[] = {{Kind::ImageSequence, "image_sequence"}, {Kind::Movie, "movie"}};
    constexpr Token<Resolution> kResolutions[] = {{Resolution::MatchGameView, "match_game_view"}, {Resolution::P480, "480p"},
                                                  {Resolution::P720, "720p"}, {Resolution::P1080, "1080p"}, {Resolution::P1440, "1440p"},
                                                  {Resolution::P2160, "2160p"}, {Resolution::Custom, "custom"}};
    constexpr Token<Mode> kModes[] = {{Mode::Manual, "manual"}, {Mode::SingleFrame, "single_frame"}, {Mode::FrameInterval, "frame_interval"},
                                      {Mode::TimeInterval, "time_interval"}};
    constexpr Token<Format> kFormats[] = {{Format::Mp4, "mp4"}, {Format::Mov, "mov"}};
    constexpr Token<ImageFormat> kImageFormats[] = {{ImageFormat::Png, "png"}, {ImageFormat::Exr, "exr"}};
    constexpr Token<Quality> kQualities[] = {{Quality::Low, "low"}, {Quality::Medium, "medium"}, {Quality::High, "high"}};
    constexpr Token<Chroma> kChromas[] = {{Chroma::Yuv420, "420"}, {Chroma::Yuv444, "444"}};

    template <typename E, size_t N>
    const char* tokenOf(const Token<E> (&table)[N], E value) {
        for (const Token<E>& t : table) {
            if (t.value == value) return t.name;
        }
        return table[0].name;
    }

    template <typename E, size_t N>
    void readToken(const YAML::Node& node, const Token<E> (&table)[N], E& value) {
        if (!node || !node.IsScalar()) return;
        const std::string text = node.as<std::string>();
        for (const Token<E>& t : table) {
            if (text == t.name) value = t.value;
        }
    }

    template <typename T>
    void readScalar(const YAML::Node& node, T& value) {
        if (!node || !node.IsScalar()) return;
        try {
            value = node.as<T>();
        } catch (const YAML::Exception&) {
        }
    }

    std::string replaceAll(std::string text, const std::string& from, const std::string& to) {
        for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) text.replace(at, from.size(), to);
        return text;
    }

}

bool Settings::operator==(const Settings& o) const {
    return kind == o.kind && resolution == o.resolution && customWidth == o.customWidth && customHeight == o.customHeight &&
           frameRate == o.frameRate && samples == o.samples && shutter == o.shutter && subPixelJitter == o.subPixelJitter && mode == o.mode && singleFrame == o.singleFrame && frameStart == o.frameStart && frameEnd == o.frameEnd &&
           timeStart == o.timeStart && timeEnd == o.timeEnd && exitPlayMode == o.exitPlayMode && recordOnPlay == o.recordOnPlay &&
           outputFolder == o.outputFolder && movieName == o.movieName && sequenceName == o.sequenceName && take == o.take &&
           format == o.format && imageFormat == o.imageFormat && quality == o.quality && encoder == o.encoder && constantQuality == o.constantQuality &&
           chroma == o.chroma && captureAudio == o.captureAudio && overwrite == o.overwrite;
}

fs::path settingsFile(const fs::path& projectPath) {
    return projectPath / ".jasperengine" / "user" / "recorder.yaml";
}

bool load(const fs::path& file, Settings& settings, std::string& error) {
    std::error_code ec;
    if (!fs::exists(file, ec)) return true;   // defaults
    YAML::Node root;
    try {
        root = YAML::LoadFile(file.string());
    } catch (const YAML::Exception& e) {
        error = file.string() + ": " + e.what();
        return false;
    }
    if (!root.IsMap()) return true;
    readToken(root["recorder"], kKinds, settings.kind);
    readToken(root["resolution"], kResolutions, settings.resolution);
    readScalar(root["custom_width"], settings.customWidth);
    readScalar(root["custom_height"], settings.customHeight);
    readScalar(root["frame_rate"], settings.frameRate);
    readScalar(root["samples"], settings.samples);
    readScalar(root["shutter"], settings.shutter);
    readScalar(root["sub_pixel_jitter"], settings.subPixelJitter);
    readToken(root["mode"], kModes, settings.mode);
    readScalar(root["single_frame"], settings.singleFrame);
    readScalar(root["frame_start"], settings.frameStart);
    readScalar(root["frame_end"], settings.frameEnd);
    readScalar(root["time_start"], settings.timeStart);
    readScalar(root["time_end"], settings.timeEnd);
    readScalar(root["exit_play_mode"], settings.exitPlayMode);
    readScalar(root["record_on_play"], settings.recordOnPlay);
    readScalar(root["output_folder"], settings.outputFolder);
    readScalar(root["movie_name"], settings.movieName);
    readScalar(root["sequence_name"], settings.sequenceName);
    readScalar(root["take"], settings.take);
    readToken(root["format"], kFormats, settings.format);
    readToken(root["image_format"], kImageFormats, settings.imageFormat);
    readToken(root["quality"], kQualities, settings.quality);
    readScalar(root["encoder"], settings.encoder);
    readScalar(root["constant_quality"], settings.constantQuality);
    readToken(root["chroma"], kChromas, settings.chroma);
    readScalar(root["capture_audio"], settings.captureAudio);
    readScalar(root["overwrite"], settings.overwrite);
    settings.frameRate = std::clamp(settings.frameRate, kMinFrameRate, maxFrameRate(settings.kind));
    settings.samples = std::clamp(settings.samples, 1, kMaxSamples);
    settings.shutter = std::isfinite(settings.shutter) ? std::clamp(settings.shutter, kMinShutter, 1.0f) : 0.5f;
    settings.customWidth = std::clamp(settings.customWidth, kMinSize, kMaxSize);
    settings.customHeight = std::clamp(settings.customHeight, kMinSize, kMaxSize);
    settings.take = std::max(settings.take, 1);
    settings.constantQuality = std::clamp(settings.constantQuality, 0, kMaxConstantQuality);
    if (settings.encoder.empty()) settings.encoder = "auto";
    return true;
}

bool save(const fs::path& file, const Settings& s, std::string& error) {
    YAML::Emitter out;
    out << YAML::BeginMap;
    out << YAML::Key << "recorder" << YAML::Value << tokenOf(kKinds, s.kind);
    out << YAML::Key << "resolution" << YAML::Value << tokenOf(kResolutions, s.resolution);
    out << YAML::Key << "custom_width" << YAML::Value << s.customWidth;
    out << YAML::Key << "custom_height" << YAML::Value << s.customHeight;
    out << YAML::Key << "frame_rate" << YAML::Value << s.frameRate;
    out << YAML::Key << "samples" << YAML::Value << s.samples;
    out << YAML::Key << "shutter" << YAML::Value << s.shutter;
    out << YAML::Key << "sub_pixel_jitter" << YAML::Value << s.subPixelJitter;
    out << YAML::Key << "mode" << YAML::Value << tokenOf(kModes, s.mode);
    out << YAML::Key << "single_frame" << YAML::Value << s.singleFrame;
    out << YAML::Key << "frame_start" << YAML::Value << s.frameStart;
    out << YAML::Key << "frame_end" << YAML::Value << s.frameEnd;
    out << YAML::Key << "time_start" << YAML::Value << s.timeStart;
    out << YAML::Key << "time_end" << YAML::Value << s.timeEnd;
    out << YAML::Key << "exit_play_mode" << YAML::Value << s.exitPlayMode;
    out << YAML::Key << "record_on_play" << YAML::Value << s.recordOnPlay;
    out << YAML::Key << "output_folder" << YAML::Value << s.outputFolder;
    out << YAML::Key << "movie_name" << YAML::Value << s.movieName;
    out << YAML::Key << "sequence_name" << YAML::Value << s.sequenceName;
    out << YAML::Key << "take" << YAML::Value << s.take;
    out << YAML::Key << "format" << YAML::Value << tokenOf(kFormats, s.format);
    out << YAML::Key << "image_format" << YAML::Value << tokenOf(kImageFormats, s.imageFormat);
    out << YAML::Key << "quality" << YAML::Value << tokenOf(kQualities, s.quality);
    out << YAML::Key << "encoder" << YAML::Value << s.encoder;
    out << YAML::Key << "constant_quality" << YAML::Value << s.constantQuality;
    out << YAML::Key << "chroma" << YAML::Value << tokenOf(kChromas, s.chroma);
    out << YAML::Key << "capture_audio" << YAML::Value << s.captureAudio;
    out << YAML::Key << "overwrite" << YAML::Value << s.overwrite;
    out << YAML::EndMap;
    const io::WriteResult written = io::writeFileAtomic(file, std::string(out.c_str()) + "\n");
    if (!written.ok()) {
        error = written.message;
        return false;
    }
    return true;
}

void presetSize(Resolution resolution, int& width, int& height) {
    switch (resolution) {
        case Resolution::P480: width = 854; height = 480; return;
        case Resolution::P720: width = 1280; height = 720; return;
        case Resolution::P1080: width = 1920; height = 1080; return;
        case Resolution::P1440: width = 2560; height = 1440; return;
        case Resolution::P2160: width = 3840; height = 2160; return;
        case Resolution::MatchGameView:
        case Resolution::Custom: break;
    }
    width = height = 0;
}

const char* resolutionLabel(Resolution resolution) {
    switch (resolution) {
        case Resolution::MatchGameView: return "Match Game View";
        case Resolution::P480: return "480p (854 x 480)";
        case Resolution::P720: return "720p (1280 x 720)";
        case Resolution::P1080: return "1080p (1920 x 1080)";
        case Resolution::P1440: return "1440p (2560 x 1440)";
        case Resolution::P2160: return "2160p (3840 x 2160)";
        case Resolution::Custom: return "Custom";
    }
    return "Custom";
}

void outputSize(const Settings& settings, int gameWidth, int gameHeight, int maxTextureSize, int& width, int& height) {
    if (settings.resolution == Resolution::MatchGameView) {
        width = gameWidth;
        height = gameHeight;
    } else if (settings.resolution == Resolution::Custom) {
        width = settings.customWidth;
        height = settings.customHeight;
    } else {
        presetSize(settings.resolution, width, height);
    }
    const int limit = maxTextureSize > 0 ? std::min(kMaxSize, maxTextureSize) : kMaxSize;
    width = std::clamp(width, kMinSize, limit);
    height = std::clamp(height, kMinSize, limit);
    // 4:2:0 needs even sizes
    if (settings.kind == Kind::Movie) {
        width -= width % 2;
        height -= height % 2;
    }
}

bool isExr(const Settings& settings) {
    return settings.kind == Kind::ImageSequence && settings.imageFormat == ImageFormat::Exr;
}

int maxFrameRate(Kind kind) {
    return kind == Kind::Movie ? kMaxFrameRate : kMaxSequenceFrameRate;
}

int gameRate(const Settings& settings) {
    return settings.frameRate * settings.samples;
}

int shutterSamples(const Settings& settings) {
    return std::clamp((int)std::lround((float)settings.samples * settings.shutter), 1, std::max(settings.samples, 1));
}

void jitterOffset(int sample, int averaged, float& x, float& y) {
    // the Halton points of bases 2 and 3: any number of them covers the pixel evenly
    const auto halton = [](int index, int base) {
        double value = 0.0, part = 1.0;
        for (; index > 0; index /= base) {
            part /= base;
            value += part * (index % base);
        }
        return value;
    };
    double meanX = 0.0, meanY = 0.0;
    for (int i = 1; i <= averaged; i++) {
        meanX += halton(i, 2) / averaged;
        meanY += halton(i, 3) / averaged;
    }
    x = (float)(halton(sample + 1, 2) - meanX);
    y = (float)(halton(sample + 1, 3) - meanY);
}

size_t queueLimit(const Settings& settings, int width, int height) {
    const size_t frame = (size_t)std::max(width, 1) * (size_t)std::max(height, 1) * (isExr(settings) ? 8 : 4);
    return std::clamp<size_t>(kQueueBytes / frame, 2, kQueueFrames);
}

void frameRange(const Settings& settings, int64_t& first, int64_t& last) {
    switch (settings.mode) {
        case Mode::Manual:
            first = 0;
            last = -1;
            return;
        case Mode::SingleFrame:
            first = last = std::max(0, settings.singleFrame);
            return;
        case Mode::FrameInterval:
            first = std::max(0, settings.frameStart);
            last = std::max<int64_t>(first, settings.frameEnd);
            return;
        case Mode::TimeInterval: {
            // the frames whose time k / fps lies in [timeStart, timeEnd)
            const double fps = std::clamp(settings.frameRate, kMinFrameRate, maxFrameRate(settings.kind));
            first = (int64_t)std::ceil(std::max(0.0f, settings.timeStart) * fps - 1e-9);
            last = std::max<int64_t>(first, (int64_t)std::ceil(std::max(settings.timeStart, settings.timeEnd) * fps - 1e-9) - 1);
            return;
        }
    }
    first = 0;
    last = -1;
}

std::string expandName(const std::string& pattern, const NameContext& c) {
    char take[16], frame[24], resolution[32];
    std::snprintf(take, sizeof(take), "%03d", c.take);
    std::snprintf(frame, sizeof(frame), "%04lld", (long long)std::max<int64_t>(c.frame, 0));
    std::snprintf(resolution, sizeof(resolution), "%dx%d", c.width, c.height);
    std::string name = replaceAll(pattern, "<Scene>", c.scene.empty() ? "Scene" : c.scene);
    name = replaceAll(name, "<Take>", take);
    name = replaceAll(name, "<Date>", c.date);
    name = replaceAll(name, "<Time>", c.time);
    name = replaceAll(name, "<Resolution>", resolution);
    name = replaceAll(name, "<Frame>", c.frame >= 0 ? frame : "");
    return name;
}

fs::path outputFolder(const Settings& settings, const fs::path& projectPath) {
    const fs::path folder = settings.outputFolder.empty() ? fs::path("Recordings") : fs::path(settings.outputFolder);
    return folder.is_absolute() ? folder : projectPath / folder;
}

fs::path outputFile(const Settings& settings, const fs::path& projectPath, const NameContext& context) {
    const bool movie = settings.kind == Kind::Movie;
    const std::string name = expandName(movie ? settings.movieName : settings.sequenceName, context);
    const char* extension = movie ? (settings.format == Format::Mov ? ".mov" : ".mp4") : (isExr(settings) ? ".exr" : ".png");
    return outputFolder(settings, projectPath) / fs::path(name + extension);
}

std::vector<std::string> parseEncoders(const std::string& output) {
    // lines " V....D libx264              libx264 H.264 / AVC ..." after the "------" line
    std::vector<std::string> names;
    std::istringstream lines(output);
    std::string line;
    bool listed = false;
    while (std::getline(lines, line)) {
        if (line.find("------") != std::string::npos) {
            listed = true;
            continue;
        }
        if (!listed) continue;
        std::istringstream words(line);
        std::string flags, name;
        if (words >> flags >> name && flags.size() == 6) names.push_back(name);
    }
    return names;
}

std::vector<std::string> h264Encoders(const std::vector<std::string>& encoders) {
    std::vector<std::string> present;
    for (const char* name : {"libx264", "h264_videotoolbox", "h264_mf", "h264_nvenc", "h264_qsv", "h264_amf", "libopenh264"}) {
        if (std::find(encoders.begin(), encoders.end(), name) != encoders.end()) present.push_back(name);
    }
    return present;
}

std::string pickH264(const std::vector<std::string>& encoders) {
    const std::vector<std::string> present = h264Encoders(encoders);
    return present.empty() ? std::string() : present.front();
}

bool takesConstantQuality(const std::string& encoder) {
    return encoder == "libx264" || encoder == "h264_nvenc" || encoder == "h264_qsv" || encoder == "h264_amf";
}

bool takesChroma444(const std::string& encoder) {
    return encoder == "libx264" || encoder == "h264_nvenc";
}

std::string chooseH264(const Settings& settings, const std::vector<std::string>& present, std::string& error) {
    const auto those = [&](bool (*can)(const std::string&)) {
        std::string names;
        for (const std::string& name : present) {
            if (!can || can(name)) names += (names.empty() ? "" : ", ") + name;
        }
        return names.empty() ? std::string("none") : names;
    };
    if (settings.encoder != "auto" && std::find(present.begin(), present.end(), settings.encoder) == present.end()) {
        error = "this FFmpeg has no H.264 encoder \"" + settings.encoder + "\". It has: " + those(nullptr);
        return std::string();
    }
    const std::string name = settings.encoder != "auto" ? settings.encoder : (present.empty() ? std::string() : present.front());
    if (settings.constantQuality > 0 && !takesConstantQuality(name)) {
        error = name + " takes no constant quality. Of this FFmpeg's encoders these do: " + those(takesConstantQuality);
        return std::string();
    }
    if (settings.chroma == Chroma::Yuv444 && !takesChroma444(name)) {
        error = name + " encodes no 4:4:4 chroma. Of this FFmpeg's encoders these do: " + those(takesChroma444);
        return std::string();
    }
    return name;
}

bool hasProRes(const std::vector<std::string>& encoders) {
    return std::find(encoders.begin(), encoders.end(), "prores_ks") != encoders.end();
}

namespace {

// movieArguments up to the container
std::vector<std::string> videoArguments(const std::string& encoder, Format format, Quality quality, int width, int height, int frameRate,
                                        int constantQuality, Chroma chroma) {
    std::vector<std::string> args = {"-y", "-hide_banner", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "rgba",
                                     "-s", std::to_string(width) + "x" + std::to_string(height), "-framerate", std::to_string(frameRate),
                                     "-i", "pipe:0"};
    // BT.709, limited range: the conversion matrix and the tags
    const char* pixelFormat = format == Format::Mov ? "yuv422p10le" : (chroma == Chroma::Yuv444 ? "yuv444p" : "yuv420p");
    args.insert(args.end(), {"-vf", std::string("scale=out_color_matrix=bt709:out_range=tv,format=") + pixelFormat});
    if (format == Format::Mov) {
        args.insert(args.end(), {"-c:v", "prores_ks", "-profile:v", "3"});
    } else if (encoder == "libx264") {
        const int crf = constantQuality > 0 ? constantQuality : (quality == Quality::Low ? 28 : (quality == Quality::Medium ? 23 : 18));
        args.insert(args.end(), {"-c:v", "libx264", "-preset", "medium", "-crf", std::to_string(crf)});
    } else if (constantQuality > 0 && takesConstantQuality(encoder)) {
        const std::string value = std::to_string(constantQuality);
        args.insert(args.end(), {"-c:v", encoder});
        if (encoder == "h264_nvenc") args.insert(args.end(), {"-rc", "vbr", "-cq", value, "-b:v", "0"});
        else if (encoder == "h264_qsv") args.insert(args.end(), {"-global_quality", value});
        else args.insert(args.end(), {"-rc", "cqp", "-qp_i", value, "-qp_p", value, "-qp_b", value});
    } else {
        // hardware and other encoders: a bitrate of pixels x fps x {0.05, 0.1, 0.2} bits
        const double bits = quality == Quality::Low ? 0.05 : (quality == Quality::Medium ? 0.1 : 0.2);
        const long long bitrate = (long long)((double)width * (double)height * (double)frameRate * bits);
        args.insert(args.end(), {"-c:v", encoder, "-b:v", std::to_string(bitrate)});
    }
    args.insert(args.end(), {"-pix_fmt", pixelFormat, "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709",
                             "-color_range", "tv"});
    return args;
}

}

std::vector<std::string> movieArguments(const std::string& encoder, Format format, Quality quality, int width, int height,
                                        int frameRate, const fs::path& output, int constantQuality, Chroma chroma) {
    std::vector<std::string> args = videoArguments(encoder, format, quality, width, height, frameRate, constantQuality, chroma);
    if (format == Format::Mp4) args.insert(args.end(), {"-movflags", "+faststart"});
    args.insert(args.end(), {"-f", format == Format::Mov ? "mov" : "mp4"});
    args.push_back(output.string());
    return args;
}

std::vector<std::string> encoderTestArguments(const std::string& encoder, const Settings& settings, int width, int height) {
    std::vector<std::string> args = videoArguments(encoder, Format::Mp4, settings.quality, width, height, settings.frameRate,
                                                   settings.constantQuality, settings.chroma);
    args.insert(args.end(), {"-f", "null", "-"});
    return args;
}

std::vector<std::string> muxArguments(Format format, const fs::path& video, const fs::path& audio, const fs::path& output) {
    std::vector<std::string> args = {"-y", "-hide_banner", "-loglevel", "error", "-i", video.string(), "-i", audio.string(),
                                     "-map", "0:v:0", "-map", "1:a:0", "-c:v", "copy"};
    if (format == Format::Mov) {
        args.insert(args.end(), {"-c:a", "pcm_s16le"});
    } else {
        args.insert(args.end(), {"-c:a", "aac", "-b:a", "192k", "-movflags", "+faststart"});
    }
    args.insert(args.end(), {"-f", format == Format::Mov ? "mov" : "mp4"});
    args.push_back(output.string());
    return args;
}

uint32_t audioFramesOf(int64_t frame, int frameRate, int sampleRate) {
    const auto at = [&](int64_t k) { return (int64_t)std::llround((double)k * (double)sampleRate / (double)frameRate); };
    return (uint32_t)(at(frame + 1) - at(frame));
}

std::vector<std::string> decodeCheckArguments(const fs::path& movie) {
    return {"-hide_banner", "-nostdin", "-v", "error", "-nostats", "-progress", "pipe:1", "-i", movie.string(), "-map", "0:v:0", "-f", "null", "-"};
}

int64_t parseDecodedFrames(const std::string& output) {
    int64_t frames = -1;
    std::istringstream lines(output);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.rfind("frame=", 0) == 0) frames = std::strtoll(line.c_str() + 6, nullptr, 10);
    }
    return frames;
}

fs::path partialPath(const fs::path& output) {
    fs::path name = output.stem();
    name += ".partial";
    name += output.extension();
    return output.parent_path() / name;
}

uint64_t estimateRecordingBytes(const Settings& settings, int width, int height, int64_t frames) {
    const double count = (double)(frames >= 0 ? frames : (int64_t)settings.frameRate * 60);
    const double pixels = (double)width * (double)height * count;
    if (settings.kind == Kind::ImageSequence) {
        // three halves a pixel, ZIP: the noise of their low bits hardly deflates
        if (isExr(settings)) return (uint64_t)(pixels * 6.0 * 0.6);
        // RGBA at PNG's level 3: a game frame deflates to about a third
        return (uint64_t)(pixels * 4.0 * 0.35);
    }
    // bits per pixel: the bitrates of movieArguments' hardware encoders (CRF lands near them), and
    // ProRes 422 HQ's 220 Mb/s at 1080p30
    double bits = settings.format == Format::Mov ? 3.5 : (settings.quality == Quality::Low ? 0.05 : (settings.quality == Quality::Medium ? 0.1 : 0.2));
    // (High is CRF 18, and 6 steps halve the size)
    if (settings.format == Format::Mp4 && settings.constantQuality > 0) bits = 0.2 * std::exp2((18.0 - settings.constantQuality) / 6.0);
    const double video = pixels * bits / 8.0;
    if (!settings.captureAudio) return (uint64_t)video;
    const double seconds = count / (double)std::max(settings.frameRate, 1);
    const double wav = seconds * kAudioRate * kAudioChannels * 2.0;
    const double muxedAudio = settings.format == Format::Mov ? wav : seconds * 192000.0 / 8.0;
    return (uint64_t)(video * 2.0 + wav + muxedAudio);
}

std::string formatSize(uint64_t bytes) {
    constexpr uint64_t kb = 1024, mb = kb * 1024, gb = mb * 1024;
    char text[32];
    if (bytes >= gb) std::snprintf(text, sizeof(text), "%.1f GB", (double)bytes / (double)gb);
    else if (bytes >= mb) std::snprintf(text, sizeof(text), "%llu MB", (unsigned long long)(bytes / mb));
    else std::snprintf(text, sizeof(text), "%llu KB", (unsigned long long)(bytes / kb));
    return text;
}

std::string diskFullReason(uint64_t freeBytes) {
    return "disk full, " + std::to_string(freeBytes / (1024 * 1024)) + " MB free";
}

bool isDiskFullMessage(const std::string& line) {
    for (const char* words : {"No space left", "Disk quota exceeded", "not enough space", "ENOSPC"}) {
        if (line.find(words) != std::string::npos) return true;
    }
    return false;
}

recorder::TestFaults parseTestFaults(const char* text) {
    TestFaults faults;
    if (!text) return faults;
    std::istringstream items(text);
    std::string item;
    while (std::getline(items, item, ',')) {
        const size_t mark = item.find_first_of("@=");
        const std::string name = item.substr(0, mark);
        const int64_t number = mark == std::string::npos ? 0 : std::strtoll(item.c_str() + mark + 1, nullptr, 10);
        if (name == "audio") faults.audioWrite = number;
        else if (name == "audio-header") faults.audioHeader = true;
        else if (name == "video") faults.videoWrite = number;
        else if (name == "encoder-kill") faults.encoderKill = number;
        else if (name == "mux") faults.mux = true;
        else if (name == "png") faults.pngWrite = number;
        else if (name == "publish") faults.publish = true;
        else if (name == "hold-limit") faults.holdLimitMs = number;
        else if (name == "stall-limit") faults.stallLimitMs = number;
        else if (name == "free") faults.freeBytes = number * 1024 * 1024;
    }
    return faults;
}

}  // namespace jasperengine::editor::recorder
