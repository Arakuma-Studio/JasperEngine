// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "command/CommandNames.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "AssetPanels.h"

#include "Backend.h"
#include "EditorHost.h"
#include "Out.h"
#include "PrefabStage.h"
#include "Project.h"
#include "Theme.h"
#include "asset/AssetFileWrite.h"
#include "asset/AssetTypes.h"
#include "command/type/AssetRefCmds.h"
#include "external/IconsFontAwesome6.h"
#include "titleart/TitleArtBaker.h"
#include "util/Util.h"
#include "window/ProjectWindow.h"

#include "imgui.h"
#include "imgui_internal.h"
#include "window/EditorModal.h"
#include "asset/AssetRefSchema.h"
#include "project/ProjectPrefabs.h"

#include <algorithm>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    const ImVec4 missingColor(0.95f, 0.35f, 0.35f, 1.0f);

    // A Locate waiting for its scene to finish opening
    struct PendingLocate {
        std::string owner;
        uint64_t entity = 0;
        int framesLeft = 0;
    };
    PendingLocate pendingLocate;

    SceneProject* loadedDocument(Project* project, const std::string& owner) {
        for (SceneProject* sceneProject : project->getScenesAndPrefabStages()) {
            if (!sceneProject->scene) continue;
            const PrefabStage* stage = project->prefabs().getPrefabStage(sceneProject->id);
            const fs::path path = stage ? stage->assetPath : sceneProject->filepath;
            if (!path.empty() && project->normalizeToProjectRelative(path).generic_string() == owner) {
                return sceneProject;
            }
        }
        return nullptr;
    }

    bool selectInDocument(Project* project, const std::string& owner, uint64_t entity) {
        SceneProject* sceneProject = loadedDocument(project, owner);
        if (!sceneProject) {
            return false;
        }
        project->setSelectedSceneId(sceneProject->id);
        if (entity != 0) {
            project->setSelectedEntity(sceneProject->id, static_cast<Entity>(entity));
        }
        return true;
    }

    void pumpPendingLocate(Project* project) {
        if (pendingLocate.framesLeft <= 0) {
            return;
        }
        if (selectInDocument(project, pendingLocate.owner, pendingLocate.entity) || --pendingLocate.framesLeft == 0) {
            pendingLocate.framesLeft = 0;
        }
    }

    // The object of a reference first, as it tells the rows of one scene apart: "Goblin >
    // Mesh Renderer  material"; the file for a reference no GameObject holds
    std::string referrerLabel(const MissingAssetTracker::Referrer& referrer) {
        std::string label = referrer.entityPath.empty() ? fs::path(referrer.ownerPath).filename().string() : fs::path(referrer.entityPath).filename().string();
        if (!referrer.component.empty()) label += "  " ICON_FA_ANGLE_RIGHT "  " + Catalog::getComponentDisplayName(
            [&] { ComponentType type; return AssetRefSchema::componentByName(referrer.component, type) ? type : ComponentType::Transform; }());
        label += "  " + referrer.field;
        if (referrer.kind == DepEdgeKind::TitleArtOutput) label += "  (not baked)";
        return label;
    }

    // The row of a reference: its label, then the file that holds it dimmed where there is room;
    // everything in the tooltip. True on a double-click
    bool referrerRow(const MissingAssetTracker::Referrer& referrer) {
        const float room = ImGui::GetContentRegionAvail().x;
        const std::string label = referrerLabel(referrer);
        ImVec2 min = ImGui::GetCursorScreenPos();
        min.y += ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset;
        const bool clicked = ImGui::Selectable((textfit::line(label, room) + "###row").c_str(), false, ImGuiSelectableFlags_AllowDoubleClick,
                                               ImVec2(std::max(1.0f, room - ImGui::GetStyle().ItemSpacing.x), 0.0f));
        const float labelWidth = ImGui::CalcTextSize(label.c_str()).x + responsive::em(1.0f);
        if (!referrer.entityPath.empty() && room - labelWidth > responsive::em(5.0f)) {
            ImGui::GetWindowDrawList()->AddText(ImVec2(min.x + labelWidth, min.y), ImGui::GetColorU32(ImGuiCol_TextDisabled),
                                                responsive::middle(referrer.ownerPath, room - labelWidth).c_str());
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
            ImGui::SetTooltip("%s\n%s\n%s\nDouble-click to locate", label.c_str(), referrer.ownerPath.c_str(), referrer.entityPath.c_str());
        }
        return clicked && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    }

    // A path with a button after it on the line
    void pathBeforeButton(const char* icon, const std::string& path, const char* button, const ImVec4& color) {
        const std::string prefix = std::string(icon) + " ";
        const float room = ImGui::GetContentRegionAvail().x - textfit::buttonWidth(button) - ImGui::GetStyle().ItemSpacing.x - ImGui::CalcTextSize(prefix.c_str()).x;
        ImGui::TextColored(color, "%s%s", prefix.c_str(), responsive::middle(path, std::max(room, responsive::em(4.0f))).c_str());
    }

    std::string selectionKey(const MissingAssetTracker::Referrer& referrer, uint32_t ordinal = 0) {
        return referrer.ownerPath + "\n" + referrer.locator + "\n" + std::to_string(ordinal);
    }

    AssetRefTarget targetFromKey(const std::string& key) {
        AssetRefTarget target;
        const size_t first = key.find('\n');
        const size_t second = key.find('\n', first + 1);
        target.owner = key.substr(0, first);
        target.locator = key.substr(first + 1, second - first - 1);
        target.ordinal = static_cast<uint32_t>(std::strtoul(key.c_str() + second + 1, nullptr, 10));
        return target;
    }

    std::vector<AssetRefTarget> panelGroupTargets(const MissingAssetTracker::Group& group) {
        std::vector<AssetRefTarget> targets;
        for (const MissingAssetTracker::Referrer& referrer : group.referrers) {
            targets.push_back({referrer.ownerPath, referrer.locator, 0});
        }
        return targets;
    }

    void panelRunProjectCommand(Project* project, Command* command, const char* what) {
        if (!project->getProjectCommandHistory()->addCommand(command)) {
            Out::error("%s failed", what);
        }
        if (ProjectWindow* projectWindow = Backend::getApp().getProjectWindow()) {
            projectWindow->refreshCurrentDirectory();
        }
    }

    // An orphan meta to the trash; the undo brings it back
    class DeleteOrphanMetaCmd : public Command {
    public:
        DeleteOrphanMetaCmd(Project* project, std::string metaPath) : project(project), metaPath(std::move(metaPath)) {}
        bool execute() override {
            const fs::path trashDir = project->getProjectPath() / ".trash";
            std::error_code ec;
            fs::create_directories(trashDir, ec);
            trashPath = trashDir / fs::path(metaPath).filename();
            for (int n = 1; fs::exists(trashPath, ec); n++) {
                trashPath = trashDir / (fs::path(metaPath).stem().string() + " (" + std::to_string(n) + ").meta");
            }
            std::string error;
            if (!project->getAssetDatabase().removeOrphanMeta(metaPath, trashDir, &error)) {
                Out::error("Couldn't delete %s: %s", metaPath.c_str(), error.c_str());
                return false;
            }
            return true;
        }
        void undo() override {
            std::string error;
            if (assetio::renameFile(trashPath, project->getProjectPath() / metaPath, &error)) {
                project->refreshAssetDatabase(true);
            }
        }
        bool affectsStructure() const override { return false; }
        std::string describe() const override {
            return CommandNames::clip("Delete Orphan Meta " + CommandNames::file(metaPath));
        }
        const char* typeName() const override { return "DeleteOrphanMetaCmd"; }

    private:
        Project* project;
        std::string metaPath;
        fs::path trashPath;
    };

}

void editor::locateAssetReferrer(Project* project, const std::string& ownerPath, uint64_t entity) {
    if (selectInDocument(project, ownerPath, entity)) {
        return;
    }
    const fs::path full = project->getProjectPath() / ownerPath;
    if (Util::isSceneFile(ownerPath)) {
        project->openScene(full, false);
    } else if (Util::isPrefabFile(ownerPath)) {
        editor::getEditorHost().openPrefabAsset(full);
    } else {
        if (ProjectWindow* projectWindow = Backend::getApp().getProjectWindow()) {
            projectWindow->revealAsset(full);
        }
        return;
    }
    pendingLocate = {ownerPath, entity, 120};
    pumpPendingLocate(project);
}

// ==================================================================== Missing Assets

MissingAssetsWindow::MissingAssetsWindow(Project* project) : project(project) {
}

void MissingAssetsWindow::setOpen(bool open) {
    if (open && !windowOpen) focusRequested = true;
    windowOpen = open;
}

void MissingAssetsWindow::openPicker(AssetType type, std::function<void(const AssetDatabase::AssetInfo&)> done) {
    pickerOpen = true;
    pickerType = type;
    pickerFilter.clear();
    pickerDone = std::move(done);
}

void MissingAssetsWindow::drawPicker() {
    if (pickerOpen) {
        ImGui::OpenPopup("Choose Asset##missing_assets_picker");
        pickerOpen = false;
    }
    responsive::dialogSize(ImVec2(37.0f, 28.0f));
    if (!EditorModal::begin("Choose Asset##missing_assets_picker", nullptr)) {
        return;
    }
    EditorModal::message(std::string("Choose a ") + assetTypeName(pickerType) + " asset: values.path picks it.");
    EditorModal::error(pickerMiss);
    char filter[256];
    snprintf(filter, sizeof(filter), "%s", pickerFilter.c_str());
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    if (ImGui::InputTextWithHint("##filter", "Search", filter, sizeof(filter))) {
        pickerFilter = filter;
    }
    std::string needle = pickerFilter;
    std::transform(needle.begin(), needle.end(), needle.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::vector<AssetDatabase::AssetInfo> candidates;
    project->getAssetDatabase().forEachAsset([&](const AssetDatabase::AssetInfo& info) {
        if (pickerType != AssetType::Unknown && info.type != pickerType) return;
        std::string lower = info.path;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (needle.empty() || lower.find(needle) != std::string::npos) candidates.push_back(info);
    });
    // the list is what a human clicks; an agent names the row, as the values of a field
    std::string typed;
    const bool named = EditorModal::pathField("path", typed);
    if (named) pickerMiss.clear();
    ImGui::BeginChild("##candidates", ImVec2(0, -ImGui::GetFrameHeightWithSpacing()), ImGuiChildFlags_Borders);
    for (const AssetDatabase::AssetInfo& info : candidates) {
        bool cut = false;
        const std::string shown = responsive::middle(info.path, ImGui::GetContentRegionAvail().x, &cut);
        const bool clicked = ImGui::Selectable((shown + "###" + info.path).c_str(), false, ImGuiSelectableFlags_AllowDoubleClick);
        if (cut) ImGui::SetItemTooltip("%s", info.path.c_str());
        if ((clicked || (named && info.path == typed)) && pickerDone) {
            pickerDone(info);
            pickerDone = nullptr;
            ImGui::CloseCurrentPopup();
        }
    }
    if (named && pickerDone) pickerMiss = "No " + std::string(assetTypeName(pickerType)) + " asset is at " + typed + ".";
    if (candidates.empty()) {
        ImGui::TextDisabled("No %s asset matches", assetTypeName(pickerType));
    }
    ImGui::EndChild();
    if (EditorModal::button("Cancel", "cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        pickerDone = nullptr;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void MissingAssetsWindow::drawGroup(const MissingAssetTracker::Group& group, size_t index) {
    ImGui::PushID(static_cast<int>(index));
    const bool prefab = group.expected == AssetType::Prefab;
    const float headerRoom = ImGui::GetContentRegionAvail().x - ImGui::GetTreeNodeToLabelSpacing();
    std::string count = "  (" + std::to_string(group.referrers.size()) + (group.referrers.size() == 1 ? " reference)" : " references)");
    if (headerRoom < responsive::em(24.0f)) count = "  (" + std::to_string(group.referrers.size()) + ")";
    const std::string warning = ICON_FA_TRIANGLE_EXCLAMATION " ";
    const std::string header = warning + responsive::middle(group.lastPath.empty() ? std::string("(no path)") : group.lastPath,
                                                            headerRoom - ImGui::CalcTextSize((warning + count).c_str()).x) + count;
    ImGui::PushStyleColor(ImGuiCol_Text, missingColor);
    const bool open = ImGui::TreeNodeEx("##group", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth, "%s", header.c_str());
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Missing %s\nGUID %s\nLast path: %s", assetTypeName(group.expected),
                          group.guid.isNull() ? "(none, a reference by path)" : group.guid.str().c_str(), group.lastPath.c_str());
    }
    if (!open) {
        ImGui::PopID();
        return;
    }

    // a Title Art output that was never baked: the fix is a bake, not a retarget
    const bool notBaked = !group.referrers.empty() &&
        std::all_of(group.referrers.begin(), group.referrers.end(),
                    [](const MissingAssetTracker::Referrer& r) { return r.kind == DepEdgeKind::TitleArtOutput; });
    if (notBaked) {
        if (ImGui::SmallButton(ICON_FA_FIRE " Bake")) {
            for (const MissingAssetTracker::Referrer& referrer : group.referrers) {
                TitleArtAutoBake::get().requestBake(project, project->getProjectPath() / std::filesystem::path(referrer.ownerPath), {}, false);
            }
        }
        ImGui::SetItemTooltip("Bakes the Title Art outputs that were never baked");
        for (const MissingAssetTracker::Referrer& referrer : group.referrers) {
            textfit::text(referrerLabel(referrer).c_str());
        }
        ImGui::TreePop();
        ImGui::PopID();
        return;
    }

    // whole-group actions
    responsive::Flow actions;
    if (!prefab && !group.guid.isNull()) {
        actions.nextSmallButton("Retarget All...");
        if (ImGui::SmallButton("Retarget All...")) {
            const Guid missing = group.guid;
            openPicker(group.expected, [this, missing](const AssetDatabase::AssetInfo& info) {
                panelRunProjectCommand(project, new AddFormerGuidCmd(project, info.path, missing), "Retarget All");
            });
        }
        ImGui::SetItemTooltip("Every reference to the missing asset resolves to the chosen one: its GUID becomes a former GUID of it. No referrer file is rewritten.");
    }
    actions.nextSmallButton(prefab ? "Replace Prefab..." : "Retarget Rewrite...");
    if (ImGui::SmallButton(prefab ? "Replace Prefab..." : "Retarget Rewrite...")) {
        const std::vector<AssetRefTarget> targets = panelGroupTargets(group);
        openPicker(group.expected, [this, targets](const AssetDatabase::AssetInfo& info) {
            panelRunProjectCommand(project, new RetargetAssetRefsCmd(project, targets, AssetRef(info.path, info.guid)), "Retarget");
            project->prefabs().relinkMissingPrefabs();
        });
    }
    ImGui::SetItemTooltip(prefab ? "The instances use the chosen prefab; their overrides stay" : "The referencing fields are rewritten to the chosen asset");
    actions.nextSmallButton("Clear All");
    if (ImGui::SmallButton("Clear All")) {
        panelRunProjectCommand(project, new RetargetAssetRefsCmd(project, panelGroupTargets(group), AssetRef()), "Clear All");
    }
    ImGui::SetItemTooltip("Empties every field that references it (Edit > Undo brings them back)");

    for (const MissingAssetTracker::Referrer& referrer : group.referrers) {
        const std::string key = selectionKey(referrer);
        bool checked = selected.count(key) != 0;
        ImGui::PushID(key.c_str());
        if (ImGui::Checkbox("##pick", &checked)) {
            if (checked) selected.insert(key); else selected.erase(key);
        }
        ImGui::SameLine();
        if (referrerRow(referrer)) locateAssetReferrer(project, referrer.ownerPath, referrer.entity);
        if (ImGui::BeginPopupContextItem("##referrer")) {
            if (ImGui::MenuItem(ICON_FA_LOCATION_CROSSHAIRS " Locate")) {
                locateAssetReferrer(project, referrer.ownerPath, referrer.entity);
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
    ImGui::TreePop();
    ImGui::PopID();
}

void MissingAssetsWindow::show() {
    pumpPendingLocate(project);
    if (!windowOpen) return;

    if (focusRequested) {
        ImGui::SetNextWindowFocus();
        focusRequested = false;
    }
    if (!ImGui::Begin(WINDOW_NAME, &windowOpen)) {
        ImGui::End();
        return;
    }

    if (!project->getAssetIndex().isReady()) {
        ImGui::TextDisabled(ICON_FA_SPINNER " Indexing...");
        ImGui::End();
        return;
    }
    // unsaved edits count: the lists follow the loaded documents too
    MissingAssetTracker& tracker = project->getMissingAssets();
    tracker.update(project->getAssetDatabase(), project->getAssetIndex(), ImGui::GetFrameCount() % 30 == 0);

    if (tracker.getGroups().empty() && tracker.getResolvedByPath().empty() && tracker.getOrphanMetas().empty() &&
        tracker.getReadOnlyLinked().empty()) {
        responsive::emptyState(ICON_FA_CIRCLE_CHECK, "No missing assets", "Every asset reference of the project resolves.");
        ImGui::End();
        drawPicker();
        return;
    }

    // actions on the referrers chosen with the checkboxes
    responsive::Flow tools;
    ImGui::BeginDisabled(selected.empty());
    tools.nextButton("Retarget Selected...");
    if (ImGui::Button("Retarget Selected...")) {
        std::vector<AssetRefTarget> targets;
        for (const std::string& key : selected) targets.push_back(targetFromKey(key));
        openPicker(AssetType::Unknown, [this, targets](const AssetDatabase::AssetInfo& info) {
            panelRunProjectCommand(project, new RetargetAssetRefsCmd(project, targets, AssetRef(info.path, info.guid)), "Retarget Selected");
            selected.clear();
        });
    }
    if (selected.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Tick references in the list first");
    tools.nextButton("Clear Selected");
    if (ImGui::Button("Clear Selected")) {
        std::vector<AssetRefTarget> targets;
        for (const std::string& key : selected) targets.push_back(targetFromKey(key));
        panelRunProjectCommand(project, new RetargetAssetRefsCmd(project, targets, AssetRef()), "Clear Selected");
        selected.clear();
    }
    ImGui::EndDisabled();
    ImGui::Separator();

    ImGui::BeginChild("##missing_list");
    if (!tracker.getGroups().empty()) {
        ImGui::SeparatorText("Missing");
        for (size_t i = 0; i < tracker.getGroups().size(); i++) {
            drawGroup(tracker.getGroups()[i], i);
        }
    }
    if (!tracker.getResolvedByPath().empty()) {
        ImGui::SeparatorText("Resolved by path");
        for (size_t i = 0; i < tracker.getResolvedByPath().size(); i++) {
            const MissingAssetTracker::ResolvedByPath& entry = tracker.getResolvedByPath()[i];
            ImGui::PushID(static_cast<int>(1000000 + i));
            pathBeforeButton(ICON_FA_LINK, entry.path, "Keep", Theme::Colors::WarningText);
            ImGui::SetItemTooltip("%s\n%zu references hold the GUID %s, which no asset has; they bound to the file at their path (GUID %s)",
                                  entry.path.c_str(), entry.referrers.size(), entry.referencedGuid.str().c_str(), entry.currentGuid.str().c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Keep")) {
                panelRunProjectCommand(project, new AddFormerGuidCmd(project, entry.path, entry.referencedGuid), "Keep");
            }
            ImGui::SetItemTooltip("The file keeps these references: the GUID they hold becomes a former GUID of it");
            for (size_t j = 0; j < entry.referrers.size(); j++) {
                const MissingAssetTracker::Referrer& referrer = entry.referrers[j];
                ImGui::PushID(static_cast<int>(j));
                ImGui::Indent();
                if (referrerRow(referrer)) locateAssetReferrer(project, referrer.ownerPath, referrer.entity);
                ImGui::Unindent();
                ImGui::PopID();
            }
            ImGui::PopID();
        }
    }
    if (!tracker.getOrphanMetas().empty()) {
        ImGui::SeparatorText("Orphan metas");
        for (size_t i = 0; i < tracker.getOrphanMetas().size(); i++) {
            const AssetDatabase::OrphanMeta& orphan = tracker.getOrphanMetas()[i];
            ImGui::PushID(static_cast<int>(2000000 + i));
            pathBeforeButton(ICON_FA_FILE_CIRCLE_QUESTION, orphan.metaPath, "Delete Meta", ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::SetItemTooltip("%s\nThe meta of %s (GUID %s), which is gone: moved without its meta, or deleted outside the editor",
                                  orphan.metaPath.c_str(), orphan.assetPath.c_str(), orphan.guid.str().c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Delete Meta")) {
                panelRunProjectCommand(project, new DeleteOrphanMetaCmd(project, orphan.metaPath), "Delete Meta");
            }
            ImGui::PopID();
        }
    }
    if (!tracker.getReadOnlyLinked().empty()) {
        ImGui::SeparatorText("Read-only linked files");
        textfit::wrappedDisabled("A linked folder cannot be written: these assets work, and keep their GUIDs in the editor only.");
        for (const std::string& path : tracker.getReadOnlyLinked()) {
            ImGui::TextDisabled(ICON_FA_LOCK " %s", responsive::middle(path, ImGui::GetContentRegionAvail().x - responsive::em(1.6f)).c_str());
            ImGui::SetItemTooltip("%s\nIts identity (its .meta or GUID line) cannot be written beside the file. Give the folder write access, or copy it into the project, so the GUID is saved with it.", path.c_str());
        }
    }
    ImGui::EndChild();
    ImGui::End();
    drawPicker();
}

// ==================================================================== References

AssetReferencesWindow::AssetReferencesWindow(Project* project) : project(project) {
}

void AssetReferencesWindow::setOpen(bool open) {
    if (open && !windowOpen) focusRequested = true;
    windowOpen = open;
}

void AssetReferencesWindow::findReferences(const std::string& path) {
    targetPath = project->normalizeToProjectRelative(path).generic_string();
    targetGuid = project->getAssetDatabase().getAssetGuid(targetPath);
    resultsVersion = UINT64_MAX;
    setOpen(true);
    focusRequested = true;
}

void AssetReferencesWindow::refresh() {
    const uint64_t version = project->getAssetIndex().getVersion() ^ (project->getAssetDatabase().getVersion() << 1);
    if (version == resultsVersion && resultsTransitive == transitive && ImGui::GetFrameCount() % 30 != 0) {
        return;
    }
    resultsVersion = version;
    resultsTransitive = transitive;
    results = project->getAssetIndex().referencesTo(targetGuid, targetPath, transitive, 5000);
}

void AssetReferencesWindow::show() {
    if (!windowOpen) return;
    if (focusRequested) {
        ImGui::SetNextWindowFocus();
        focusRequested = false;
    }
    if (!ImGui::Begin(WINDOW_NAME, &windowOpen)) {
        ImGui::End();
        return;
    }
    if (targetPath.empty()) {
        responsive::emptyState(ICON_FA_MAGNIFYING_GLASS, "No asset chosen", "Right-click an asset in the Project window and choose Find References.");
        ImGui::End();
        return;
    }
    responsive::Flow header;
    const std::string target = responsive::middle(ICON_FA_MAGNIFYING_GLASS " " + targetPath, ImGui::GetContentRegionAvail().x);
    header.nextText(target.c_str());
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(target.c_str());
    ImGui::SetItemTooltip("%s", targetPath.c_str());
    header.nextCheckbox("Include Indirect");
    ImGui::Checkbox("Include Indirect", &transitive);
    ImGui::SetItemTooltip("Also who references the referrers (the scenes using a material that uses this texture)");
    if (!project->getAssetIndex().isReady()) {
        ImGui::TextDisabled(ICON_FA_SPINNER " Indexing...");
        ImGui::End();
        return;
    }
    refresh();
    if (results.empty()) {
        responsive::emptyState(nullptr, "No references", transitive ? "Nothing in the project uses this asset." : "Nothing in the project uses this asset directly.");
        ImGui::End();
        return;
    }
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (ImGui::BeginTable("##references", 4, flags)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        // a narrow panel keeps the file and the GameObject; the rest is in the row's tooltip
        const bool wide = ImGui::GetWindowContentRegionMax().x >= responsive::em(34.0f);
        const ImGuiTableColumnFlags detail = ImGuiTableColumnFlags_WidthStretch | (wide ? 0 : ImGuiTableColumnFlags_Disabled);
        ImGui::TableSetupColumn("Owner", ImGuiTableColumnFlags_WidthStretch, 1.4f);
        ImGui::TableSetupColumn("GameObject", ImGuiTableColumnFlags_WidthStretch, 1.2f);
        ImGui::TableSetupColumn("Component", detail, 1.0f);
        ImGui::TableSetupColumn("Field", detail, 1.0f);
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < results.size(); i++) {
            const DepEdge& edge = results[i];
            const std::string owner = project->getAssetIndex().referrerPath(edge.referrer);
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable((responsive::middle(owner, ImGui::GetContentRegionAvail().x) + "###owner").c_str(), false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick) &&
                ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                locateAssetReferrer(project, owner, edge.entity);
            }
            ImGui::SetItemTooltip("%s\n%s%s%s\n%s\nDouble-click to open it", owner.c_str(), edge.entityPath.c_str(), edge.entityPath.empty() ? "" : "\n", edge.field.c_str(),
                                  depEdgeKindName(edge.kind));
            ImGui::TableNextColumn();
            responsive::pathText(edge.entityPath.c_str());
            if (ImGui::TableNextColumn()) textfit::text(edge.component.c_str());
            const bool fieldShown = ImGui::TableNextColumn();
            const size_t slash = edge.field.find('/');
            std::string field = slash == std::string::npos ? edge.field : edge.field.substr(slash + 1);
            if (!edge.component.empty() && field.compare(0, edge.component.size() + 1, edge.component + ".") == 0) {
                field = field.substr(edge.component.size() + 1);
            }
            if (edge.line) field = "line " + std::to_string(edge.line);
            if (fieldShown) textfit::text(field.c_str());
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::End();
}
