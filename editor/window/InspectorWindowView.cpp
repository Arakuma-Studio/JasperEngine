// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// How the Inspector shows its GameObjects, apart from their rows: the lock, the search over
// components and rows, folding every component at once, the header that stays while a long
// component scrolls, and the menu of a row's label (Copy, Paste, Copy Property Path).

#include "InspectorRows.h"
#include "InspectorWindow.h"

#include "Catalog.h"
#include "Out.h"
#include "Project.h"
#include "Theme.h"
#include "command/CommandHandle.h"
#include "command/type/MultiPropertyCmd.h"
#include "component/ScriptComponent.h"
#include "external/IconsFontAwesome6.h"
#include "mcp/McpValues.h"
#include "reflect/Reflect.h"
#include "util/EntityLabels.h"
#include "util/TextFit.h"
#include "util/UIProbe.h"

#include "imgui.h"
#include "imgui_internal.h"
#include "asset/AssetTypes.h"

#include <algorithm>
#include <limits>
#include <optional>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace jasperengine;
using namespace jasperengine::editor;

// ---- the lock -----------------------------------------------------------------------------------

void editor::InspectorWindow::setLocked(bool locked){
    if (!locked){
        viewLock = ViewLock();
        return;
    }
    SceneProject* sceneProject = project->getScene(project->getSelectedSceneForProperties());
    if (!sceneProject) sceneProject = project->getSelectedScene();
    if (!sceneProject) return;
    viewLock.on = true;
    viewLock.sceneId = sceneProject->id;
    viewLock.entities = project->getSelectedEntities(sceneProject->id);
}

bool editor::InspectorWindow::isLocked() const{
    return viewLock.on;
}

editor::SceneProject* editor::InspectorWindow::lockedScene(){
    if (!viewLock.on) return nullptr;
    SceneProject* sceneProject = project->getScene(viewLock.sceneId);
    if (sceneProject && sceneProject->scene){
        const bool hadObjects = !viewLock.entities.empty();
        viewLock.entities.erase(std::remove_if(viewLock.entities.begin(), viewLock.entities.end(), [&](Entity entity){
            return !sceneProject->scene->isEntityCreated(entity);
        }), viewLock.entities.end());
        if (!hadObjects || !viewLock.entities.empty()) return sceneProject;
    }
    // what it was locked on is gone: it follows the selection again
    viewLock = ViewLock();
    return nullptr;
}

void editor::InspectorWindow::drawLockBanner(SceneProject* sceneProject){
    if (!viewLock.on) return;
    std::string shown = sceneProject->name;
    if (viewLock.entities.size() == 1) shown = entityDisplayName(sceneProject->scene->getEntityName(viewLock.entities[0]), viewLock.entities[0]);
    else if (viewLock.entities.size() > 1) shown = std::to_string(viewLock.entities.size()) + " GameObjects";
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 max(min.x + ImGui::GetContentRegionAvail().x, min.y + ImGui::GetFrameHeight());
    ImVec4 tint = Theme::Colors::WarningText;
    tint.w = 0.28f;
    ImGui::GetWindowDrawList()->AddRectFilled(min, max, ImGui::GetColorU32(tint), style.FrameRounding);
    ImGui::SetCursorScreenPos(ImVec2(min.x + style.FramePadding.x, min.y));
    ImGui::AlignTextToFramePadding();
    textfit::text((ICON_FA_LOCK " Locked: " + shown).c_str(),
                  max.x - min.x - textfit::buttonWidth("Unlock") - style.FramePadding.x - style.ItemSpacing.x);
    ImGui::SameLine();
    ImGui::SetCursorScreenPos(ImVec2(max.x - textfit::buttonWidth("Unlock"), min.y));
    if (ImGui::Button("Unlock##inspector_unlock")) setLocked(false);
    UIProbe::item("inspector.unlock");
    ImGui::SetItemTooltip("Show the selection again");
}

float editor::InspectorWindow::viewButtonsWidth() const{
    return 2.0f * (ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
}

void editor::InspectorWindow::drawViewButtons(){
    const ImVec2 size(ImGui::GetFrameHeight(), ImGui::GetFrameHeight());
    const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
    const auto iconButton = [&](const char* label, bool on){
        ImGui::SameLine(0.0f, gap);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, ImGui::GetStyle().FramePadding.y));
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, Theme::Colors::ButtonActivated);
        const bool pressed = ImGui::Button(label, size);
        if (on) ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return pressed;
    };
    if (iconButton(ICON_FA_MAGNIFYING_GLASS "##inspector_search", rowSearchOpen)){
        if (rowSearchOpen) closeSearch();
        else focusSearch();
    }
    UIProbe::item("inspector.search");
    ImGui::SetItemTooltip("Search components and properties");
    if (iconButton(viewLock.on ? ICON_FA_LOCK "##inspector_lock" : ICON_FA_LOCK_OPEN "##inspector_lock", viewLock.on)) setLocked(!viewLock.on);
    UIProbe::item("inspector.lock");
    ImGui::SetItemTooltip(viewLock.on ? "Unlock: show the selection again" : "Lock: keep showing this while the selection changes");
}

// ---- the search --------------------------------------------------------------------------------

void editor::InspectorWindow::focusSearch(){
    setOpen(true);
    rowSearchOpen = true;
    rowSearchFocus = true;
}

void editor::InspectorWindow::closeSearch(){
    rowSearchOpen = false;
    rowSearchFocus = false;
    rowSearch[0] = '\0';
}

bool editor::InspectorWindow::searching() const{
    return rowSearchOpen && rowSearch[0] != '\0';
}

void editor::InspectorWindow::drawSearchField(){
    const bool before = searching();
    if (rowSearchOpen){
        if (rowSearchFocus) ImGui::SetKeyboardFocusHere();
        rowSearchFocus = false;
        ImGui::SetNextItemWidth(-(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x));
        ImGui::InputTextWithHint("##inspector_search_text", "Search components and properties", rowSearch, sizeof(rowSearch), ImGuiInputTextFlags_EscapeClearsAll);
        UIProbe::item("inspector.searchText");
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, ImGui::GetStyle().FramePadding.y));
        if (ImGui::Button(ICON_FA_XMARK "##inspector_search_close", ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()))) closeSearch();
        ImGui::PopStyleVar();
        ImGui::SetItemTooltip("Close the search");
    }
    const bool now = searching();
    // the scroll it had comes back with the components as they were folded
    if (now && !before && rowSearchScroll < 0.0f) rowSearchScroll = ImGui::GetScrollY();
    if (!now && rowSearchScroll >= 0.0f){
        // once the full height is back
        if (!rowSearchRestoring) rowSearchRestoring = true;
        else {
            ImGui::SetScrollY(rowSearchScroll);
            rowSearchScroll = -1.0f;
            rowSearchRestoring = false;
        }
    }
    rowSearchFound = false;
    inspectorrow::setSearch(now ? rowSearch : "");
}

bool editor::InspectorWindow::componentTitleFound(ComponentType cpType) const{
    return inspectorrow::searchMatches(Catalog::getComponentDisplayName(cpType));
}

bool editor::InspectorWindow::componentRowFound(SceneProject* sceneProject, const std::vector<Entity>& entities, ComponentType cpType) const{
    // the rows it drew while it was open, then what its fields are called
    if (const auto known = drawnRowLabels.find(Catalog::getComponentName(cpType)); known != drawnRowLabels.end()){
        for (const std::string& label : known->second){
            if (inspectorrow::searchMatches(label)) return true;
        }
    }
    if (const reflect::ComponentDesc* desc = reflect::find(cpType)){
        for (const reflect::FieldDesc& field : desc->body.fields){
            if (!(field.flags & (reflect::Hidden | reflect::Derived)) && inspectorrow::searchMatches(reflect::label(field))) return true;
        }
    }
    if (cpType == ComponentType::ScriptComponent && !entities.empty()){
        if (const ScriptComponent* scripts = sceneProject->scene->findComponent<ScriptComponent>(entities.front())){
            for (const ScriptEntry& script : scripts->scripts){
                if (inspectorrow::searchMatches(script.className)) return true;
                for (const ScriptProperty& property : script.properties){
                    if (inspectorrow::searchMatches(property.displayName.empty() ? property.name : property.displayName)) return true;
                }
            }
        }
    }
    return false;
}

bool editor::InspectorWindow::searchHidesRow(const std::string& label) const{
    // (the rows of a popup opened from a row it found all show)
    return rowSearchFilters && !(ImGui::GetCurrentWindow()->Flags & ImGuiWindowFlags_Popup) && !inspectorrow::searchMatches(label);
}

void editor::InspectorWindow::drawSearchResult(){
    if (!searching() || rowSearchFound) return;
    ImGui::Spacing();
    textfit::wrappedDisabled((std::string("Nothing here matches \"") + rowSearch + "\".").c_str());
    if (textfit::button("Clear Search")) closeSearch();
}

bool editor::InspectorWindow::sceneSection(const char* heading){
    std::set<std::string>& labels = drawnRowLabels[std::string("scene ") + heading];
    inspectorrow::recordLabels(&labels);
    if (searching() && !inspectorrow::searchMatches(heading) && std::none_of(labels.begin(), labels.end(), inspectorrow::searchMatches)) return false;
    rowSearchFound = true;
    if (!*heading) return true;
    if (ImGui::CalcTextSize(heading).x + ImGui::GetStyle().SeparatorTextPadding.x * 2.0f > ImGui::GetContentRegionAvail().x){
        ImGui::Separator();
        ImGui::TextWrapped("%s", heading);
    }else{
        ImGui::SeparatorText(heading);
    }
    return true;
}

// ---- folding and the header that stays ----------------------------------------------------------

void editor::InspectorWindow::foldComponents(bool open, std::optional<ComponentType> except){
    // the headers apply it as they are drawn: next frame, all of them
    foldRequest.frame = ImGui::GetFrameCount() + 1;
    foldRequest.open = open;
    foldRequest.except = except;
}

void editor::InspectorWindow::applyFoldRequest(ComponentType cpType) const{
    if (foldRequest.frame != ImGui::GetFrameCount()) return;
    ImGui::SetNextItemOpen(foldRequest.except == cpType ? !foldRequest.open : foldRequest.open, ImGuiCond_Always);
}

bool editor::InspectorWindow::beginStickyHeader(const std::string& key, float headerTop, float headerHeight) const{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const auto height = componentBodyHeights.find(key);
    const float top = window->InnerClipRect.Min.y;
    // only while its body still fills a good part of the panel under it
    if (height == componentBodyHeights.end() || headerTop >= top || headerTop + height->second <= top + 3.0f * headerHeight) return false;
    // what scrolls under it is neither drawn nor clicked
    ImGui::PushClipRect(ImVec2(window->InnerClipRect.Min.x, top + headerHeight), window->InnerClipRect.Max, true);
    return true;
}

void editor::InspectorWindow::endStickyHeader(bool shown, const std::string& key, ComponentType cpType, float headerTop, float headerHeight){
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const ImVec2 after = ImGui::GetCursorScreenPos();
    componentBodyHeights[key] = after.y - headerTop;
    if (!shown) return;
    ImGui::PopClipRect();
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 cursorMax = window->DC.CursorMaxPos;
    const ImVec2 min(window->WorkRect.Min.x, window->InnerClipRect.Min.y);
    const ImVec2 max(window->WorkRect.Max.x, min.y + headerHeight);
    ImGui::SetCursorScreenPos(min);
    ImGui::PushID(key.c_str());
    const bool pressed = ImGui::InvisibleButton("##sticky_header", ImVec2(max.x - min.x, headerHeight));
    ImGui::PopID();
    const bool hovered = ImGui::IsItemHovered();
    ImGui::SetItemTooltip("Back to the top of %s", Catalog::getComponentDisplayName(cpType).c_str());
    ImDrawList* drawList = window->DrawList;
    drawList->AddRectFilled(ImVec2(window->InnerClipRect.Min.x, min.y), ImVec2(window->InnerClipRect.Max.x, max.y), ImGui::GetColorU32(ImGuiCol_WindowBg));
    drawList->AddRectFilled(min, max, ImGui::GetColorU32(hovered ? Theme::Colors::FoldoutHeaderHovered : Theme::Colors::FoldoutHeader), style.FrameRounding);
    drawList->AddLine(ImVec2(min.x, max.y), max, ImGui::GetColorU32(ImGuiCol_Border), Theme::dpi(1.0f));
    const float x = min.x + style.FramePadding.x;
    const float y = min.y + (headerHeight - ImGui::GetFontSize()) * 0.5f;
    const std::string title = std::string(Catalog::getComponentIcon(cpType)) + "  " + Catalog::getComponentDisplayName(cpType);
    const std::string shownTitle = textfit::line(title, max.x - x - style.FramePadding.x);
    drawList->AddText(ImVec2(x, y), ImGui::GetColorU32(ImGuiCol_Text), shownTitle.c_str());
    if (pressed) ImGui::SetScrollY(ImGui::GetScrollY() + headerTop - min.y);
    ImGui::SetCursorScreenPos(after);
    window->DC.CursorMaxPos = cursorMax;
    window->DC.IsSetPos = false;
}

// ---- a row label's menu -------------------------------------------------------------------------

namespace {

    // a pasted number, or each of an array, held to what the row accepts
    void holdPasted(nlohmann::json& value, const inspectorrow::Range& range){
        if (value.is_array()){
            for (nlohmann::json& part : value) holdPasted(part, range);
        }else if (value.is_number()){
            const double number = value.get<double>();
            const double held = range.held(number);
            if (held == number) return;
            if (value.is_number_integer()) value = (long long)held;
            else value = held;
        }
    }

}

bool editor::InspectorWindow::pasteRowValue(const std::string& property, const std::string& text, std::string& error){
    SceneProject* sceneProject = prefabRow.sceneProject;
    const ComponentType component = prefabRow.type;
    const RowSettings& settings = *rowPaste.settings;
    const std::vector<Entity>& entities = *rowPaste.entities;
    if (text.empty() || entities.empty()){
        error = "the clipboard is empty";
        return false;
    }
    const auto dataOf = [&](Entity entity){ return Catalog::findProperty(sceneProject->scene, entity, component, property); };

    // A text is pasted as it is, quotes included. Where the value reads as text (a path, a name),
    // so does the clipboard, unless it holds the JSON of a value with parts
    mcp::McpValues::ReadContext context;
    context.project = project;
    context.scene = sceneProject;
    context.entity = entities.front();
    context.component = component;
    const PropertyData first = dataOf(entities.front());
    nlohmann::json value = text;
    if (first.type != PropertyType::String){
        const nlohmann::json parsed = nlohmann::json::parse(text, nullptr, false);
        const bool reads = first.ref && mcp::McpValues::readProperty(context, property, first).is_string();
        if (!parsed.is_discarded() && (!reads || parsed.is_string() || parsed.is_structured() || parsed.is_null())) value = parsed;
    }
    inspectorrow::Range range;
    if (rowPaste.type == RowPropertyType::FloatPositive || rowPaste.type == RowPropertyType::DoublePositive) range = {0.0, HUGE_VAL};
    if (rowPaste.type == RowPropertyType::Float_0_1) range = {0.0, 1.0};
    if (rowPaste.type == RowPropertyType::Direction) range = {-1.0, 1.0};
    if (settings.floatMin < settings.floatMax) range = {settings.floatMin, settings.floatMax};
    if (rowPaste.type == RowPropertyType::Int && settings.intMin < settings.intMax) range = {(double)settings.intMin, (double)settings.intMax};
    holdPasted(value, range);
    if (settings.sliderValues && value.is_number() && !settings.sliderValues->empty()){
        // the slider's nearest stop
        const double wanted = value.get<double>();
        value = *std::min_element(settings.sliderValues->begin(), settings.sliderValues->end(),
                                  [wanted](int a, int b){ return std::fabs(a - wanted) < std::fabs(b - wanted); });
    }
    if (settings.stringChoices && value.is_string()){
        const auto& choices = *settings.stringChoices;
        if (std::none_of(choices.begin(), choices.end(), [&value](const auto& choice){ return choice.first == value.get<std::string>(); })){
            error = "\"" + value.get<std::string>() + "\" is not one of the choices";
            return false;
        }
    }

    // Record keys a claimed Transform channel instead of moving the GameObject (animation clips 9.R5)
    std::vector<float> channel;
    const nlohmann::json& parts = value.is_object() && value.contains("quat") ? value["quat"] : value;
    if (parts.is_array()){
        for (const nlohmann::json& part : parts) channel.push_back(part.is_number() ? part.get<float>() : 0.0f);
    }
    if (channel.size() == (rowPaste.type == RowPropertyType::Quat ? 4u : 3u) &&
            recordRowEdit(sceneProject, component, property, entities, [&channel](Entity){ return channel; })){
        finishRecordRow();
        return true;
    }

    // the GameObject an {id} names; anything else under "id" (a text from another file, an embedded
    // texture's) is no reference, and what takes the value says so
    std::optional<Entity> referenced;
    if (value.is_object() && value.contains("id") && value["id"].is_number_unsigned() &&
            value["id"].get<uint64_t>() <= std::numeric_limits<Entity>::max()){
        referenced = value["id"].get<Entity>();
    }

    // every command first: a value that does not fit one GameObject is set on none
    std::vector<std::unique_ptr<Command>> made;
    for (Entity entity : entities){
        const PropertyData data = dataOf(entity);
        if (!data.ref) continue;
        if (settings.assetRefusal && value.is_string()) error = settings.assetRefusal(entity, project->makeAssetRef(value.get<std::string>(), AssetPathBase::Assets));
        if (settings.entityRefusal && referenced) error = settings.entityRefusal(entity, *referenced);
        if (referenced && std::count(settings.excludeEntities.begin(), settings.excludeEntities.end(), *referenced)){
            error = "it cannot reference this GameObject";
        }
        if (!error.empty()) return false;
        Command* command = mcp::McpValues::buildPropertyCommand(project, sceneProject->id, entity, component, property, data, value, error, settings.onValueChanged);
        if (!command) return false;
        made.emplace_back(command);
    }
    auto step = std::make_unique<MultiPropertyCmd>();
    for (std::unique_ptr<Command>& command : made){
        if (component != ComponentType::Transform && recordPropertyCommand(sceneProject, component, property, command.get())) continue;
        step->addCommand(std::unique_ptr<Command>(withRowConsequences(sceneProject, component, property, command.release())));
    }
    finishRecordRow();
    if (step->empty()) return true;
    // what the row does on an edit (Mass turns Automatic Mass off) is part of the step
    CommandHistory* history = CommandHandle::get(project->getSelectedSceneId());
    const size_t mark = history->mark();
    history->addCommandNoMerge(step.release());
    history->groupSince(mark);
    return true;
}

void editor::InspectorWindow::drawRowValueItems(const std::string& property){
    SceneProject* sceneProject = prefabRow.sceneProject;
    if (!sceneProject || prefabRow.entities.empty()) return;
    // the text a value is copied as is the one set_properties takes: it can be pasted in a chat or
    // a file, and read from one
    if (ImGui::MenuItem("Copy")){
        const Entity entity = prefabRow.entities.front();
        const PropertyData data = Catalog::findProperty(sceneProject->scene, entity, prefabRow.type, property);
        mcp::McpValues::ReadContext context;
        context.project = project;
        context.scene = sceneProject;
        context.entity = entity;
        context.component = prefabRow.type;
        if (data.ref){
            const nlohmann::json value = mcp::McpValues::readProperty(context, property, data);
            ImGui::SetClipboardText((value.is_string() ? value.get<std::string>() : value.dump()).c_str());
        }
    }
    if (ImGui::MenuItem("Paste", nullptr, false, rowPaste.settings && !prefabRow.readOnly)){
        const char* text = ImGui::GetClipboardText();
        std::string error;
        bool pasted = false;
        try {
            pasted = pasteRowValue(property, text ? text : "", error);
        } catch (const nlohmann::json::exception& e){
            // the clipboard holds anything: a shape no check expected is refused, never the editor's end
            error = std::string("the clipboard does not hold a value for this row (") + e.what() + ")";
        }
        if (!pasted) Out::warning("Paste: %s", error.c_str());
    }
    if (!rowPaste.settings) ImGui::SetItemTooltip("This one is set with its own buttons");
    if (ImGui::MenuItem("Copy Property Path")){
        ImGui::SetClipboardText((Catalog::getComponentName(prefabRow.type, true) + "." + property).c_str());
    }
    ImGui::SetItemTooltip("%s.%s: the name scripts and agents use", Catalog::getComponentName(prefabRow.type, true).c_str(), property.c_str());
}
