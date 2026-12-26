// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "recorder/RecorderWindow.h"

#include "Out.h"
#include "Platform.h"
#include "SceneSettings.h"
#include "Theme.h"
#include "external/IconsFontAwesome6.h"
#include "recorder/RecorderSession.h"
#include "util/FileDialogs.h"
#include "util/FileUtils.h"
#include "util/Responsive.h"
#include "util/TextFit.h"

#include "imgui.h"

#include <algorithm>
#include <array>
#include <cstdio>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace fs = std::filesystem;

namespace {

    template <typename E>
    bool combo(const char* id, E& value, std::initializer_list<std::pair<E, const char*>> items) {
        const char* preview = "";
        for (const auto& item : items) {
            if (item.first == value) preview = item.second;
        }
        bool changed = false;
        const float width = ImGui::CalcItemWidth();
        const std::string shown = textfit::line(preview, width - ImGui::GetFrameHeight() - ImGui::GetStyle().FramePadding.x * 2.0f);
        if (ImGui::BeginCombo(id, shown.c_str())) {
            for (const auto& item : items) {
                if (ImGui::Selectable(item.second, item.first == value) && item.first != value) {
                    value = item.first;
                    changed = true;
                }
            }
            ImGui::EndCombo();
        } else if (shown != preview) {
            ImGui::SetItemTooltip("%s", preview);
        }
        return changed;
    }

    bool inputText(const char* id, std::string& value) {
        std::array<char, 512> buffer{};
        std::snprintf(buffer.data(), buffer.size(), "%s", value.c_str());
        if (ImGui::InputText(id, buffer.data(), buffer.size())) {
            value = buffer.data();
            return true;
        }
        return false;
    }

}

void RecorderWindow::setProjectPath(const fs::path& path) {
    if (path == projectPath) return;
    projectPath = path;
    current = recorder::Settings();
    std::string error;
    if (!path.empty() && !load(recorder::settingsFile(path), current, error)) Out::warning("Recorder settings: %s", error.c_str());
    saved = current;
}

void RecorderWindow::saveSettings() {
    if (projectPath.empty() || current == saved) return;
    std::string error;
    if (save(recorder::settingsFile(projectPath), current, error)) saved = current;
    else Out::warning("Recorder settings: %s", error.c_str());
}

void RecorderWindow::toggleRecording() {
    recorder::RecorderSession& session = recorder::RecorderSession::get();
    if (session.recording()) {
        session.stop();
        return;
    }
    if (session.active()) return;   // finalising
    std::string error;
    if (!session.start(current, error)) {
        message = error;
        Out::warning("Recorder: %s", error.c_str());
    } else {
        message.clear();
    }
}

void RecorderWindow::show() {
    recorder::RecorderSession& session = recorder::RecorderSession::get();
    // a finished recording: the next Take, the settings saved
    if (session.resultSerial() != seenResult) {
        seenResult = session.resultSerial();
        current.take = std::max(current.take, session.settings().take);
        message = session.lastResult().ok ? "Recorded " + std::to_string(session.lastResult().frames) + " frames to " +
                                                FileUtils::pathToUtf8(session.lastResult().output)
                                          : "Recording failed: " + session.lastResult().error;
    }
    saveSettings();
    if (!windowOpen) return;

    ImGui::SetNextWindowSize(ImVec2(Theme::dpi(420.0f), Theme::dpi(520.0f)), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(WINDOW_NAME, &windowOpen)) {
        ImGui::End();
        return;
    }
    const bool locked = session.active();
    const recorder::FfmpegInfo& ffmpeg = session.ffmpeg();
    const bool movieAvailable = ffmpeg.probed && !ffmpeg.path.empty() && !ffmpeg.h264.empty();

    // the button first: Start Recording / Stop Recording (F10)
    if (session.recording()) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.15f, 0.15f, 1.0f));
        if (ImGui::Button(ICON_FA_STOP " Stop Recording", ImVec2(-FLT_MIN, Theme::dpi(32.0f)))) toggleRecording();
        ImGui::PopStyleColor();
        ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", session.overlayText().c_str());
    } else if (session.state() == recorder::State::Finalising) {
        ImGui::BeginDisabled();
        ImGui::Button("Finalising...", ImVec2(-FLT_MIN, Theme::dpi(32.0f)));
        ImGui::EndDisabled();
    } else {
        const bool blocked = current.kind == recorder::Kind::Movie && !movieAvailable;
        ImGui::BeginDisabled(blocked);
        if (ImGui::Button(ICON_FA_CIRCLE " Start Recording", ImVec2(-FLT_MIN, Theme::dpi(32.0f)))) toggleRecording();
        ImGui::EndDisabled();
        if (blocked && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", !ffmpeg.probed ? "Looking for FFmpeg, which encodes movies" : "Movies need FFmpeg with an H.264 encoder: see FFmpeg below, or record an Image Sequence");
    }
    if (session.audioMuted()) {
        textfit::wrappedColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), ICON_FA_VOLUME_XMARK " The audio is being captured: you hear nothing until it stops.");
    }
    if (locked && !session.startWarningText().empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.8f, 0.3f, 1.0f));
        ImGui::TextWrapped(ICON_FA_TRIANGLE_EXCLAMATION " %s", session.startWarningText().c_str());
        ImGui::PopStyleColor();
    }
    if (!message.empty()) ImGui::TextWrapped("%s", message.c_str());
    ImGui::Separator();

    ImGui::BeginDisabled(locked);
    {
        responsive::Form form(9.5f, 11.0f);
        auto row = [&form](const char* label, const char* tooltip = nullptr, float reserve = 0.0f) { form.row(label, tooltip, reserve); };
        // a checkbox beside its name, whichever side: never a line of its own
        auto checkRow = [&form](const char* label, const char* id, bool* value, const char* tooltip) {
            if (form.isStacked()) {
                ImGui::Checkbox((std::string(label) + id).c_str(), value);
                ImGui::SetItemTooltip("%s", tooltip);
            } else {
                form.row(label, tooltip);
                ImGui::Checkbox(id, value);
            }
        };
        row("Recorder");
        combo("##kind", current.kind, {{recorder::Kind::ImageSequence, "Image Sequence"}, {recorder::Kind::Movie, "Movie"}});
        row("Capture");
        ImGui::TextUnformatted("Game View");
        row("Shadow Debug View", "What the lit surfaces of the recorded Game view show, as the Scene view's (not saved)");
        combo("##shadowDebugView", current.shadowDebugView,
              {{static_cast<int>(ShadowDebugView::NONE), "None"}, {static_cast<int>(ShadowDebugView::CASCADES), "Cascades"},
               {static_cast<int>(ShadowDebugView::SHADOW_FACTOR), "Shadow Factor"}, {static_cast<int>(ShadowDebugView::TEXEL_DENSITY), "Texel Density"},
               {static_cast<int>(ShadowDebugView::CACHE), "Cache"}});
        row("Output Resolution");
        combo("##resolution", current.resolution,
              {{recorder::Resolution::MatchGameView, recorder::resolutionLabel(recorder::Resolution::MatchGameView)}, {recorder::Resolution::P480, resolutionLabel(recorder::Resolution::P480)},
               {recorder::Resolution::P720, resolutionLabel(recorder::Resolution::P720)}, {recorder::Resolution::P1080, resolutionLabel(recorder::Resolution::P1080)},
               {recorder::Resolution::P1440, resolutionLabel(recorder::Resolution::P1440)}, {recorder::Resolution::P2160, resolutionLabel(recorder::Resolution::P2160)},
               {recorder::Resolution::Custom, resolutionLabel(recorder::Resolution::Custom)}});
        if (current.resolution == recorder::Resolution::Custom) {
            row("Width x Height", "16 to 8192 (even for movies)");
            int size[2] = {current.customWidth, current.customHeight};
            if (ImGui::InputInt2("##customSize", size)) {
                current.customWidth = std::clamp(size[0], recorder::kMinSize, recorder::kMaxSize);
                current.customHeight = std::clamp(size[1], recorder::kMinSize, recorder::kMaxSize);
                if (current.kind == recorder::Kind::Movie) {
                    current.customWidth -= current.customWidth % 2;
                    current.customHeight -= current.customHeight % 2;
                }
            }
        }
        row("Frame Rate", "Constant: the game runs exactly 1/fps per frame while it records");
        int rateChoice = 0;
        static const int kRates[] = {24, 25, 30, 50, 60};
        for (int i = 0; i < 5; i++) {
            if (current.frameRate == kRates[i]) rateChoice = i + 1;
        }
        static const char* const kRateLabels[] = {"Custom", "24", "25", "30", "50", "60"};
        ImGui::SetNextItemWidth(std::min(ImGui::CalcItemWidth(), Theme::dpi(100.0f)));
        if (ImGui::Combo("##frameRate", &rateChoice, kRateLabels, 6) && rateChoice > 0) current.frameRate = kRates[rateChoice - 1];
        if (rateChoice == 0) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::InputInt("##customRate", &current.frameRate)) current.frameRate = std::max(current.frameRate, recorder::kMinFrameRate);
        }
        // (a movie takes fewer than a sequence, so also when the recorder changes)
        current.frameRate = std::min(current.frameRate, recorder::maxFrameRate(current.kind));
        const int maxSamples = std::min(recorder::kMaxSamples, recorder::kMaxGameRate / current.frameRate);
        row("Sub-Frame Samples", "Game frames run and averaged for each frame written: motion blur, and clean edges with Sub-Pixel Jitter. "
                                 "A take runs this many times as long, and scripts update this many times as often. 1: off");
        if (ImGui::InputInt("##samples", &current.samples)) current.samples = std::max(1, current.samples);
        current.samples = std::min(current.samples, maxSamples);
        if (current.samples > 1) {
            row("Shutter", "The part of each frame that is averaged, from its start: 0.5 is a film camera's 180 degrees");
            ImGui::SliderFloat("##shutter", &current.shutter, recorder::kMinShutter, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            checkRow("Sub-Pixel Jitter", "##subPixelJitter", &current.subPixelJitter,
                     "Each sub-frame looks through another point of the pixel: antialiases every edge, textures and shadows too");
        }
        row("Recording Mode");
        combo("##mode", current.mode,
              {{recorder::Mode::Manual, "Manual"}, {recorder::Mode::SingleFrame, "Single Frame"}, {recorder::Mode::FrameInterval, "Frame Interval"}, {recorder::Mode::TimeInterval, "Time Interval"}});
        if (current.mode == recorder::Mode::SingleFrame) {
            row("Frame", "Frame 0 is the first game frame after Play starts");
            if (ImGui::InputInt("##singleFrame", &current.singleFrame)) current.singleFrame = std::max(0, current.singleFrame);
        } else if (current.mode == recorder::Mode::FrameInterval) {
            row("Frames", "First and last, both recorded");
            int frames[2] = {current.frameStart, current.frameEnd};
            if (ImGui::InputInt2("##frames", frames)) {
                current.frameStart = std::max(0, frames[0]);
                current.frameEnd = std::max(current.frameStart, frames[1]);
            }
        } else if (current.mode == recorder::Mode::TimeInterval) {
            row("Seconds", "From and to, in game seconds");
            float times[2] = {current.timeStart, current.timeEnd};
            if (ImGui::InputFloat2("##times", times, "%.2f")) {
                current.timeStart = std::max(0.0f, times[0]);
                current.timeEnd = std::max(current.timeStart, times[1]);
            }
        }
        checkRow("Exit Play Mode", "##exitPlay", &current.exitPlayMode, "Stop Play when the recording ends");
        checkRow("Record on Play", "##recordOnPlay", &current.recordOnPlay, "Start recording whenever Play starts");

        if (current.kind == recorder::Kind::ImageSequence) {
            row("Format", "PNG: the Game view as it looks. EXR: its scene in linear half float, highlights kept, before exposure, "
                          "tone mapping and post-processing, without overlay UI documents");
            combo("##imageFormat", current.imageFormat, {{recorder::ImageFormat::Png, "PNG"}, {recorder::ImageFormat::Exr, "EXR (Linear, 16-bit Float)"}});
        }
        if (current.kind == recorder::Kind::Movie) {
            row("Format");
            recorder::Format format = current.format;
            std::initializer_list<std::pair<recorder::Format, const char*>> formats = {{recorder::Format::Mp4, "MP4 (H.264)"}, {recorder::Format::Mov, "MOV (ProRes 422 HQ)"}};
            if (combo("##format", format, formats)) {
                if (format == recorder::Format::Mov && !ffmpeg.proRes) message = "MOV needs FFmpeg with prores_ks.";
                else current.format = format;
            }
            const bool h264 = current.format == recorder::Format::Mp4;
            if (h264 && movieAvailable) {
                row("Encoder", "Auto takes the first this FFmpeg has. One chosen here records or fails: another never replaces it");
                const auto label = [&](const std::string& name) {
                    if (name == "auto") return "Auto (" + ffmpeg.h264 + ")";
                    const bool present = std::find(ffmpeg.h264Encoders.begin(), ffmpeg.h264Encoders.end(), name) != ffmpeg.h264Encoders.end();
                    return present ? name : name + " (not in this FFmpeg)";
                };
                if (ImGui::BeginCombo("##encoder", label(current.encoder).c_str())) {
                    if (ImGui::Selectable(label("auto").c_str(), current.encoder == "auto")) current.encoder = "auto";
                    for (const std::string& name : ffmpeg.h264Encoders) {
                        if (ImGui::Selectable(name.c_str(), current.encoder == name)) current.encoder = name;
                    }
                    ImGui::EndCombo();
                }
            }
            row("Quality");
            ImGui::BeginDisabled(h264 && current.constantQuality > 0);
            combo("##quality", current.quality, {{recorder::Quality::Low, "Low"}, {recorder::Quality::Medium, "Medium"}, {recorder::Quality::High, "High"}});
            ImGui::EndDisabled();
            if (h264) {
                row("Constant Quality", "The encoder's CRF / CQ in place of Quality: 1 (best, largest) to 51. 0: Quality");
                ImGui::SliderInt("##constantQuality", &current.constantQuality, 0, recorder::kMaxConstantQuality,
                                 current.constantQuality == 0 ? "From Quality" : "%d", ImGuiSliderFlags_AlwaysClamp);
                row("Chroma", "4:4:4 keeps the colour of thin lines and text; many players and phones show only 4:2:0");
                combo("##chroma", current.chroma, {{recorder::Chroma::Yuv420, "4:2:0"}, {recorder::Chroma::Yuv444, "4:4:4"}});
            }
            checkRow("Capture Audio", "##captureAudio", &current.captureAudio, "Mixed offline in step with the frames: you hear nothing while it records; the recording must start with Play");
            row("FFmpeg");
            if (!ffmpeg.probed) {
                ImGui::TextDisabled("Looking for FFmpeg...");
            } else if (movieAvailable) {
                textfit::wrappedDisabled((h264 ? ffmpeg.path : "prores_ks (" + ffmpeg.path + ")").c_str());
            } else {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.6f, 0.3f, 1.0f));
                ImGui::TextWrapped("Movie is not available: %s", ffmpeg.why.c_str());
                ImGui::PopStyleColor();
                if (ImGui::SmallButton("Open Preferences...") && openPreferences) openPreferences();
                textfit::flowNext(textfit::buttonWidth("Look Again"), ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x);
                if (ImGui::SmallButton("Look Again")) session.refreshFfmpeg();
            }
        }

        // the button is an icon where the path needs its room
        const char* browse = ImGui::GetContentRegionAvail().x > responsive::em(26.0f) ? "Browse...##recorderFolder" : ICON_FA_FOLDER_OPEN "##recorderFolder";
        row("Output Folder", "Relative to the project, or absolute. Takes outside Recordings/ are assets unless their folder is in Excluded Folders",
            textfit::buttonWidth(browse) + ImGui::GetStyle().ItemSpacing.x);
        inputText("##folder", current.outputFolder);
        ImGui::SetItemTooltip("%s", current.outputFolder.c_str());
        ImGui::SameLine();
        if (ImGui::Button(browse)) {
            const std::string picked = FileDialogs::openFileDialog(FileUtils::pathToUtf8(outputFolder(current, projectPath)), FILE_DIALOG_ALL, true);
            if (!picked.empty()) current.outputFolder = picked;
        }
        ImGui::SetItemTooltip("Choose the output folder");
        row("File Name", "<Scene> <Take> <Date> <Time> <Resolution>, and <Frame> for a sequence");
        inputText("##name", current.kind == recorder::Kind::Movie ? current.movieName : current.sequenceName);
        if (current.kind == recorder::Kind::Movie) {
            checkRow("Overwrite Existing", "##overwrite", &current.overwrite, "Replace a movie of the same name; off, the recording takes \"<name> (2)\"");
        }
        row("Take", "Goes up after each recording");
        if (ImGui::InputInt("##take", &current.take)) current.take = std::max(1, current.take);
    }
    ImGui::EndDisabled();

    // what the next recording writes
    int width = 0, height = 0;
    outputSize(current, 1920, 1080, 0, width, height);
    recorder::NameContext context;
    context.scene = "<Scene>";
    context.take = current.take;
    context.date = "<Date>";
    context.time = "<Time>";
    context.width = width;
    context.height = height;
    context.frame = current.kind == recorder::Kind::ImageSequence ? 0 : -1;
    responsive::pathText(FileUtils::pathToUtf8(outputFile(current, projectPath, context)).c_str(), 0.0f, true);
    if (ImGui::SmallButton("Open Output Folder")) {
        std::error_code ec;
        const fs::path folder = outputFolder(current, projectPath);
        fs::create_directories(folder, ec);
        std::string error;
        if (!Platform::openWithSystemDefault(FileUtils::pathToUtf8(folder), &error)) message = error;
    }
    ImGui::End();
}
