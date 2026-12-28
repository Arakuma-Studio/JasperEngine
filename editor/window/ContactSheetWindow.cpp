// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "ContactSheetWindow.h"
#include "util/Responsive.h"
#include "util/TextFit.h"

#include "Out.h"
#include "Project.h"
#include "Theme.h"
#include "pixelart/PixelProblem.h"
#include "pixelart/RgbaImage.h"
#include "pixelart/fx/ContactSheet.h"
#include "pixelart/fx/EffectCapture.h"
#include "pixelart/lint/EffectLints.h"
#include "util/FileDialogs.h"
#include "util/FileUtils.h"
#include "util/Util.h"
#include "widget/ColorField.h"

#include "imgui.h"
#include "asset/ExcludedFolders.h"
#include "project/ProjectSettings.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace jasperengine::editor {

namespace {

    constexpr pixelart::fx::Backdrop kBackdrops[7] = {pixelart::fx::Backdrop::Checker, pixelart::fx::Backdrop::Dark, pixelart::fx::Backdrop::Light,
                                                      pixelart::fx::Backdrop::Sky, pixelart::fx::Backdrop::Ground, pixelart::fx::Backdrop::Black,
                                                      pixelart::fx::Backdrop::Scene};

    // the backdrop names as the window shows them (Unity-like capitalised words)
    constexpr const char* kBackdropLabels[7] = {"Checker", "Dark", "Light", "Sky", "Ground", "Black", "Scene Colour"};

    constexpr const char* kTargetLabels[4] = {"GameObject", "Animation Clip", "Particles", "Transition"};

    constexpr jasperengine::pixelart::TransitionKind kTransitionKinds[jasperengine::pixelart::kTransitionKindCount] = {
        jasperengine::pixelart::TransitionKind::IRIS, jasperengine::pixelart::TransitionKind::BLINDS, jasperengine::pixelart::TransitionKind::SLASH,
        jasperengine::pixelart::TransitionKind::PIXEL_DISSOLVE, jasperengine::pixelart::TransitionKind::CRT_OFF,
        jasperengine::pixelart::TransitionKind::BURN_AWAY, jasperengine::pixelart::TransitionKind::FADE};
    constexpr const char* kTransitionLabels[jasperengine::pixelart::kTransitionKindCount] = {"Iris", "Blinds", "Slash", "Pixel Dissolve", "CRT Off",
                                                                                              "Burn Away", "Fade"};
    constexpr const char* kPhaseLabels[3] = {"Play", "Cover", "Reveal"};
    constexpr const char* kShapeLabels[3] = {"Circle", "Diamond", "Square"};
    constexpr const char* kEaseLabels[4] = {"Linear", "In", "Out", "In Out"};

    // a field with its label on the right, in the row's flow: up to `wanted` wide, less where the
    // window is narrower than it
    void nextField(responsive::Flow& row, float wanted, const char* label) {
        const float text = ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(label, nullptr, true).x;
        const float field = std::max(row.fieldWidth(wanted + text) - text, Theme::dpi(40.0f));
        row.next(field + text);
        ImGui::SetNextItemWidth(field);
    }

    // a combo over labels; the picked index in `index`
    void labelCombo(responsive::Flow& row, const char* label, int& index, const char* const* labels, int count) {
        nextField(row, Theme::dpi(130.0f), label);
        if (ImGui::BeginCombo(label, labels[index])) {
            for (int i = 0; i < count; i++) {
                const bool selected = i == index;
                if (ImGui::Selectable(labels[i], selected)) index = i;
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
    }

    // a combo over project files, shown by file name; the picked path in `path`
    void fileCombo(responsive::Flow& row, const char* label, std::string& path, const std::vector<std::string>& files, const char* empty) {
        namespace fs = std::filesystem;
        const std::string shown = path.empty() ? std::string(files.empty() ? empty : "(pick one)") : FileUtils::pathToUtf8(fs::path(path).filename());
        nextField(row, Theme::dpi(220.0f), label);
        if (ImGui::BeginCombo(label, textfit::line(shown, ImGui::CalcItemWidth() - ImGui::GetFrameHeight() - ImGui::GetStyle().FramePadding.x * 2.0f).c_str())) {
            for (const std::string& file : files) {
                const bool selected = file == path;
                if (ImGui::Selectable(FileUtils::pathToUtf8(fs::path(file).filename()).c_str(), selected)) path = file;
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", file.c_str());
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
    }

}

ContactSheetWindow::ContactSheetWindow(Project* project) : project(project) {}

ContactSheetWindow::~ContactSheetWindow() {
    if (running) running->cancel();
    image.retire(retired);
    for (Texture& old : retired) old.destroy();
}

void ContactSheetWindow::open(uint32_t scene, Entity target) {
    sceneId = scene;
    entity = target;
    windowOpen = true;
    notice.clear();
    transition = jasperengine::pixelart::TransitionOptions::fromDefaults();
    scanTargetFiles();
}

void ContactSheetWindow::scanTargetFiles() {
    namespace fs = std::filesystem;
    clipFiles.clear();
    particleFiles.clear();
    std::error_code ec;
    for (fs::recursive_directory_iterator it(project->getAssetsPath(), ec), end; it != end && !ec; it.increment(ec)) {
        if (ExcludedFolders::isExcluded(it->path())) { it.disable_recursion_pending(); continue; }
        if (!it->is_regular_file(ec)) continue;
        const fs::path file = it->path();
        if (file.extension() == ".anim") {
            clipFiles.push_back(fs::relative(file, project->getProjectPath(), ec).generic_string());
        } else if (Util::isParticleEffectFile(file.string())) {
            particleFiles.push_back(project->normalizeToAssetsRelative(file).generic_string());
        }
    }
    std::sort(clipFiles.begin(), clipFiles.end());
    std::sort(particleFiles.begin(), particleFiles.end());
}

std::string ContactSheetWindow::sheetName() const {
    namespace fs = std::filesystem;
    const SceneProject* scene = project->getScene(sceneId);
    switch (targetKind) {
        case TargetKind::Particles: return particlesPath.empty() ? std::string("Particles") : FileUtils::pathToUtf8(fs::path(particlesPath).stem());
        case TargetKind::Transition: return std::string(kTransitionLabels[std::find(kTransitionKinds, kTransitionKinds + jasperengine::pixelart::kTransitionKindCount, transitionKind) - kTransitionKinds]) + " Transition";
        default: return scene && scene->scene ? scene->scene->getEntityName(entity) : std::string("Contact Sheet");
    }
}

void ContactSheetWindow::capture() {
    if (pixelart::fx::EffectCapture::anyRunning()) {
        notice = "Another capture is running: wait for it to end, then capture again.";
        noticeIsError = true;
        return;
    }
    SceneProject* scene = project->getScene(sceneId);
    std::string error;
    std::unique_ptr<pixelart::fx::CaptureTarget> target;
    const bool hasGameObject = targetKind == TargetKind::GameObject || targetKind == TargetKind::Clip;
    if (hasGameObject) {
        target = pixelart::fx::makeEntityTarget(project, scene, entity, targetKind == TargetKind::Clip ? clipPath : std::string(), error);
    } else if (targetKind == TargetKind::Particles) {
        target = pixelart::fx::makeParticlesTarget(project, particlesPath, error);
    } else {
        jasperengine::pixelart::TransitionOptions options = transition;
        // no Pixel Perfect Camera draws a capture: pixel size 0 is one screen pixel per art pixel
        options.pixelSize = std::max(options.pixelSize, 1);
        const pixelart::fx::CaptureTransitionPhase phases[3] = {pixelart::fx::CaptureTransitionPhase::Play, pixelart::fx::CaptureTransitionPhase::Cover,
                                                                 pixelart::fx::CaptureTransitionPhase::Reveal};
        target = pixelart::fx::makeTransitionTarget(transitionKind, options, phases[std::clamp(transitionPhase, 0, 2)],
                                                    std::clamp((double)duration, 1.0 / 60.0, 60.0), artWidth, artHeight);
    }
    if (!target) {
        notice = "Can't capture: " + error + ".";
        noticeIsError = true;
        return;
    }
    if (!pixelart::fx::captureFitsLimits(*target, std::clamp(frames, 1, 64), error)) {
        notice = "Can't capture: " + error + ". Lower the Art Width, Art Height or Pixel Size, or the Frames.";
        noticeIsError = true;
        return;
    }
    pixelart::fx::CaptureSettings settings;
    const bool useSceneMode = sceneMode && hasGameObject;
    settings.mode = useSceneMode ? pixelart::fx::CaptureMode::Scene : pixelart::fx::CaptureMode::Isolated;
    settings.duration = std::clamp((double)duration, 1.0 / 60.0, 60.0);
    settings.loop = loop;
    settings.times = pixelart::fx::sheetTimes(std::clamp(frames, 1, 64), settings.duration, loop);
    settings.lints = lints;
    settings.project = project;
    settings.pixelsPerUnit = std::max(1, project->settings().getPixelsPerUnit());
    if (useSceneMode && project->getPlaySessionSceneId() != NULL_PROJECT_SCENE) {
        notice = "Scene mode captures a stopped scene here; in Play, use capture_contact_sheet (it steps the paused game).";
        noticeIsError = true;
        return;
    }
    running = std::make_shared<pixelart::fx::EffectCapture>(settings, std::move(target));
    running->start();
    notice = "Capturing...";
    noticeIsError = false;
}

void ContactSheetWindow::collect() {
    if (!running || !running->isFinished()) return;
    std::shared_ptr<pixelart::fx::EffectCapture> done = std::move(running);
    if (done->isFailed()) {
        notice = done->getError();
        noticeIsError = true;
        return;
    }
    pixelart::fx::SheetSettings settings;
    settings.scale = scale;
    settings.maxWidth = 1024;
    settings.backdrops.clear();
    for (int i = 0; i < 7; i++) {
        if (backdrops[i]) settings.backdrops.push_back(kBackdrops[i]);
    }
    if (settings.backdrops.empty()) settings.backdrops.push_back(pixelart::fx::Backdrop::Checker);
    sheet = pixelart::fx::composeCapture(done->getOutput(), settings);
    report = pixelart::fx::lintCapture(done->getOutput(), done->getSettings());
    verdict = done->getSettings().lints ? pixelart::verdictName(pixelart::lint::effectVerdict(report)) : "";
    pixelart::RgbaImage rgba(sheet.width(), sheet.height());
    for (int y = 0; y < sheet.height(); y++) {
        for (int x = 0; x < sheet.width(); x++) {
            const pixelart::PixelRgba p = sheet.at(x, y);
            rgba.set(x, y, jasperengine::pixelart::Rgba8{p[0], p[1], p[2], p[3]});
        }
    }
    image.upload(rgba, retired);
    notice = std::to_string(done->getOutput().frames.size()) + " frames of " + done->getTarget().label() + ".";
    noticeIsError = false;
}

void ContactSheetWindow::saveAs() {
    if (sheet.empty()) return;
    const std::string chosen = FileDialogs::saveFileDialog(project->getAssetsPath().string(), sheetName() + " Contact Sheet.png", "PNG image", "png");
    if (chosen.empty()) return;
    std::filesystem::path target = FileUtils::pathFromUtf8(chosen);
    if (target.extension() != ".png") target += ".png";
    std::string error;
    if (!PaletteWindow::writeFiles(project, {{target, sheet.encodePng()}}, "Contact Sheet (" + FileUtils::pathToUtf8(target.filename()) + ")", "", error)) {
        notice = error;
        noticeIsError = true;
        Out::error("Contact Sheet: %s", error.c_str());
        return;
    }
    notice = "Saved " + FileUtils::pathToUtf8(target.filename()) + ".";
    noticeIsError = false;
}

void ContactSheetWindow::drawTargetRow(bool& canCapture) {
    SceneProject* scene = project->getScene(sceneId);
    const bool gameObject = scene && scene->scene && scene->scene->isEntityCreated(entity);
    const char* preview = kTargetLabels[(int)targetKind];
    responsive::Flow row;
    nextField(row, Theme::dpi(150.0f), "Target");
    if (ImGui::BeginCombo("Target##cs_target", preview)) {
        for (int i = 0; i < 4; i++) {
            if (ImGui::Selectable(kTargetLabels[i], i == (int)targetKind)) {
                targetKind = (TargetKind)i;
                scanTargetFiles();
            }
        }
        ImGui::EndCombo();
    }
    const std::string owner = gameObject ? scene->scene->getEntityName(entity) : std::string();
    const auto note = [&row](const std::string& text) {
        row.nextText(text.c_str());
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        textfit::text(text.c_str());
        ImGui::PopStyleColor();
    };
    switch (targetKind) {
        case TargetKind::GameObject:
            note("GameObject: " + (gameObject ? owner : std::string("(none)")));
            canCapture = gameObject;
            break;
        case TargetKind::Clip:
            note("On " + (gameObject ? owner : std::string("(no GameObject)")));
            fileCombo(row, "Clip##cs_clip", clipPath, clipFiles, "(no .anim in the project)");
            canCapture = gameObject && !clipPath.empty();
            break;
        case TargetKind::Particles:
            fileCombo(row, "Effect##cs_particles", particlesPath, particleFiles, "(no .particles in the project)");
            canCapture = !particlesPath.empty();
            break;
        case TargetKind::Transition:
            // a line of its own: beside the list it wrapped in what was left of the row
            textfit::wrappedDisabled("The Project Settings' transition defaults, drawn over transparent black.");
            canCapture = true;
            drawTransitionOptions();
            break;
    }
}

void ContactSheetWindow::drawTransitionOptions() {
    using namespace jasperengine::pixelart;
    responsive::Flow row;
    const float brief = Theme::dpi(90.0f);
    int kind = (int)(std::find(kTransitionKinds, kTransitionKinds + kTransitionKindCount, transitionKind) - kTransitionKinds);
    labelCombo(row, "Kind##cs_transition_kind", kind, kTransitionLabels, kTransitionKindCount);
    transitionKind = kTransitionKinds[kind];
    labelCombo(row, "Phase##cs_transition_phase", transitionPhase, kPhaseLabels, 3);
    int ease = (int)transition.ease;
    labelCombo(row, "Ease##cs_transition_ease", ease, kEaseLabels, 4);
    transition.ease = (TransitionEase)ease;

    row.next(ImGui::CalcTextSize("Colour").x + ImGui::GetStyle().ItemSpacing.x + Theme::dpi(60.0f));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Colour");
    ImGui::SameLine();
    Vector4 ink = transition.ink;
    ui::ColorFieldOptions colourOptions;
    colourOptions.alpha = false;
    colourOptions.linearStorage = false;   // the transition's ink is sRGB as picked
    colourOptions.label = "Transition Colour";
    colourOptions.width = Theme::dpi(60.0f);
    if (ui::colorField("##cs_transition_colour", ink, colourOptions) != ui::EditPhase::None) transition.ink = Vector4(ink.x, ink.y, ink.z, 1.0f);
    nextField(row, Theme::dpi(120.0f), "Ramp##cs_transition_ramp");
    char ramp[256];
    std::snprintf(ramp, sizeof(ramp), "%s", transition.ramp.c_str());
    if (ImGui::InputText("Ramp##cs_transition_ramp", ramp, sizeof(ramp))) transition.ramp = ramp;
    ImGui::SetItemTooltip("A ramp name or a <palette>.palette#ramp:<name> path; empty: the built-in ember ramp");
    nextField(row, brief, "Rim##cs_transition_rim");
    ImGui::SliderInt("Rim##cs_transition_rim", &transition.rim, 0, kTransitionMaxRim);
    nextField(row, brief, "Glow##cs_transition_glow");
    ImGui::SliderFloat("Glow##cs_transition_glow", &transition.glow, 0.0f, 1.0f, "%.2f");

    nextField(row, brief, "Pixel Size##cs_transition_pixel_size");
    ImGui::SliderInt("Pixel Size##cs_transition_pixel_size", &transition.pixelSize, 0, 16, transition.pixelSize == 0 ? "Auto" : "%d");
    nextField(row, brief, "Art Width##cs_transition_width");
    ImGui::InputInt("Art Width##cs_transition_width", &artWidth, 0, 0);
    artWidth = std::clamp(artWidth, 8, 1024);
    nextField(row, brief, "Art Height##cs_transition_height");
    ImGui::InputInt("Art Height##cs_transition_height", &artHeight, 0, 0);
    artHeight = std::clamp(artHeight, 8, 1024);
    nextField(row, brief, "Seed##cs_transition_seed");
    int seed = (int)transition.seed;
    if (ImGui::InputInt("Seed##cs_transition_seed", &seed, 0, 0)) transition.seed = (uint32_t)std::max(seed, 0);

    if (transitionKind == TransitionKind::IRIS) {
        int shape = (int)transition.shape;
        labelCombo(row, "Shape##cs_transition_shape", shape, kShapeLabels, 3);
        transition.shape = (IrisShape)shape;
        float center[2] = {transition.center.x, transition.center.y};
        nextField(row, Theme::dpi(160.0f), "Centre##cs_transition_center");
        if (ImGui::DragFloat2("Centre##cs_transition_center", center, 0.01f, 0.0f, 1.0f, "%.2f")) transition.center = Vector2(center[0], center[1]);
    } else if (transitionKind == TransitionKind::BLINDS) {
        nextField(row, brief, "Count##cs_transition_count");
        ImGui::SliderInt("Count##cs_transition_count", &transition.count, 1, 64);
        row.nextCheckbox("Vertical");
        ImGui::Checkbox("Vertical##cs_transition_vertical", &transition.vertical);
    } else if (transitionKind == TransitionKind::SLASH) {
        nextField(row, brief, "Angle##cs_transition_angle");
        ImGui::DragFloat("Angle##cs_transition_angle", &transition.angle, 1.0f, -360.0f, 360.0f, "%.0f°");
    } else if (transitionKind == TransitionKind::PIXEL_DISSOLVE) {
        nextField(row, brief, "Cell##cs_transition_cell");
        ImGui::SliderInt("Cell##cs_transition_cell", &transition.cell, 1, 256);
    } else if (transitionKind == TransitionKind::FADE) {
        row.nextCheckbox("Through Ramp");
        ImGui::Checkbox("Through Ramp##cs_transition_through_ramp", &transition.throughRamp);
    }
    if (transitionPhase == 0) {
        nextField(row, brief, "Hold##cs_transition_hold");
        // below 0: 10 % of the duration (TransitionOptions::hold)
        ImGui::DragFloat("Hold##cs_transition_hold", &transition.hold, 0.01f, -1.0f, 60.0f, transition.hold < 0.0f ? "Auto" : "%.2f s");
    }
}

void ContactSheetWindow::show() {
    for (Texture& old : retired) old.destroy();
    retired.clear();
    if (!windowOpen) return;
    collect();
    ImGui::SetNextWindowSize(ImVec2(Theme::dpi(720.0f), Theme::dpi(560.0f)), ImGuiCond_FirstUseEver);
    bool keepOpen = true;
    if (ImGui::Begin("Contact Sheet###ContactSheetWindow", &keepOpen, ImGuiWindowFlags_NoCollapse)) {
        bool valid = false;
        // the target and its options over the buttons and the sheet, all three always in view: a long form (a
        // transition's) scrolls by itself instead of pushing the captured sheet under the window's edge
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, std::max(responsive::em(8.0f), std::floor(ImGui::GetContentRegionAvail().y * 0.45f))));
        ImGui::BeginChild("##cs_form", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY);
        drawTargetRow(valid);
        responsive::Flow timing;
        nextField(timing, Theme::dpi(120.0f), "Frames");
        ImGui::SliderInt("Frames##cs_frames", &frames, 1, 64);
        nextField(timing, Theme::dpi(120.0f), "Duration");
        ImGui::DragFloat("Duration##cs_duration", &duration, 0.01f, 1.0f / 60.0f, 60.0f, "%.2f s");
        timing.nextCheckbox("Loop");
        ImGui::Checkbox("Loop##cs_loop", &loop);
        nextField(timing, Theme::dpi(110.0f), "Scale");
        ImGui::SliderInt("Scale##cs_scale", &scale, 0, 16, scale == 0 ? "Auto" : "x%d");
        responsive::Flow behind;
        behind.nextText("Backdrops");
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Backdrops");
        for (int i = 0; i < 7; i++) {
            behind.nextCheckbox(kBackdropLabels[i]);
            ImGui::Checkbox((std::string(kBackdropLabels[i]) + "##cs_backdrop" + std::to_string(i)).c_str(), &backdrops[i]);
        }
        ImGui::EndChild();
        responsive::Flow actions;
        actions.nextCheckbox("Scene Mode");
        // a .particles asset or a transition has no scene of its own to show
        ImGui::BeginDisabled(targetKind == TargetKind::Particles || targetKind == TargetKind::Transition);
        ImGui::Checkbox("Scene Mode##cs_scene", &sceneMode);
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("Through the scene's camera, the whole scene; off: the target alone on the backdrops");
        actions.nextCheckbox("Lints");
        ImGui::Checkbox("Lints##cs_lints", &lints);
        ImGui::SetItemTooltip("Spill, one-shot end, loop seam, determinism, flicker, palette, partial alpha and frame cost checks");
        actions.nextButton("Capture");
        const bool canCapture = valid && running == nullptr;
        ImGui::BeginDisabled(!canCapture);
        if (canCapture) ImGui::PushStyleColor(ImGuiCol_Button, Theme::Colors::Selection);
        const bool pressed = ImGui::Button("Capture##cs_capture");
        if (canCapture) ImGui::PopStyleColor();
        ImGui::EndDisabled();
        if (!canCapture && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip(running ? "Capturing..." : targetKind == TargetKind::Particles ? "Pick an effect first"
                              : targetKind == TargetKind::Clip ? "Select a GameObject and pick a clip first" : "Select a GameObject first");
        }
        if (pressed) capture();
        actions.nextButton("Save As...");
        ImGui::BeginDisabled(sheet.empty());
        if (ImGui::Button("Save As...##cs_save")) saveAs();
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip(sheet.empty() ? "Capture a sheet first" : "Write the sheet as a PNG (one undo step)");
        }
        if (!notice.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, noticeIsError ? Theme::Colors::ErrorText : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextWrapped("%s", notice.c_str());
            ImGui::PopStyleColor();
        }
        if (image.valid()) {
            // the sheet first; its checks take what is left under it
            const float room = ImGui::GetContentRegionAvail().y;
            const float whole = (float)image.height + ImGui::GetStyle().ScrollbarSize;
            const float height = report.results.empty() ? std::max(room, std::min(whole, responsive::em(8.0f)))
                                                        : std::min(whole, std::max(std::floor(room * 0.6f), responsive::em(8.0f)));
            if (ImGui::BeginChild("##cs_image", ImVec2(0.0f, height), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar)) {
                ImGui::Image(image.imguiId(), ImVec2((float)image.width, (float)image.height));
            }
            ImGui::EndChild();
        }
        if (!report.results.empty()) {
            ImGui::BeginChild("##cs_report", ImVec2(0.0f, std::max(ImGui::GetContentRegionAvail().y, responsive::em(5.0f))));
            ImGui::Text("Verdict: %s", verdict.c_str());
            // under this width the messages had a letter per line: each check reads as a line and its message
            if (ImGui::GetContentRegionAvail().x > responsive::em(38.0f)) {
                if (ImGui::BeginTable("##cs_checks", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit)) {
                    ImGui::TableSetupColumn("Check");
                    ImGui::TableSetupColumn("Status");
                    ImGui::TableSetupColumn("Measured");
                    ImGui::TableSetupColumn("Threshold");
                    ImGui::TableSetupColumn("Message", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableHeadersRow();
                    for (const pixelart::lint::LintResult& r : report.results) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::TextUnformatted(r.id.c_str());
                        ImGui::TableNextColumn();
                        ImGui::TextUnformatted(pixelart::lint::lintStatusName(r.status));
                        ImGui::TableNextColumn();
                        if (r.status != pixelart::lint::LintStatus::Skip) ImGui::Text("%g", r.measured);
                        ImGui::TableNextColumn();
                        if (r.status != pixelart::lint::LintStatus::Skip) ImGui::Text("%g", r.threshold);
                        ImGui::TableNextColumn();
                        ImGui::TextWrapped("%s%s%s", r.message.c_str(), r.fix.empty() ? "" : " Fix: ", r.fix.c_str());
                    }
                    ImGui::EndTable();
                }
            } else {
                for (const pixelart::lint::LintResult& r : report.results) {
                    const bool skipped = r.status == pixelart::lint::LintStatus::Skip;
                    char line[160];
                    if (skipped) std::snprintf(line, sizeof(line), "%s  %s", pixelart::lint::lintStatusName(r.status), r.id.c_str());
                    else std::snprintf(line, sizeof(line), "%s  %s  %g / %g", pixelart::lint::lintStatusName(r.status), r.id.c_str(), r.measured, r.threshold);
                    textfit::text(line);
                    if (r.message.empty() && r.fix.empty()) continue;
                    ImGui::Indent(ImGui::GetFontSize());
                    textfit::wrappedColored(Theme::Colors::SubtleText, (r.message + (r.fix.empty() ? "" : " Fix: " + r.fix)).c_str());
                    ImGui::Unindent(ImGui::GetFontSize());
                }
            }
            ImGui::EndChild();
        }
    }
    ImGui::End();
    if (!keepOpen) windowOpen = false;
}

}
