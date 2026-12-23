// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "StatusBar.h"
#include "LoadingWindow.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "external/IconsFontAwesome6.h"
#include "sprite/SpriteAtlasBuilder.h"
#include "render/SystemRender.h"

#include "Theme.h"
#include "io/watch/FileWatchService.h"
#include "reload/HotReloadService.h"
#include "texture/TextureCookQueue.h"
#include "model/ModelCookQueue.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <string>

using namespace jasperengine;
using namespace jasperengine::editor;

std::string StatusBar::transientText;
double StatusBar::transientUntil = 0.0;
std::function<void()> StatusBar::versionControlSegment;
std::function<void()> StatusBar::projectWorkSegment;

void StatusBar::setProjectWorkSegment(std::function<void()> draw) {
    projectWorkSegment = std::move(draw);
}

void StatusBar::setVersionControlSegment(std::function<void()> draw) {
    versionControlSegment = std::move(draw);
}

void StatusBar::setTransientMessage(const std::string& text, double seconds) {
    transientText = text;
    transientUntil = (ImGui::GetCurrentContext() ? ImGui::GetTime() : 0.0) + seconds;
}

std::string StatusBar::getTransientMessage() {
    if (transientText.empty() || !ImGui::GetCurrentContext() || ImGui::GetTime() > transientUntil) {
        return std::string();
    }
    return transientText;
}

StatusBar::StatusBar(std::function<void()> openAssetPipeline)
    : openAssetPipeline(std::move(openAssetPipeline)) {
}

namespace {

    void cancelButton(const char* label, const std::function<void()>& cancel) {
        ImGui::SameLine();
        if (ImGui::SmallButton(label)) cancel();
    }

    void cookSegment() {
        // texture and model cooks (S14 R23, S53 R13), one counter and one cancel:
        // "Cooking textures 12/40 · models 2/5"
        const TextureCookQueue::Progress cooks = TextureCookQueue::get().getProgress();
        const ModelCookQueue::Progress modelCooks = ModelCookQueue::get().getProgress();
        if (cooks.total <= 0 && modelCooks.total <= 0) return;
        if (cooks.total > 0 && modelCooks.total > 0)
            ImGui::Text("Cooking textures %d/%d \xC2\xB7 models %d/%d", cooks.done, cooks.total, modelCooks.done, modelCooks.total);
        else if (cooks.total > 0)
            ImGui::Text("Cooking textures %d/%d", cooks.done, cooks.total);
        else
            ImGui::Text("Cooking models %d/%d", modelCooks.done, modelCooks.total);
        if ((!cooks.current.empty() || !modelCooks.current.empty()) && ImGui::BeginItemTooltip()) {
            if (!cooks.current.empty()) ImGui::Text("Cooking %s", cooks.current.c_str());
            if (!modelCooks.current.empty()) ImGui::Text("Cooking %s", modelCooks.current.c_str());
            ImGui::TextDisabled("Textures and models render from their source until their cook lands.");
            ImGui::EndTooltip();
        }
        cancelButton("Cancel##texture_cooks", []() {
            TextureCookQueue::get().cancelAll();
            ModelCookQueue::get().cancelAll();
        });
    }

    void atlasSegment() {
        // Sprite Atlas builds (S45 R17): "Building sprite atlas ui (2/3 pages)", with Cancel
        const std::string status = sprite::SpriteAtlasBuilder::get().statusText();
        if (status.empty()) return;
        ImGui::TextUnformatted(status.c_str());
        cancelButton("Cancel##sprite_atlas", []() { sprite::SpriteAtlasBuilder::get().cancelAll(); });
    }

    void shaderSegment() {
        // shader and pipeline creation off the render thread (spec S32 R25): "Compiling shaders 3"
        const GpuCreationStats creation = SystemRender::getGpuCreationStats();
        const size_t compiling = creation.pendingShaders + creation.pendingPipelines + creation.pendingWarmDraws;
        if (compiling == 0) return;
        ImGui::Text("Compiling shaders %zu", compiling);
        if (ImGui::BeginItemTooltip()) {
            ImGui::Text("Shader creation: %s", gpuCreationModeName(creation.mode));
            ImGui::Text("%zu shaders, %zu pipelines, %zu warm draws pending", creation.pendingShaders,
                        creation.pendingPipelines, creation.pendingWarmDraws);
            ImGui::Text("Render thread last frame: %.2f ms", creation.lastFrameMainMs);
            textfit::wrappedDisabled("Objects draw a ready variant, or show up, once theirs is created.");
            ImGui::EndTooltip();
        }
    }

    // The width `draw` takes on the line, from a pass that is clipped away: it draws nothing and takes
    // no input. 0 when it has nothing to say now.
    float measure(const std::function<void()>& draw) {
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        const ImVec2 cursor = window->DC.CursorPos;
        const ImVec2 cursorMax = window->DC.CursorMaxPos;
        ImGui::BeginGroup();
        ImGui::PushClipRect(ImVec2(0.0f, 0.0f), ImVec2(0.0f, 0.0f), true);
        ImGui::PushID("measure");
        window->DC.CursorMaxPos = cursor;
        draw();
        const float width = window->DC.CursorMaxPos.x - cursor.x;
        ImGui::PopID();
        ImGui::PopClipRect();
        ImGui::EndGroup();
        window->DC.CursorPos = cursor;
        window->DC.CursorMaxPos = cursorMax;
        window->DC.IsSameLine = false;
        return std::max(0.0f, width);
    }

    void drawItem(const StatusBar::Item& item) {
        if (item.draw) {
            ImGui::BeginGroup();
            item.draw();
            ImGui::EndGroup();
            return;
        }
        ImGui::TextColored(item.color, "%s", item.text.c_str());
        const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip);
        if (ImGui::IsItemHovered() && item.click) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (hovered && !item.tooltip.empty()) ImGui::SetTooltip("%s", item.tooltip.c_str());
        if (item.click && ImGui::IsItemClicked()) item.click();
    }

}

std::vector<StatusBar::Item> StatusBar::workItems() const {
    std::vector<Item> items;
    auto segment = [&items](int priority, std::function<void()> draw) {
        Item item;
        item.priority = priority;
        item.draw = std::move(draw);
        items.push_back(std::move(item));
    };
    segment(80, cookSegment);
    if (projectWorkSegment) segment(80, projectWorkSegment);
    segment(78, atlasSegment);
    segment(70, shaderSegment);
    // shaders, textures, models and sounds preparing in the background (no modal: the editor stays usable)
    segment(76, []() { LoadingWindow::showBuilds(ResourceProgress::hasActiveBuilds()); });
    if (versionControlSegment) segment(60, versionControlSegment);
    return items;
}

StatusBar::Item StatusBar::watcherItem() const {
    const FileWatchService::Stats stats = FileWatchService::get().stats();
    HotReloadService& reloads = HotReloadService::get();
    std::string label = ICON_FA_EYE;
    bool usual = false;
    if (!reloads.getAutoRefresh()) {
        label += " Auto Refresh off: " + std::to_string(reloads.pendingExternalChanges()) + " changes";
    } else if (stats.state == FileWatchService::State::Watching) {
        // as it should be: the icon says it
        usual = true;
    } else if (stats.state == FileWatchService::State::Polling || stats.state == FileWatchService::State::Degraded) {
        char text[64];
        const double seconds = stats.pollInterval.count() / 1000.0;
        std::snprintf(text, sizeof(text), std::fmod(seconds, 1.0) == 0.0 ? " Polling %.0f s" : " Polling %.2g s", seconds);
        label += text;
    } else {
        label = ICON_FA_EYE_SLASH " Not watching files";
    }
    if (reloads.reloadingCount() > 0) {
        label += " Reloading " + std::to_string(reloads.reloadingCount()) + "...";
        usual = false;
    }
    Item item;
    item.priority = usual ? 15 : 62;
    item.draw = [this, label, usual, stats]() {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(usual ? ImGuiCol_TextDisabled : ImGuiCol_Text));
        if (ImGui::SmallButton((label + "##FileWatcher").c_str()) && openAssetPipeline) openAssetPipeline();
        ImGui::PopStyleColor(2);
        if (!ImGui::BeginItemTooltip()) return;
        HotReloadService& service = HotReloadService::get();
        if (usual) ImGui::TextUnformatted(("Watching (" + stats.backend + "): changed files load by themselves").c_str());
        ImGui::Text("File watcher: %s%s", FileWatchService::stateName(stats.state),
                    stats.state == FileWatchService::State::Degraded ? " (native events failed, polling)" : "");
        if (!stats.backend.empty()) ImGui::Text("Backend: %s, %zu watch%s", stats.backend.c_str(), stats.watches, stats.watches == 1 ? "" : "es");
        ImGui::Text("Changes: %llu events, %llu coalesced, %llu own writes ignored, %llu overflows",
                    static_cast<unsigned long long>(stats.events), static_cast<unsigned long long>(stats.coalesced),
                    static_cast<unsigned long long>(stats.echoesSuppressed), static_cast<unsigned long long>(stats.overflows));
        ImGui::Text("Reloads: %llu", static_cast<unsigned long long>(service.reloadCount()));
        if (!service.getAutoRefresh()) ImGui::TextUnformatted("Assets > Refresh (Ctrl+R) applies the changes.");
        ImGui::TextDisabled("Click: Edit > Preferences > Asset Pipeline");
        ImGui::EndTooltip();
    };
    return item;
}

void StatusBar::show(std::vector<Item> items, Message message) {
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    if (!viewport) return;
    const float fontScale = 0.9f;
    const float height = std::floor(ImGui::GetTextLineHeight() * fontScale + Theme::dpi(8.0f));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, Theme::dpi(ImVec2(6.0f, 4.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_TitleBg));
    const bool open = ImGui::BeginViewportSideBar("##Footer", viewport, ImGuiDir_Down, height, flags);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    if (!open) {
        ImGui::End();
        return;
    }
    ImGui::SetWindowFontScale(fontScale);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, Theme::dpi(ImVec2(6.0f, 0.0f)));
    // no frame padding: texts, buttons and bars sit on one line
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Theme::dpi(4.0f), 0.0f));
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 windowPos = ImGui::GetWindowPos();
    // Separator line along the top, like Unity's status bar.
    drawList->AddLine(windowPos, ImVec2(windowPos.x + ImGui::GetWindowWidth(), windowPos.y), ImGui::GetColorU32(ImGuiCol_Border), Theme::dpi(1.0f));

    std::vector<Item> all = workItems();
    std::move(items.begin(), items.end(), std::back_inserter(all));
    all.push_back(watcherItem());

    // the right side first: the message gets what it leaves
    const float gap = Theme::dpi(14.0f);
    const char* more = "\xC2\xBB";   // »
    const float moreWidth = textfit::buttonWidth(more);
    std::vector<float> widths;
    std::vector<int> priorities;
    for (auto it = all.begin(); it != all.end();) {
        const float width = std::max(it->leastWidth, it->draw ? measure(it->draw) : ImGui::CalcTextSize(it->text.c_str()).x);
        if (width <= 0.0f) {
            it = all.erase(it);
            continue;
        }
        widths.push_back(width);
        priorities.push_back(it->priority);
        ++it;
    }
    const std::string transient = getTransientMessage();
    if (!transient.empty()) {
        message = Message();
        message.icon = ICON_FA_CIRCLE_INFO;
        message.iconColor = ImVec4(0.48f, 0.68f, 0.98f, 1.0f);
        message.text = transient;
    }
    const float left = ImGui::GetCursorPosX();
    const float right = ImGui::GetWindowContentRegionMax().x;
    const float room = right - left;
    const float messageRoom = message.text.empty() ? 0.0f : std::min(ImGui::CalcTextSize(message.text.c_str()).x + ImGui::GetFontSize() * 2.0f,
                                                                     std::min(ImGui::GetFontSize() * 22.0f, room * 0.4f)) + gap;
    const std::vector<bool> shown = responsive::fitItems(widths, priorities, gap, room - messageRoom, moreWidth);
    float used = 0.0f;
    bool hidden = false;
    for (size_t i = 0; i < all.size(); i++) {
        if (shown[i]) used += widths[i] + gap;
        else hidden = true;
    }
    if (hidden) used += moreWidth + gap;
    const float start = right - std::max(0.0f, used - gap);

    if (!message.text.empty()) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float width = std::max(1.0f, start - left - gap);
        ImGui::InvisibleButton("##FooterConsole", ImVec2(width, ImGui::GetTextLineHeight()));
        const bool hovered = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked() && message.click) message.click();
        if (hovered && message.click) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const float iconWidth = ImGui::CalcTextSize(message.icon.c_str()).x + Theme::dpi(6.0f);
        bool cut = false;
        const std::string line = textfit::line(message.text, width - iconWidth, &cut);
        if (hovered && (cut || !message.tooltip.empty())) {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 36.0f);
            if (cut) ImGui::TextUnformatted(message.text.c_str());
            if (!message.tooltip.empty()) ImGui::TextDisabled("%s", message.tooltip.c_str());
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
        drawList->AddText(at, ImGui::GetColorU32(message.iconColor), message.icon.c_str());
        const ImVec4 text = ImGui::GetStyleColorVec4(ImGuiCol_Text);
        drawList->AddText(ImVec2(at.x + iconWidth, at.y), ImGui::GetColorU32(hovered ? text : ImVec4(text.x, text.y, text.z, 0.85f)), line.c_str());
        ImGui::SameLine();
    }

    float x = start;
    const float y = ImGui::GetCursorPosY();
    for (size_t i = 0; i < all.size(); i++) {
        if (!shown[i]) continue;
        ImGui::SetCursorPos(ImVec2(x, y));
        ImGui::PushID(static_cast<int>(i));
        drawItem(all[i]);
        ImGui::PopID();
        x += widths[i] + gap;
    }
    if (hidden) {
        ImGui::SetCursorPos(ImVec2(x, y));
        if (ImGui::Button(more)) ImGui::OpenPopup("##FooterMore");
        ImGui::SetItemTooltip("More status: the window is too narrow for all of it");
    }
    ImGui::PopStyleVar(2);
    ImGui::SetWindowFontScale(1.0f);
    if (ImGui::BeginPopup("##FooterMore")) {
        for (size_t i = 0; i < all.size(); i++) {
            if (shown[i]) continue;
            ImGui::PushID(static_cast<int>(i));
            if (all[i].draw) drawItem(all[i]);
            else if (ImGui::MenuItem(all[i].text.c_str(), nullptr, false, all[i].click != nullptr)) all[i].click();
            ImGui::PopID();
        }
        ImGui::EndPopup();
    }
    ImGui::End();
}
