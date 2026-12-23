// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "window/PaneLayout.h"

#include "Out.h"
#include "Project.h"
#include "Workspace.h"
#include "util/Responsive.h"
#include "util/UserFiles.h"

#include "yaml-cpp/yaml.h"

#include <algorithm>
#include <filesystem>

namespace jasperengine::editor::panelayout {

namespace {

    struct PaneStore {
        std::filesystem::path file;   // empty: no project, nothing is stored
        std::map<std::string, Panes> panes;
        std::map<std::string, int> stored;
    };

    PaneStore& paneStore() {
        static PaneStore store;
        return store;
    }

}

std::string write(const std::map<std::string, int>& tabs) {
    YAML::Node node(YAML::NodeType::Map);
    for (const auto& [window, tab] : tabs) node[window]["tab"] = tab;
    YAML::Emitter out;
    out << node;
    return std::string(out.c_str()) + "\n";
}

std::map<std::string, int> read(const std::string& text) {
    std::map<std::string, int> tabs;
    try {
        const YAML::Node node = YAML::Load(text);
        if (!node.IsMap()) return tabs;
        for (const auto& entry : node) {
            if (!entry.second.IsMap() || !entry.second["tab"]) continue;
            const int tab = entry.second["tab"].as<int>(-1);
            if (tab == 0 || tab == 1) tabs[entry.first.as<std::string>()] = tab;
        }
    } catch (const YAML::Exception&) {
        // a damaged file only loses the choices: the next one written replaces it
        tabs.clear();
    }
    return tabs;
}

Panes& of(Project* project, const std::string& window, const Panes& defaults) {
    PaneStore& store = paneStore();
    const std::filesystem::path root = project ? project->getProjectPath() : std::filesystem::path();
    const std::filesystem::path file = root.empty() ? root : Workspace::getUserDirectory(root) / "panes.yaml";
    if (file != store.file) {
        store.file = file;
        store.panes.clear();
        std::string text;
        store.stored = !file.empty() && userfiles::read(file, text) ? read(text) : std::map<std::string, int>();
    }
    const auto [found, added] = store.panes.try_emplace(window, defaults);
    if (added) {
        // a default is not a choice: nothing is written until the person picks the other side
        if (const auto kept = store.stored.find(window); kept != store.stored.end()) found->second.tab = kept->second;
        else store.stored[window] = defaults.tab;
    }
    return found->second;
}

bool beginRoom(const ImVec2& leastFirst, const ImVec2& leastSecond, float footer) {
    const ImVec2 room = ImGui::GetContentRegionAvail();
    // side by side both still read when low; one at a time has its tabs above it
    const bool beside = responsive::paneMode(room, leastFirst, leastSecond, ImGui::GetStyle().ItemSpacing.x) == responsive::Panes::SideBySide;
    const float least = (beside ? responsive::em(8.0f) : std::max(leastFirst.y, leastSecond.y) + ImGui::GetFrameHeightWithSpacing()) + footer;
    if (room.y >= least) return false;
    ImGui::BeginChild("##room", ImVec2(0.0f, least), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    return true;
}

void endRoom(bool begun) {
    if (begun) ImGui::EndChild();
}

void store() {
    PaneStore& store = paneStore();
    if (store.file.empty()) return;
    bool changed = false;
    for (const auto& [window, panes] : store.panes) {
        int& kept = store.stored[window];
        changed = changed || kept != panes.tab;
        kept = panes.tab;
    }
    if (!changed) return;
    std::string error;
    if (!userfiles::write(store.file, write(store.stored), &error)) Out::warning("The shown pane could not be remembered: %s", error.c_str());
}

}
