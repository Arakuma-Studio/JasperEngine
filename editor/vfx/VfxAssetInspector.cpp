// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "VfxAssetInspector.h"

#include "EditorHost.h"
#include "Project.h"
#include "Theme.h"
#include "VisualEffectDocument.h"
#include "external/IconsFontAwesome6.h"
#include "util/TextFit.h"
#include "util/UIProbe.h"
#include "vfx/VfxDocumentOps.h"
#include "vfx/VfxLayerFields.h"

#include "imgui.h"

#include <cfloat>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    struct VfxInspectorState {
        fs::path asset;
        std::shared_ptr<vfxedit::VisualEffectDocument> document;
        std::string openError;
        std::string commitError;        // the last refused edit, until one goes through
        uint64_t durationDrag = 0;      // a drag's commits merge; a new drag is a new step
        uint32_t seed = 1;              // the Seed field while it is typed in
        bool seedActive = false;
    };

    VfxInspectorState& vfxInspectorState() {
        static VfxInspectorState* state = new VfxInspectorState();
        return *state;
    }

    void vfxInspectorCommit(VfxInspectorState& state, const vfx::VfxDocument& next, const char* stepName, const std::string& mergeKey) {
        const vfxedit::VfxCommitResult result = state.document->commit(next, stepName, mergeKey);
        state.commitError = result.ok ? std::string() : result.message;
    }

    void vfxInspectorLabel(const char* label) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-FLT_MIN);
    }

    // "0.12 s", or "0.14 s (impact +0.02)" for a layer attached to a marker
    std::string vfxInspectorStart(const vfx::VfxDocument& doc, const vfx::Layer& layer) {
        char text[128];
        const double start = vfx::resolveStart(doc, layer);
        if (!layer.start.attached()) {
            std::snprintf(text, sizeof(text), "%.2f s", start);
        } else {
            std::snprintf(text, sizeof(text), "%.2f s (%s %+.2f)", start, layer.start.marker.c_str(), (double)layer.start.offset);
        }
        return text;
    }

}

void vfxedit::drawVfxAssetPage(Project* project, const fs::path& asset) {
    VfxInspectorState& state = vfxInspectorState();
    if (state.asset != asset || !state.document) {
        state.asset = asset;
        state.commitError.clear();
        state.seedActive = false;
        state.document = VisualEffectDocuments::open(project, asset.string(), &state.openError);
    }
    if (!state.document) {
        ImGui::TextColored(Theme::Colors::ErrorText, "%s", state.openError.c_str());
        return;
    }
    VisualEffectDocument& document = *state.document;
    const vfx::VfxDocument& doc = document.doc();

    drawVfxAssetPreview(project, document);
    drawVfxAssetChecks(project, document);

    if (ImGui::Button(ICON_FA_PEN_TO_SQUARE " Open in Visual Effect Designer", ImVec2(-1.0f, 0.0f))) {
        getEditorHost().openVisualEffect(project, document.absolutePath());
    }
    UIProbe::item("asset.vfx.open");

    if (!document.editable()) {
        ImGui::TextColored(Theme::Colors::WarningText, ICON_FA_LOCK);
        ImGui::SameLine();
        ImGui::TextWrapped("Read-only: %s", document.readOnlyReason().c_str());
    }
    if (!document.loadError().empty()) {
        ImGui::TextColored(Theme::Colors::ErrorText, "%s", document.loadError().c_str());
        textfit::wrappedDisabled("The last version that read is shown. Fix the file (Open as Text) and it reloads.");
    }

    ImGui::Spacing();
    ImGui::SeparatorText("Effect");
    ImGui::BeginDisabled(!document.editable());
    if (ImGui::BeginTable("##vfx_asset_fields", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("##label", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Duration").x + ImGui::GetFontSize() * 2.0f);
        ImGui::TableSetupColumn("##value", ImGuiTableColumnFlags_WidthStretch);

        vfxInspectorLabel("Duration");
        float duration = doc.duration;
        const bool durationChanged = ImGui::DragFloat("##vfx_duration", &duration, 0.01f, 0.05f, 600.0f, "%.2f s", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemActivated()) state.durationDrag++;
        UIProbe::item("asset.vfx.duration");
        ImGui::SetItemTooltip("The clip's length in seconds; with Loop on, time wraps here.");
        if (durationChanged && duration != doc.duration) {
            vfx::VfxDocument next = doc;
            next.duration = duration;
            vfxInspectorCommit(state, next, "Set Visual Effect Duration", "inspector.duration." + std::to_string(state.durationDrag));
        }

        vfxInspectorLabel("Loop");
        bool loop = doc.loop;
        if (ImGui::Checkbox("##vfx_loop", &loop)) {
            vfx::VfxDocument next = doc;
            next.loop = loop;
            vfxInspectorCommit(state, next, loop ? "Turn On Visual Effect Loop" : "Turn Off Visual Effect Loop", std::string());
        }
        UIProbe::item("asset.vfx.loop");
        ImGui::SetItemTooltip("Plays again from the start at the end of Duration.");

        vfxInspectorLabel("Seed");
        if (!state.seedActive) state.seed = doc.seed;
        ImGui::InputScalar("##vfx_seed", ImGuiDataType_U32, &state.seed);
        state.seedActive = ImGui::IsItemActive();
        UIProbe::item("asset.vfx.seed");
        ImGui::SetItemTooltip("Every layer's random values come from it: the same seed plays the same effect.");
        if (ImGui::IsItemDeactivatedAfterEdit() && state.seed != doc.seed) {
            vfx::VfxDocument next = doc;
            next.seed = state.seed;
            vfxInspectorCommit(state, next, "Set Visual Effect Seed", std::string());
        }
        ImGui::EndTable();
    }
    ImGui::EndDisabled();
    if (!state.commitError.empty()) ImGui::TextColored(Theme::Colors::ErrorText, "%s", state.commitError.c_str());

    // (a commit above reloaded the document: read it again)
    const vfx::VfxDocument& shown = document.doc();
    ImGui::Spacing();
    const std::vector<const vfx::Layer*> layers = vfx::orderedLayers(shown);
    ImGui::SeparatorText(("Layers (" + std::to_string(layers.size()) + ")").c_str());
    UIProbe::item("asset.vfx.layers");
    if (layers.empty()) {
        ImGui::TextDisabled("No layers yet.");
    } else if (ImGui::BeginTable("##vfx_asset_layers", 4, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Name");
        ImGui::TableSetupColumn("Type");
        ImGui::TableSetupColumn("Start");
        ImGui::TableSetupColumn("Duration");
        ImGui::TableHeadersRow();
        for (const vfx::Layer* layer : layers) {
            ImGui::TableNextRow();
            // a disabled layer is dimmed, as the Designer's timeline shows it
            ImGui::BeginDisabled(!layer->enabled);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(layer->name.empty() ? layer->id.c_str() : layer->name.c_str());
            ImGui::TableNextColumn();
            if (layer->known()) ImGui::TextUnformatted(vfx::layerTypeLabel(layer->type));
            else ImGui::Text("%s (unknown)", layer->unknownType.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(vfxInspectorStart(shown, *layer).c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%.2f s", (double)vfx::layerDuration(*layer));
            ImGui::EndDisabled();
        }
        ImGui::EndTable();
    }

    if (!document.issues().empty()) {
        ImGui::Spacing();
        ImGui::SeparatorText("Problems");
        UIProbe::item("asset.vfx.problems");
        for (const vfx::Issue& issue : document.issues()) {
            ImGui::TextColored(issue.error ? Theme::Colors::ErrorText : Theme::Colors::WarningText, "%s",
                               issue.error ? ICON_FA_CIRCLE_XMARK : ICON_FA_TRIANGLE_EXCLAMATION);
            ImGui::SameLine();
            const std::string text = issue.path.empty() ? issue.message : issue.path + ": " + issue.message;
            ImGui::TextWrapped("%s", text.c_str());
        }
    }
}

// The preview render and the checks land with their own milestones (M2, M4): until then these
// sections draw nothing and the page shows the rest.

void vfxedit::drawVfxAssetPreview(Project*, VisualEffectDocument&) {
}

void vfxedit::drawVfxAssetChecks(Project*, VisualEffectDocument&) {
}
