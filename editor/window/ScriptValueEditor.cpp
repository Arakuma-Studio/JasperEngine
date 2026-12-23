// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "ScriptValueEditor.h"

#include "InspectorRows.h"
#include "util/TextFit.h"

#include "Out.h"
#include "Project.h"
#include "dataasset/DataAssets.h"
#include "scenetool/ReferencePickTool.h"
#include "script/ScriptPropertyAttributes.h"
#include "external/IconsFontAwesome6.h"
#include "util/AssetDatabase.h"
#include "util/EntityPayload.h"
#include "util/FileUtils.h"
#include "util/UIProbe.h"
#include "util/Util.h"
#include "widget/ColorField.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cfloat>
#include <climits>
#include <cmath>
#include <cstdio>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace fs = std::filesystem;

namespace {

    // a text field over a std::string
    bool editString(const char* id, std::string& value, bool& editing) {
        char buffer[1024];
        std::snprintf(buffer, sizeof(buffer), "%s", value.c_str());
        ImGui::SetNextItemWidth(-FLT_MIN);
        const bool changed = ImGui::InputText(id, buffer, sizeof(buffer));
        if (changed) value = buffer;
        editing |= ImGui::IsItemActive();
        return changed;
    }

    // the label of a reference's button and its tooltip; missing: red
    struct ReferenceLabel {
        std::string text;
        std::string tooltip;
        bool missing = false;
    };

    ReferenceLabel assetLabel(Project* project, const AssetRef& ref, AssetType expected, const std::string& typeLabel) {
        ReferenceLabel label;
        if (!ref.isSet()) {
            label.text = "None (" + typeLabel + ")";
            return label;
        }
        const AssetDatabase::Resolution found = project->getAssetDatabase().resolve(ref.guid, ref.path, expected, true);
        if (!found.found()) {
            label.missing = true;
            label.text = "Missing (" + fs::path(ref.path).filename().string() + ")";
            label.tooltip = "Missing (GUID " + ref.guid.str() + ")\nLast path: " + ref.path;
        } else {
            label.text = fs::path(found.path).stem().string();
            label.tooltip = found.path + "\nGUID " + found.guid.str();
        }
        return label;
    }

    // the assets a reference of `field` may hold (a Data Asset's: of its class), project-relative
    std::vector<std::string> fittingAssets(Project* project, const ScriptProperty& field, bool prefab) {
        std::vector<std::string> paths;
        const AssetType expected = prefab ? AssetType::Prefab : assetTypeFromName(field.assetType);
        project->getAssetDatabase().forEachAsset([&](const AssetDatabase::AssetInfo& info) {
            if (expected != AssetType::Unknown && info.type != expected) return;
            paths.push_back(info.path);
        });
        if (expected == AssetType::DataAsset && !field.ptrTypeName.empty()) {
            paths.erase(std::remove_if(paths.begin(), paths.end(), [&](const std::string& path) {
                return DataAssets::classOfFile(project->getProjectPath() / FileUtils::pathFromUtf8(path)) != field.ptrTypeName;
            }), paths.end());
        }
        std::sort(paths.begin(), paths.end());
        return paths;
    }

    // a dropped or picked file as the reference `field` takes; false (warned) when it does not fit
    bool referenceFromFile(Project* project, const ScriptProperty& field, const std::string& file, ScriptPropertyValue& out) {
        const std::string relative = project->normalizeToProjectRelative(file).generic_string();
        std::string error;
        if (!DataAssets::fromJson(project, field, nlohmann::json(relative), true, out, error)) {
            Out::warning("%s: %s", field.displayName.empty() ? field.name.c_str() : field.displayName.c_str(), error.c_str());
            return false;
        }
        return true;
    }

    // a prefab or asset reference: its button (a drop target), the picker and None
    bool editReference(Project* project, const ScriptProperty& field, ScriptPropertyValue& value) {
        const bool prefab = field.type == ScriptPropertyType::Prefab;
        const AssetType expected = prefab ? AssetType::Prefab : assetTypeFromName(field.assetType);
        std::string typeLabel = prefab ? "Prefab" : field.assetType.empty() ? "Asset" : field.assetType;
        if (!prefab && !field.ptrTypeName.empty()) typeLabel = field.ptrTypeName;
        AssetRef ref;
        if (const PrefabAsset* p = std::get_if<PrefabAsset>(&value)) {
            ref = AssetRef(p->getPath(), Guid::isValidText(p->getGuid()) ? Guid::parse(p->getGuid()) : Guid());
        } else if (const AssetRef* a = std::get_if<AssetRef>(&value)) {
            ref = *a;
        }
        const ReferenceLabel label = assetLabel(project, ref, expected, typeLabel);
        bool changed = false;

        const float buttonWidth = ImGui::GetFrameHeight();
        const float fieldWidth = std::max(1.0f, ImGui::GetContentRegionAvail().x - 2 * (buttonWidth + ImGui::GetStyle().ItemSpacing.x));
        if (label.missing) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.35f, 0.35f, 1.0f));
        textfit::button((std::string(prefab ? ICON_FA_CUBE " " : ICON_FA_FILE " ") + label.text + "##ref").c_str(), ImVec2(fieldWidth, 0));
        if (label.missing) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", label.tooltip.empty() ? ("Drag a " + typeLabel + " here from the Project window").c_str() : label.tooltip.c_str());
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("resource_files")) {
                const std::vector<std::string> dropped = Util::getStringsFromPayload(payload);
                if (!dropped.empty() && referenceFromFile(project, field, dropped[0], value)) changed = true;
            }
            ImGui::EndDragDropTarget();
        }
        ImGui::SameLine();
        if (ImGui::Button(ICON_FA_CIRCLE_DOT "##pick", ImVec2(buttonWidth, 0))) ImGui::OpenPopup("pick");
        ImGui::SetItemTooltip("Select %s", typeLabel.c_str());
        if (ImGui::BeginPopup("pick")) {
            if (ImGui::Selectable("None", !ref.isSet())) {
                value = prefab ? ScriptPropertyValue(PrefabAsset()) : ScriptPropertyValue(AssetRef());
                changed = true;
            }
            for (const std::string& path : fittingAssets(project, field, prefab)) {
                if (ImGui::Selectable(path.c_str(), path == ref.path) &&
                        referenceFromFile(project, field, (project->getProjectPath() / FileUtils::pathFromUtf8(path)).string(), value)) {
                    changed = true;
                }
            }
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!ref.isSet());
        if (ImGui::Button(ICON_FA_XMARK "##none", ImVec2(buttonWidth, 0))) {
            value = prefab ? ScriptPropertyValue(PrefabAsset()) : ScriptPropertyValue(AssetRef());
            changed = true;
        }
        ImGui::SetItemTooltip("Set to None");
        ImGui::EndDisabled();
        return changed;
    }

    // a GameObject reference: its name, a drop target from the Hierarchy, None
    // pick: the referrers' property for Pick in Scene (S106 R114), element its list row (-1: none)
    bool editEntity(Project* project, SceneProject* scene, ScriptPropertyValue& value, const ScriptValuePick* pick, int element) {
        EntityReference ref = std::get_if<EntityReference>(&value) ? std::get<EntityReference>(value) : EntityReference{};
        std::string name = "None (GameObject)";
        if (ref.entity != NULL_ENTITY && scene && scene->scene && ref.sceneId == 0) {
            name = scene->scene->isEntityCreated(ref.entity) ? scene->scene->getEntityName(ref.entity) : "Missing (" + std::to_string(ref.entity) + ")";
        } else if (ref.entity != NULL_ENTITY) {
            name = "GameObject " + std::to_string(ref.entity) + (ref.sceneId ? " of scene " + std::to_string(ref.sceneId) : std::string());
        }
        bool changed = false;
        const float buttonWidth = ImGui::GetFrameHeight();
        const bool pickable = pick && project && scene && element >= 0;
        const int buttons = pickable ? 2 : 1;
        textfit::button((ICON_FA_CUBES " " + name + "##entity").c_str(),
                      ImVec2(std::max(1.0f, ImGui::GetContentRegionAvail().x - buttons * (buttonWidth + ImGui::GetStyle().ItemSpacing.x)), 0));
        ImGui::SetItemTooltip("Drag a GameObject here from the Hierarchy");
        if (project && scene && ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("entity", ImGuiDragDropFlags_AcceptBeforeDelivery)) {
                const EntityPayload* entity = reinterpret_cast<const EntityPayload*>(payload->Data);
                // the Inspector's reference rule: this scene or one loaded with it (its parents,
                // children and siblings), else the reference finds nothing when the game runs;
                // another scene's GameObject keeps its scene id
                const std::string problem = referenceDropProblem(*project, *entity, scene->id);
                if (!problem.empty()) {
                    ImGui::SetTooltip("%s", problem.c_str());
                } else if (payload->IsDelivery()) {
                    const uint32_t droppedSceneId = payloadSceneId(*entity, project->getSelectedSceneId());
                    value = EntityReference{entity->entity, droppedSceneId != scene->id ? droppedSceneId : 0u};
                    changed = true;
                }
            }
            ImGui::EndDragDropTarget();
        }
        if (pickable) {
            ImGui::SameLine();
            drawPickInSceneButton(project, scene, pick->referrers, pick->scriptIndex, pick->property, element);
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(ref.entity == NULL_ENTITY);
        if (ImGui::Button(ICON_FA_XMARK "##none", ImVec2(buttonWidth, 0))) {
            value = EntityReference{};
            changed = true;
        }
        ImGui::EndDisabled();
        return changed;
    }

    // the colour field whose Color window session is open (its edits merge into one undo step)
    ImGuiID scriptValueColorSession = 0;

    // a Color3 / Color4 value through the shared colour field (its window, eyedropper and
    // linear storage, as the Inspector's script colours): changed on each live change and on Esc
    // (the original back), editing while its window's session is open
    template <class V>
    bool editScriptColor(V& v, bool alpha, bool& editing) {
        ui::ColorFieldOptions options;
        options.alpha = alpha;
        const ImGuiID id = ImGui::GetID("##v");
        const ui::EditPhase phase = ui::colorField("##v", v, options);
        if (phase == ui::EditPhase::Begin) scriptValueColorSession = id;
        if (phase == ui::EditPhase::Committed || phase == ui::EditPhase::Cancelled) scriptValueColorSession = 0;
        editing |= scriptValueColorSession == id;
        return phase == ui::EditPhase::Changing || phase == ui::EditPhase::Applied || phase == ui::EditPhase::Cancelled;
    }

    // ---- S106 R115: the editors of declared attributes (a range, a multiline box, an enum's names) ----

    const ImVec4 kScriptFieldErrorColor(0.95f, 0.35f, 0.35f, 1.0f);

    // the value fails R45's check (out of range, a name the enum lacks): drawn in the error colour
    bool scriptFieldValueFlagged(const ScriptProperty& field, const ScriptPropertyValue& value) {
        for (const ScriptPropertyIssue& issue : scriptPropertyIssues(field.name, field.type, field.elementType, field.attributes, value)) {
            if (issue.kind != ScriptPropertyIssueKind::RequiredUnset) return true;
        }
        return false;
    }

    // an int with a range: a slider between both bounds, else a drag held to the one bound. Clamped on
    // edit only: a stored value outside stays until changed
    bool scriptFieldEditInt(const ScriptPropertyAttributes& a, ScriptPropertyValue& value) {
        int v = std::get_if<int>(&value) ? std::get<int>(value) : 0;
        const int low = a.hasMin ? static_cast<int>(std::max(std::ceil(a.min), static_cast<double>(INT_MIN))) : INT_MIN;
        const int high = a.hasMax ? static_cast<int>(std::min(std::floor(a.max), static_cast<double>(INT_MAX))) : INT_MAX;
        const float speed = a.step > 0.0 ? static_cast<float>(a.step) : 1.0f;
        bool changed = false;
        if (a.hasMin && a.hasMax) changed = ImGui::SliderInt("##v", &v, low, high, "%d", ImGuiSliderFlags_AlwaysClamp);
        else if (a.hasRange()) changed = ImGui::DragInt("##v", &v, speed, low, high, "%d", ImGuiSliderFlags_AlwaysClamp);
        else changed = ImGui::DragInt("##v", &v, speed);
        if (changed) value = scriptPropertyClamped(a, ScriptPropertyValue(v));
        return changed;
    }

    bool scriptFieldEditFloat(const ScriptPropertyAttributes& a, ScriptPropertyValue& value) {
        float v = std::get_if<float>(&value) ? std::get<float>(value) : 0.0f;
        const float low = a.hasMin ? static_cast<float>(a.min) : -FLT_MAX;
        const float high = a.hasMax ? static_cast<float>(a.max) : FLT_MAX;
        const float speed = a.step > 0.0 ? static_cast<float>(a.step) : 0.01f;
        bool changed = false;
        if (a.hasMin && a.hasMax) changed = ImGui::SliderFloat("##v", &v, low, high, "%.3g", ImGuiSliderFlags_AlwaysClamp);
        else if (a.hasRange()) changed = ImGui::DragFloat("##v", &v, speed, low, high, "%.3g", ImGuiSliderFlags_AlwaysClamp);
        else changed = ImGui::DragFloat("##v", &v, speed);
        if (changed) value = scriptPropertyClamped(a, ScriptPropertyValue(v));
        return changed;
    }

    // `multiline = true`: a box of a few lines
    bool scriptFieldEditMultiline(std::string& value, bool& editing) {
        char buffer[4096];
        std::snprintf(buffer, sizeof(buffer), "%s", value.c_str());
        const bool changed = ImGui::InputTextMultiline("##v", buffer, sizeof(buffer), ImVec2(-FLT_MIN, ImGui::GetTextLineHeight() * 4.5f));
        if (changed) value = buffer;
        editing |= ImGui::IsItemActive();
        return changed;
    }

    // an enum: a dropdown of its names (with their colours); a stored name the list lacks shows as invalid
    bool scriptFieldEditEnum(const ScriptPropertyAttributes& a, ScriptPropertyValue& value) {
        const std::string current = std::get_if<std::string>(&value) ? std::get<std::string>(value) : std::string();
        const bool known = a.enumIndex(current) >= 0;
        const std::string preview = known ? current : (current.empty() ? std::string("(none)") : current) + " (invalid)";
        bool changed = false;
        if (!known) ImGui::PushStyleColor(ImGuiCol_Text, kScriptFieldErrorColor);
        const bool open = inspectorrow::beginCombo("##v", preview);
        if (!known) ImGui::PopStyleColor();
        if (!a.enumError.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("Enum '%s': %s", a.enumModule.c_str(), a.enumError.c_str());
        if (open) {
            for (const ScriptEnumOption& option : a.enumOptions) {
                ImGui::PushID(option.name.c_str());
                if (option.hasColor) {
                    ImGui::ColorButton("##swatch", ImVec4(option.color.x, option.color.y, option.color.z, option.color.w),
                                       ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoBorder,
                                       ImVec2(ImGui::GetTextLineHeight(), ImGui::GetTextLineHeight()));
                    ImGui::SameLine();
                }
                if (ImGui::Selectable(option.name.c_str(), option.name == current) && option.name != current) {
                    value = option.name;
                    changed = true;
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        return changed;
    }

    // ---- end of S106 R115 ----

    // an element of a list being dragged by its handle
    struct ScriptListDrag {
        ImGuiID list;
        int index;
    };

    // one value (not a list)
    bool editSingle(Project* project, SceneProject* scene, const ScriptProperty& field, ScriptPropertyValue& value, bool& editing,
                    const ScriptValuePick* pick = nullptr, int element = -1) {
        ImGui::SetNextItemWidth(-FLT_MIN);
        bool changed = false;
        switch (field.type) {
            case ScriptPropertyType::Bool: {
                bool v = std::get_if<bool>(&value) ? std::get<bool>(value) : false;
                if ((changed = ImGui::Checkbox("##v", &v))) value = v;
                break;
            }
            case ScriptPropertyType::Int:
            case ScriptPropertyType::Float: {
                // S106 R43: a range is a slider (or a clamped drag); a value outside it is drawn as an error
                const bool flagged = scriptFieldValueFlagged(field, value);
                if (flagged) ImGui::PushStyleColor(ImGuiCol_Text, kScriptFieldErrorColor);
                changed = field.type == ScriptPropertyType::Int ? scriptFieldEditInt(field.attributes, value)
                                                                : scriptFieldEditFloat(field.attributes, value);
                if (flagged) ImGui::PopStyleColor();
                UIProbe::item("scriptValue." + field.name);
                break;
            }
            case ScriptPropertyType::String: {
                std::string v = std::get_if<std::string>(&value) ? std::get<std::string>(value) : std::string();
                if (field.attributes.multiline) changed = scriptFieldEditMultiline(v, editing);
                else changed = editString("##v", v, editing);
                if (changed) value = v;
                return changed;
            }
            case ScriptPropertyType::Enum:
                changed = scriptFieldEditEnum(field.attributes, value);
                UIProbe::item("scriptValue." + field.name);
                break;
            case ScriptPropertyType::Vector2: {
                Vector2 v = std::get_if<Vector2>(&value) ? std::get<Vector2>(value) : Vector2(0, 0);
                if ((changed = inspectorrow::dragVector("##v", &v.x, 2, 0.01f))) value = v;
                break;
            }
            case ScriptPropertyType::Vector3: {
                Vector3 v = std::get_if<Vector3>(&value) ? std::get<Vector3>(value) : Vector3(0, 0, 0);
                if ((changed = inspectorrow::dragVector("##v", &v.x, 3, 0.01f))) value = v;
                break;
            }
            case ScriptPropertyType::Color3: {
                Vector3 v = std::get_if<Vector3>(&value) ? std::get<Vector3>(value) : Vector3(0, 0, 0);
                if ((changed = editScriptColor(v, false, editing))) value = v;
                break;
            }
            case ScriptPropertyType::Vector4: {
                Vector4 v = std::get_if<Vector4>(&value) ? std::get<Vector4>(value) : Vector4(0, 0, 0, 1);
                if ((changed = inspectorrow::dragVector("##v", &v.x, 4, 0.01f))) value = v;
                break;
            }
            case ScriptPropertyType::Color4: {
                Vector4 v = std::get_if<Vector4>(&value) ? std::get<Vector4>(value) : Vector4(0, 0, 0, 1);
                if ((changed = editScriptColor(v, true, editing))) value = v;
                break;
            }
            case ScriptPropertyType::Prefab:
            case ScriptPropertyType::Asset:
                return editReference(project, field, value);
            case ScriptPropertyType::EntityReference:
                return editEntity(project, scene, value, pick, element);
            case ScriptPropertyType::List:
                break;
        }
        editing |= ImGui::IsItemActive();
        return changed;
    }

}

ScriptValueEdit jasperengine::editor::drawScriptValue(Project* project, SceneProject* scene, const ScriptProperty& field, ScriptPropertyValue& value,
                                                      const std::string& id, const ScriptValuePick* pick) {
    ScriptValueEdit edit;
    ImGui::PushID(id.c_str());
    if (field.type != ScriptPropertyType::List) {
        edit.changed = editSingle(project, scene, field, value, edit.editing);
        ImGui::PopID();
        return edit;
    }

    // a list: its size, then one row per element (Unity's reorderable list)
    ScriptPropertyList list = std::get_if<ScriptPropertyList>(&value) ? std::get<ScriptPropertyList>(value) : ScriptPropertyList();
    const ImGuiID listId = ImGui::GetID("##list");
    ScriptProperty element = field;
    element.type = field.elementType;
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%zu %s", list.items.size(), list.items.size() == 1 ? "element" : "elements");
    int move = -1, moveTo = -1, remove = -1, duplicate = -1;
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const float button = ImGui::GetFrameHeight();
    const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
    const float indexWidth = ImGui::CalcTextSize(std::to_string(list.items.empty() ? 0 : list.items.size() - 1).c_str()).x;
    for (size_t i = 0; i < list.items.size(); i++) {
        ImGui::PushID(static_cast<int>(i));
        // the handle: drag it onto another to move the element there; its menu has the rest
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, ImGui::GetStyle().FramePadding.y));
        if (ImGui::Button(ICON_FA_GRIP_LINES "##handle", ImVec2(button, 0))) ImGui::OpenPopup("element_menu");
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("element_menu");
        const ScriptListDrag here{listId, static_cast<int>(i)};
        if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers)) {
            ImGui::SetDragDropPayload("script_list_element", &here, sizeof(here));
            ImGui::Text("Element %zu", i);
            ImGui::EndDragDropSource();
        } else {
            ImGui::SetItemTooltip("Drag to reorder, click for more");
        }
        if (ImGui::BeginPopup("element_menu")) {
            if (ImGui::MenuItem("Move Up", nullptr, false, i > 0)) { move = static_cast<int>(i); moveTo = move - 1; }
            if (ImGui::MenuItem("Move Down", nullptr, false, i + 1 < list.items.size())) { move = static_cast<int>(i); moveTo = move + 1; }
            if (ImGui::MenuItem("Duplicate Element")) duplicate = static_cast<int>(i);
            if (ImGui::MenuItem("Delete Element")) remove = static_cast<int>(i);
            ImGui::EndPopup();
        }
        ImGui::SameLine(0.0f, 0.0f);
        const float valueX = ImGui::GetCursorScreenPos().x + indexWidth + gap;
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%zu", i);
        ImGui::SameLine(0.0f, valueX - ImGui::GetItemRectMax().x);
        // the value fills the line up to its remove button
        const float right = window->WorkRect.Max.x;
        window->WorkRect.Max.x = std::max(valueX + 1.0f, right - button - gap);
        ImGui::BeginGroup();
        ScriptPropertyValue item = scriptPropertyValueOf(list.items[i]);
        if (editSingle(project, scene, element, item, edit.editing, pick, static_cast<int>(i))) {
            list.items[i] = scriptPropertyElementOf(item);
            edit.changed = true;
        }
        ImGui::EndGroup();
        window->WorkRect.Max.x = right;
        ImGui::SameLine(0.0f, std::max(gap, right - button - ImGui::GetItemRectMax().x));
        if (ImGui::Button(ICON_FA_XMARK "##remove", ImVec2(button, 0))) remove = static_cast<int>(i);
        ImGui::SetItemTooltip("Remove element %zu", i);
        // an element dropped anywhere on the line takes its place
        const ImRect line(ImVec2(window->WorkRect.Min.x, ImGui::GetItemRectMin().y), ImVec2(right, ImGui::GetItemRectMax().y));
        if (const ImGuiPayload* dragged = ImGui::GetDragDropPayload(); dragged && dragged->IsDataType("script_list_element") &&
                static_cast<const ScriptListDrag*>(dragged->Data)->list == listId && ImGui::BeginDragDropTargetCustom(line, ImGui::GetID("##line"))) {
            if (const ImGuiPayload* dropped = ImGui::AcceptDragDropPayload("script_list_element")) {
                move = static_cast<const ScriptListDrag*>(dropped->Data)->index;
                moveTo = static_cast<int>(i);
            }
            ImGui::EndDragDropTarget();
        }
        ImGui::PopID();
    }
    if (textfit::button(ICON_FA_PLUS " Add Element##add", ImVec2(std::min(ImGui::GetContentRegionAvail().x, textfit::buttonWidth(ICON_FA_PLUS " Add Element##add")), 0.0f))) {
        list.items.push_back(list.items.empty() ? scriptPropertyElementDefault(field.elementType) : list.items.back());
        edit.changed = true;
    }
    ImGui::SetItemTooltip("Add an element (a copy of the last)");
    if (move >= 0 && move != moveTo && move < static_cast<int>(list.items.size())) {
        auto moved = std::move(list.items[static_cast<size_t>(move)]);
        list.items.erase(list.items.begin() + move);
        list.items.insert(list.items.begin() + moveTo, std::move(moved));
        edit.changed = true;
    }
    if (duplicate >= 0) {
        auto copy = list.items[static_cast<size_t>(duplicate)];
        list.items.insert(list.items.begin() + duplicate + 1, std::move(copy));
        edit.changed = true;
    }
    if (remove >= 0) {
        list.items.erase(list.items.begin() + remove);
        edit.changed = true;
    }
    if (edit.changed) value = std::move(list);
    ImGui::PopID();
    return edit;
}
