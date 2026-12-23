// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The Project window's sound commands (spec S36 R19, R27): Import Sound Essentials, Create >
// Placeholder Sound..., and dropping a clip's cached measurements.
#include "ProjectWindow.h"
#include "Theme.h"
#include "EditorModal.h"

#include "Backend.h"
#include "Out.h"
#include "audio/AudioAnalysis.h"
#include "audio/AudioImportSettings.h"
#include "audio/AudioProvenance.h"
#include "audio/BuiltinSoundImport.h"
#include "audio/SoundEssentials.h"
#include "audio/SoundSynth.h"
#include "audio/SoundTypes.h"
#include "command/type/SetAssetMetaCmd.h"
#include "util/FileUtils.h"
#include "util/ProjectFileWrites.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "util/SHA1.h"
#include "util/Util.h"

#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <fstream>
#include <map>
#include <sstream>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace fs = std::filesystem;

namespace {

// the dialog's values, kept between its openings
struct PlaceholderDialog {
    int preset = 0;
    int seed = 1;
    int variations = 1;
    float loudness = 0.0f;  // LUFS; the preset's type's own while useTarget is off
    bool useTarget = false;
    std::string error;
};

// The Loudness Target slider's ends
constexpr float LOUDNESS_MIN = -40.0f;
constexpr float LOUDNESS_MAX = -6.0f;

float presetLoudness(const SoundSynth::Preset& preset) {
    const SoundTypes::SoundType* type = SoundTypes::find(preset.type);
    return std::clamp((float)(type ? type->targetLufs : -18.0), LOUDNESS_MIN, LOUDNESS_MAX);
}

PlaceholderDialog& placeholderDialog() {
    static PlaceholderDialog dialog;
    return dialog;
}

// The file (or <stem>_i for variations) and its .meta, as generate_sound writes them
bool writePlaceholder(Project* project, const fs::path& directory, const std::string& stem, const PlaceholderDialog& dialog, std::string& error) {
    const std::vector<SoundSynth::Preset>& presets = SoundSynth::presets();
    const SoundSynth::Preset& preset = presets[(size_t)std::clamp(dialog.preset, 0, (int)presets.size() - 1)];
    const SoundTypes::SoundType* type = SoundTypes::find(preset.type);
    const double target = dialog.useTarget ? (double)dialog.loudness : (type ? type->targetLufs : -18.0);
    std::vector<WriteFilesCmd::Item> items;
    for (int i = 1; i <= dialog.variations; i++) {
        const fs::path wav = directory / (dialog.variations == 1 ? stem + ".wav" : stem + "_" + std::to_string(i) + ".wav");
        const uint32_t seed = (uint32_t)dialog.seed + (uint32_t)(i - 1);
        SoundSynth::Output output;
        if (!SoundSynth::generate(preset, seed, nlohmann::json::object(), target, output, error)) return false;
        AudioImportSettings settings;
        settings.type = preset.type;
        AudioProvenance provenance;
        provenance.apply({{"licence", AudioProvenance::LICENCE_GENERATED}, {"source", "generate_sound"},
                          {"generator", {{"preset", preset.name}, {"seed", seed}, {"params", nlohmann::json::object()},
                                         {"loudness_lufs", target}, {"version", SoundSynth::VERSION}}}}, error);
        YAML::Node importSection(YAML::NodeType::Map);
        importSection["audioImporter"] = settings.toYaml();
        YAML::Node sections(YAML::NodeType::Map);
        sections["import"] = importSection;
        sections["provenance"] = provenance.toYaml();
        std::string meta;
        if (!clipMetaText(wav, sections, meta, error)) return false;
        items.push_back({wav, output.wav});
        items.push_back({SetAssetMetaCmd::metaPathOf(wav), meta});
    }
    return ProjectFileWrites::writeUndoable(project, std::move(items), error);
}

} // namespace

void editor::ProjectWindow::assetsImportSoundEssentials() {
    const std::string title = "Import Sound Essentials";
    std::vector<BuiltinSoundImport::Clip> clips;
    std::string error;
    if (!BuiltinSoundImport::resolve({std::string(SoundEssentials::PREFIX) + "*"}, clips, error)) {
        Backend::getApp().registerAlert(title, error);
        return;
    }
    const fs::path directory = project->getAssetsPath() / fs::path(SoundEssentials::IMPORT_FOLDER);
    BuiltinSoundImport::Plan plan;
    if (!BuiltinSoundImport::plan(clips, directory, BuiltinSoundImport::Existing::SkipIdentical, plan, error)) {
        Backend::getApp().registerAlert(title, error);
        return;
    }
    if (!plan.writes.empty()) {
        std::vector<WriteFilesCmd::Item> items;
        for (BuiltinSoundImport::File& file : plan.writes) items.push_back({file.path, std::move(file.content)});
        if (!ProjectFileWrites::writeUndoable(project, std::move(items), error)) {
            Backend::getApp().registerAlert(title, error);
            return;
        }
    }
    std::string message = std::to_string(plan.imported.size()) + " imported into " + SoundEssentials::IMPORT_FOLDER + ", " +
                          std::to_string(plan.skipped.size()) + " already there.";
    if (!plan.conflicts.empty()) {
        message += "\nThese differ from the built-in clip and were left alone:";
        for (const fs::path& file : plan.conflicts) message += "\n  " + project->normalizeToAssetsRelative(file).generic_string();
    }
    Backend::getApp().registerAlert(title, message);
}

void editor::ProjectWindow::assetsCreatePlaceholderSound(const fs::path& directory) {
    placeholderDialog().error.clear();
    placeholderSoundDirectory = directory;
    openPlaceholderSoundDialog = true;
    // this window draws the dialog: behind another tab it never came
    setOpen(true);
    focusRequested = true;
}

void editor::ProjectWindow::drawPlaceholderSoundDialog() {
    // once the window has come forward: the focus it takes then would close the popup
    if (openPlaceholderSoundDialog && !ImGui::IsWindowAppearing() && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
        ImGui::OpenPopup("Placeholder Sound");
        openPlaceholderSoundDialog = false;
    }
    ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(responsive::em(26.0f), ImGui::GetMainViewport()->WorkSize.x - responsive::em(1.0f)), 0.0f), ImVec2(FLT_MAX, FLT_MAX));
    if (!EditorModal::begin("Placeholder Sound", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    PlaceholderDialog& dialog = placeholderDialog();
    const std::vector<SoundSynth::Preset>& presets = SoundSynth::presets();
    dialog.preset = std::clamp(dialog.preset, 0, (int)presets.size() - 1);
    EditorModal::message("A placeholder sound made from a preset, to be replaced by the final one.");
    std::vector<std::string> names;
    for (const SoundSynth::Preset& preset : presets) names.push_back(preset.name);
    responsive::Form form(8.0f, 9.0f);
    form.row("Preset");
    EditorModal::combo("##preset", "preset", &dialog.preset, names);
    form.row("Seed", "Another seed, another take of the same sound");
    EditorModal::inputInt("##seed", "seed", &dialog.seed);
    dialog.seed = std::max(dialog.seed, 0);
    form.row("Variations", "Files made at once, for a sound that repeats");
    EditorModal::field("variations", dialog.variations);
    ImGui::SliderInt("##variations", &dialog.variations, 1, 8);
    dialog.variations = std::clamp(dialog.variations, 1, 8);
    form.row("Loudness Target", "Off: the usual loudness of this type of sound");
    // off, it shows the loudness the sound gets, which is where the slider starts
    if (!dialog.useTarget) dialog.loudness = presetLoudness(presets[(size_t)dialog.preset]);
    EditorModal::checkbox("##useTarget", "loudness_target", &dialog.useTarget);
    ImGui::SameLine();
    ImGui::BeginDisabled(!dialog.useTarget);
    EditorModal::field("loudness", dialog.loudness);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    ImGui::SliderFloat("##target", &dialog.loudness, LOUDNESS_MIN, LOUDNESS_MAX, "%.1f LUFS");
    dialog.loudness = std::clamp(dialog.loudness, LOUDNESS_MIN, LOUDNESS_MAX);
    ImGui::EndDisabled();
    EditorModal::error(dialog.error);
    if (!dialog.error.empty()) textfit::wrappedColored(Theme::Colors::ErrorText, dialog.error.c_str());
    ImGui::Spacing();
    const int pressed = responsive::dialogButtons({"Create", "Cancel"});
    if (pressed == 0) {
        const fs::path relative = uniqueRelativePath(placeholderSoundDirectory, std::string(presets[(size_t)dialog.preset].name), ".wav");
        if (writePlaceholder(project, (project->getProjectPath() / relative).parent_path(), relative.stem().string(), dialog, dialog.error)) {
            scanDirectory(currentPath);
            ImGui::CloseCurrentPopup();
        }
    } else if (pressed == 1) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void editor::ProjectWindow::assetsReanalyzeAudio(const std::vector<fs::path>& files) {
    const fs::path cache = AudioAnalysis::cacheDirectory(project->getProjectPath());
    int dropped = 0;
    for (const fs::path& file : files) {
        if (!Util::isAudioFile(file.string())) continue;
        std::ifstream in(file, std::ios::binary);
        if (!in) continue;
        std::ostringstream bytes;
        bytes << in.rdbuf();
        const std::string sha1 = SHA1::hash(bytes.str());
        std::error_code ec;
        for (fs::directory_iterator it(cache, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->path().filename().string().rfind(sha1, 0) != 0) continue;
            std::error_code removeError;
            if (fs::remove(it->path(), removeError)) dropped++;
        }
    }
    Out::info("Dropped %d cached audio measurement(s): the next look at the clips measures them again.", dropped);
}
