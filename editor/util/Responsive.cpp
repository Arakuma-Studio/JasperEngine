// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "Responsive.h"
#include "TextFit.h"

#include "Theme.h"
#include "window/EditorModal.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <numeric>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    // the least a floating window is of use at
    constexpr ImVec2 MIN_WINDOW_EMS(12.0f, 6.0f);

    // the dragged shares, by "<window>/<split id>"
    struct SavedShare {
        float share = 0.5f;
        bool fromIni = false;   // read since the split was last drawn: it takes the value then
    };

    std::map<std::string, SavedShare>& savedShares() {
        static std::map<std::string, SavedShare> shares;
        return shares;
    }

    // the name of the window without what changes with its title ("Name###id" is known by the id)
    std::string splitKey(const char* id) {
        const std::string window = ImGui::GetCurrentWindow()->RootWindow->Name;
        const size_t fixed = window.find("###");
        std::string key = (fixed == std::string::npos ? window : window.substr(fixed)) + "/" + id;
        std::replace_if(key.begin(), key.end(), [](char c) { return c == ']' || c == '[' || c == '\n'; }, '_');
        return key;
    }

}

float responsive::em(float count) {
    return std::floor(ImGui::GetFontSize() * count);
}

// ---- decisions ----------------------------------------------------------------------------------

std::vector<bool> responsive::fitItems(const std::vector<float>& widths, const std::vector<int>& priorities, float spacing, float room, float moreWidth) {
    std::vector<bool> shown(widths.size(), true);
    float total = widths.empty() ? 0.0f : spacing * (float)(widths.size() - 1);
    for (float width : widths) total += width;
    if (total <= room) return shown;

    std::vector<size_t> order(widths.size());
    std::iota(order.begin(), order.end(), size_t(0));
    std::stable_sort(order.begin(), order.end(), [&priorities](size_t a, size_t b) { return priorities[a] > priorities[b]; });
    std::fill(shown.begin(), shown.end(), false);
    float used = moreWidth;
    for (size_t i : order) {
        // the first one that does not fit ends it: a less needed tool never stays in its place
        if (used + spacing + widths[i] > room) break;
        used += spacing + widths[i];
        shown[i] = true;
    }
    return shown;
}

responsive::Panes responsive::paneMode(const ImVec2& room, const ImVec2& minFirst, const ImVec2& minSecond, float gap) {
    if (minFirst.x + gap + minSecond.x <= room.x) return Panes::SideBySide;
    if (minFirst.y + gap + minSecond.y <= room.y) return Panes::Stacked;
    return Panes::Tabs;
}

float responsive::splitSize(float fraction, float total, float minFirst, float minSecond, float gap) {
    const float room = std::max(0.0f, total - gap);
    if (minFirst + minSecond > room) {
        const float both = minFirst + minSecond;
        return both > 0.0f ? std::floor(room * minFirst / both) : 0.0f;
    }
    if (!std::isfinite(fraction)) fraction = 0.5f;
    return std::floor(std::clamp(room * fraction, minFirst, room - minSecond));
}

ImVec2 responsive::fitDialog(const ImVec2& wanted, const ImVec2& screen, float margin) {
    return ImVec2(std::max(1.0f, std::min(wanted.x, screen.x - 2.0f * margin)), std::max(1.0f, std::min(wanted.y, screen.y - 2.0f * margin)));
}

ImVec2 responsive::keepInside(const ImVec2& pos, const ImVec2& size, const ImVec2& screenMin, const ImVec2& screenMax) {
    return ImVec2(std::max(screenMin.x, std::min(pos.x, screenMax.x - size.x)), std::max(screenMin.y, std::min(pos.y, screenMax.y - size.y)));
}

// ---- widgets ------------------------------------------------------------------------------------

responsive::Flow::Flow(float rightReserve) : right(ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x - rightReserve) {}

bool responsive::Flow::next(float width) {
    if (first) {
        first = false;
        return true;
    }
    if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width > right) return false;
    ImGui::SameLine();
    return true;
}

bool responsive::Flow::nextButton(const char* label) {
    return next(textfit::buttonWidth(label));
}

bool responsive::Flow::nextSmallButton(const char* label) {
    return next(textfit::buttonWidth(label));
}

bool responsive::Flow::nextCheckbox(const char* label) {
    const float text = ImGui::CalcTextSize(label, nullptr, true).x;
    return next(ImGui::GetFrameHeight() + (text > 0.0f ? ImGui::GetStyle().ItemInnerSpacing.x + text : 0.0f));
}

bool responsive::Flow::nextText(const char* text) {
    return next(ImGui::CalcTextSize(text).x);
}

float responsive::Flow::fieldWidth(float wanted) const {
    const float left = ImGui::GetCurrentWindow()->WorkRect.Min.x;
    return std::max(1.0f, std::min(wanted, right - left));
}

void responsive::OverflowBar::add(float width, int priority, std::function<void()> draw, std::function<void()> menu) {
    tools.push_back({width, priority, std::move(draw), std::move(menu)});
}

float responsive::OverflowBar::draw(float rightReserve) {
    const char* more = "\xC2\xBB";   // »
    std::vector<float> widths;
    std::vector<int> priorities;
    for (const Tool& tool : tools) {
        widths.push_back(tool.width);
        priorities.push_back(tool.priority);
    }
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float start = ImGui::GetCursorScreenPos().x;
    const std::vector<bool> shown = fitItems(widths, priorities, spacing, ImGui::GetContentRegionAvail().x - rightReserve, textfit::buttonWidth(more));
    ImGui::PushID(id);
    bool first = true;
    bool hidden = false;
    for (size_t i = 0; i < tools.size(); i++) {
        if (!shown[i]) {
            hidden = hidden || tools[i].menu;
            continue;
        }
        if (!first) ImGui::SameLine();
        first = false;
        tools[i].draw();
    }
    if (hidden) {
        if (!first) ImGui::SameLine();
        first = false;
        if (ImGui::Button(more)) ImGui::OpenPopup("##more");
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("More tools: this panel is too narrow for all of them");
        if (ImGui::BeginPopup("##more")) {
            for (size_t i = 0; i < tools.size(); i++) {
                if (!shown[i] && tools[i].menu) tools[i].menu();
            }
            ImGui::EndPopup();
        }
    }
    ImGui::PopID();
    return first ? 0.0f : ImGui::GetItemRectMax().x - start;
}

bool responsive::splitter(const char* id, bool vertical, float length, float total, float* share, float defaultShare, float thickness) {
    if (thickness <= 0.0f) thickness = ImGui::GetStyle().ItemSpacing.x;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, vertical ? ImVec2(thickness, std::max(1.0f, length)) : ImVec2(std::max(1.0f, length), thickness));
    const bool active = ImGui::IsItemActive();
    if (active || ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(vertical ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
        const ImU32 color = ImGui::GetColorU32(active ? ImGuiCol_SeparatorActive : ImGuiCol_SeparatorHovered);
        const float middle = std::floor(thickness * 0.5f);
        const ImVec2 min = vertical ? ImVec2(at.x + middle - 1.0f, at.y) : ImVec2(at.x, at.y + middle - 1.0f);
        const ImVec2 max = vertical ? ImVec2(at.x + middle + 1.0f, at.y + length) : ImVec2(at.x + length, at.y + middle + 1.0f);
        ImGui::GetWindowDrawList()->AddRectFilled(min, max, color);
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        *share = defaultShare;
        return true;
    }
    const float delta = vertical ? ImGui::GetIO().MouseDelta.x : ImGui::GetIO().MouseDelta.y;
    if (!active || delta == 0.0f || total <= 0.0f) return false;
    *share = std::clamp(*share + delta / total, 0.02f, 0.98f);
    return true;
}

void responsive::registerSplitSettings() {
    ImGuiSettingsHandler handler;
    handler.TypeName = "JasperSplit";
    handler.TypeHash = ImHashStr("JasperSplit");
    handler.ClearAllFn = [](ImGuiContext*, ImGuiSettingsHandler*) { savedShares().clear(); };
    handler.ReadOpenFn = [](ImGuiContext*, ImGuiSettingsHandler*, const char* name) -> void* { return &savedShares()[name]; };
    handler.ReadLineFn = [](ImGuiContext*, ImGuiSettingsHandler*, void* entry, const char* line) {
        float share = 0.0f;
        if (std::sscanf(line, "Share=%f", &share) != 1 || !(share > 0.0f && share < 1.0f)) return;
        *static_cast<SavedShare*>(entry) = {share, true};
    };
    handler.WriteAllFn = [](ImGuiContext*, ImGuiSettingsHandler* self, ImGuiTextBuffer* out) {
        for (const auto& [name, saved] : savedShares()) out->appendf("[%s][%s]\nShare=%.3f\n\n", self->TypeName, name.c_str(), saved.share);
    };
    ImGui::AddSettingsHandler(&handler);
}

responsive::Split::Split(const char* id, float* share, int* tab, const char* firstName, const char* secondName, const ImVec2& minFirst, const ImVec2& minSecond,
                         float bottomReserve, ImGuiChildFlags childFlags, float defaultShare)
    : id(id), key(splitKey(id)), share(share), tab(tab), minFirst(minFirst), minSecond(minSecond), room(ImGui::GetContentRegionAvail()), childFlags(childFlags), defaultShare(defaultShare) {
    if (const auto saved = savedShares().find(key); saved != savedShares().end() && saved->second.fromIni) {
        *share = saved->second.share;
        saved->second.fromIni = false;
    }
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    room.y = std::max(1.0f, room.y - bottomReserve);
    panes = paneMode(room, minFirst, minSecond, gap);
    ImGui::PushID(id);
    if (panes == Panes::Tabs) {
        const char* names[2] = {firstName, secondName};
        const float width = std::floor((room.x - gap) * 0.5f);
        for (int i = 0; i < 2; i++) {
            if (i) ImGui::SameLine();
            const bool current = *tab == i;
            if (current) ImGui::PushStyleColor(ImGuiCol_Button, Theme::Colors::ButtonActivated);
            ImGui::PushID(i);
            if (textfit::button(names[i], ImVec2(std::max(1.0f, width), 0.0f))) *tab = i;
            ImGui::PopID();
            if (current) ImGui::PopStyleColor();
        }
        room.y = std::max(1.0f, room.y - ImGui::GetFrameHeightWithSpacing());
    } else {
        const bool side = panes == Panes::SideBySide;
        firstSize = splitSize(*share, side ? room.x : room.y, side ? minFirst.x : minFirst.y, side ? minSecond.x : minSecond.y, gap);
    }
    ImGui::PopID();
}

bool responsive::Split::beginFirst(ImGuiWindowFlags flags) {
    ImGui::PushID(id);
    firstOpen = panes != Panes::Tabs || *tab == 0;
    if (!firstOpen) return false;
    const ImVec2 size = panes == Panes::SideBySide ? ImVec2(firstSize, room.y) : ImVec2(room.x, panes == Panes::Stacked ? firstSize : room.y);
    return ImGui::BeginChild("##first", size, childFlags, flags);
}

void responsive::Split::endFirst() {
    if (firstOpen) ImGui::EndChild();
    if (panes == Panes::Tabs) return;
    const bool side = panes == Panes::SideBySide;
    const ImVec2 spacing = ImGui::GetStyle().ItemSpacing;
    const float gap = spacing.x;
    const float total = (side ? room.x : room.y) - gap;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    if (side) ImGui::SameLine(0.0f, 0.0f);
    else ImGui::SetCursorPosY(ImGui::GetCursorPosY() - spacing.y);   // the splitter takes the child's own spacing
    // from where the bar is drawn, so a drag against a minimum leaves no dead travel behind
    float current = total > 0.0f ? firstSize / total : 0.5f;
    if (splitter("##splitter", side, side ? room.y : room.x, total, &current, defaultShare, gap)) {
        const float least = (side ? minFirst.x : minFirst.y) / std::max(1.0f, total);
        const float most = 1.0f - (side ? minSecond.x : minSecond.y) / std::max(1.0f, total);
        if (least <= most) {
            *share = std::clamp(current, least, most);
            savedShares()[key] = {*share, false};
            ImGui::MarkIniSettingsDirty();
        }
    }
    if (side) ImGui::SameLine(0.0f, 0.0f);
    ImGui::PopStyleVar();
}

bool responsive::Split::beginSecond(ImGuiWindowFlags flags) {
    secondOpen = panes != Panes::Tabs || *tab != 0;
    if (!secondOpen) return false;
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const ImVec2 size = panes == Panes::SideBySide ? ImVec2(std::max(1.0f, room.x - firstSize - gap), room.y)
                        : panes == Panes::Stacked ? ImVec2(room.x, std::max(1.0f, room.y - firstSize - gap)) : room;
    return ImGui::BeginChild("##second", size, childFlags, flags);
}

void responsive::Split::endSecond() {
    if (secondOpen) ImGui::EndChild();
    ImGui::PopID();
}

responsive::Form::Form(float labelEms, float minValueEms) : start(ImGui::GetCursorPosX()) {
    const float room = ImGui::GetContentRegionAvail().x;
    labelWidth = std::min(em(labelEms), std::floor(room * 0.45f));
    stacked = room - labelWidth < em(minValueEms);
}

void responsive::Form::row(const char* label, const char* tooltip, float valueReserve) {
    ImGui::SetCursorPosX(start);
    if (!stacked) ImGui::AlignTextToFramePadding();
    const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
    bool cut = false;
    const std::string shown = textfit::line(label, stacked ? ImGui::GetContentRegionAvail().x : labelWidth - gap, &cut);
    ImGui::TextUnformatted(shown.c_str());
    if ((cut || tooltip) && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
        if (cut) ImGui::TextUnformatted(label);
        if (tooltip) textfit::wrappedColored(ImGui::GetStyleColorVec4(ImGuiCol_Text), tooltip);
        ImGui::EndTooltip();
    }
    if (!stacked) ImGui::SameLine(start + labelWidth);
    ImGui::SetNextItemWidth(std::max(em(2.0f), ImGui::GetContentRegionAvail().x - valueReserve));
}

void responsive::dialogSize(const ImVec2& wantedEms, const ImVec2& minEms) {
    const ImGuiViewport* screen = ImGui::GetMainViewport();
    const float margin = em(0.5f);
    const ImVec2 most = fitDialog(ImVec2(FLT_MAX, FLT_MAX), screen->WorkSize, margin);
    const ImVec2 wanted = fitDialog(ImVec2(em(wantedEms.x), em(wantedEms.y)), screen->WorkSize, margin);
    ImGui::SetNextWindowPos(screen->GetWorkCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(wanted, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(em(minEms.x), most.x), std::min(em(minEms.y), most.y)), most);
}

float responsive::dialogFooterHeight(int rows) {
    return (float)rows * ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y + std::ceil(ImGui::GetFontSize() / 13.0f);   // the separator line
}

int responsive::dialogButtons(std::initializer_list<const char*> labels, int disabledIndex, const char* disabledReason) {
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    float width = em(6.0f);
    for (const char* label : labels) width = std::max(width, textfit::buttonWidth(label));
    const float room = ImGui::GetContentRegionAvail().x;
    const float total = width * (float)labels.size() + spacing * (float)(labels.size() - 1);
    const bool oneRow = total <= room;
    if (oneRow) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + room - total);
    int pressed = -1;
    int i = 0;
    for (const char* label : labels) {
        if (i && oneRow) ImGui::SameLine();
        ImGui::BeginDisabled(i == disabledIndex);
        const float buttonWidth = oneRow ? width : room;
        bool cut = false;
        const std::string shown = textfit::line(label, buttonWidth - 2.0f * ImGui::GetStyle().FramePadding.x, &cut);
        // through EditorModal: an agent's respond_dialog sees and presses the same buttons
        if (EditorModal::button(cut ? (shown + "###" + label).c_str() : label, EditorModal::choiceOf(label).c_str(), ImVec2(buttonWidth, 0.0f))) pressed = i;
        ImGui::EndDisabled();
        if (cut && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", label);
        if (i == disabledIndex && disabledReason && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", disabledReason);
        i++;
    }
    return pressed;
}

void responsive::keepWindowsOnScreen() {
    ImGuiContext* context = ImGui::GetCurrentContext();
    if (!context) return;
    const ImGuiViewport* screen = ImGui::GetMainViewport();
    const ImVec2 min = screen->WorkPos;
    const ImVec2 max(min.x + screen->WorkSize.x, min.y + screen->WorkSize.y);
    if (screen->WorkSize.x < 1.0f || screen->WorkSize.y < 1.0f) return;
    for (ImGuiWindow* window : context->Windows) {
        // opened for the first time without a size of its own, it would take its content's: a sliver, where
        // the content wraps to the window (ImGui hides it for the frame it measures in)
        constexpr ImGuiWindowFlags OWN_SIZE = ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_Popup | ImGuiWindowFlags_NoTitleBar |
                                              ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize;
        if (window->Active && !(window->Flags & OWN_SIZE) && !window->DockIsActive && !window->DockNodeAsHost && window->AutoFitFramesX > 0 && window->AutoFitFramesY > 0) {
            ImGui::SetWindowSize(window, ImMin(ImVec2(em(44.0f), em(30.0f)), screen->WorkSize));
        }
        if (!window->WasActive || window->Hidden || window->Viewport != screen || window->DockIsActive || window->DockNodeAsHost) continue;
        // tooltips, menus and popups place themselves (a dialog does not: centred before it knew its
        // height, a tall one hangs off the bottom); a window without a title bar is placed by its owner
        if (window->Flags & (ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_NoTitleBar)) continue;
        if ((window->Flags & ImGuiWindowFlags_Popup) && !(window->Flags & ImGuiWindowFlags_Modal)) continue;
        if (context->MovingWindow && context->MovingWindow->RootWindow == window) continue;
        // being resized by its border or corner
        if (context->ActiveIdWindow == window && context->ActiveId == ImGui::GetWindowResizeCornerID(window, 0)) continue;
        ImVec2 size = window->SizeFull;
        if (!(window->Flags & (ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_Popup))) {
            size = ImMax(size, ImVec2(em(MIN_WINDOW_EMS.x), em(MIN_WINDOW_EMS.y)));
        }
        size = ImMin(size, screen->WorkSize);
        if (!(window->Flags & ImGuiWindowFlags_AlwaysAutoResize) && (size.x != window->SizeFull.x || size.y != window->SizeFull.y)) ImGui::SetWindowSize(window, size);
        const ImVec2 pos = keepInside(window->Pos, size, min, max);
        if (pos.x != window->Pos.x || pos.y != window->Pos.y) ImGui::SetWindowPos(window, pos);
    }
}

int responsive::emptyState(const char* icon, const char* title, const char* hint, std::initializer_list<const char*> actions) {
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const float left = ImGui::GetCursorPosX();
    const float width = std::min(room.x, em(30.0f));
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    float height = ImGui::CalcTextSize(title, nullptr, false, width).y + spacing;
    if (icon) height += ImGui::GetFontSize() * 2.0f + spacing;
    if (hint) height += ImGui::CalcTextSize(hint, nullptr, false, width).y + spacing;
    if (actions.size()) height += ImGui::GetFrameHeightWithSpacing() + spacing;
    // a third of the way down, where the eye goes; at the top when the panel is short
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::max(0.0f, std::floor((room.y - height) / 3.0f)));

    auto centred = [&](const char* text, bool dim) {
        if (dim) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        // each wrapped line centred, not the block
        const std::string lines = textfit::wrapped(text, width, 0);
        for (size_t begin = 0; begin <= lines.size();) {
            const size_t end = std::min(lines.find('\n', begin), lines.size());
            size_t last = end;
            while (last > begin && lines[last - 1] == ' ') last--;
            const float lineWidth = ImGui::CalcTextSize(lines.data() + begin, lines.data() + last).x;
            ImGui::SetCursorPosX(left + std::max(0.0f, std::floor((room.x - lineWidth) * 0.5f)));
            if (begin) ImGui::SetCursorPosY(ImGui::GetCursorPosY() - spacing);
            ImGui::TextUnformatted(lines.data() + begin, lines.data() + last);
            begin = end + 1;
        }
        if (dim) ImGui::PopStyleColor();
    };
    if (icon) {
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 2.0f);
        centred(icon, true);
        ImGui::PopFont();
    }
    centred(title, false);
    if (hint) centred(hint, true);

    int pressed = -1;
    if (actions.size()) {
        ImGui::Spacing();
        float total = ImGui::GetStyle().ItemSpacing.x * (float)(actions.size() - 1);
        for (const char* action : actions) total += textfit::buttonWidth(action);
        const bool oneRow = total <= room.x;
        int i = 0;
        for (const char* action : actions) {
            if (i && oneRow) ImGui::SameLine();
            else ImGui::SetCursorPosX(left + std::max(0.0f, std::floor((room.x - (oneRow ? total : std::min(room.x, textfit::buttonWidth(action)))) * 0.5f)));
            if (textfit::button(action, ImVec2(std::min(room.x, textfit::buttonWidth(action)), 0.0f))) pressed = i;
            i++;
        }
    }
    return pressed;
}

std::string responsive::middle(std::string_view text, float width, bool* cut) {
    const char* begin = text.data();
    const char* end = begin + text.size();
    if (ImGui::CalcTextSize(begin, end).x <= width) {
        if (cut) *cut = false;
        return std::string(text);
    }
    if (cut) *cut = true;
    ImFont* font = ImGui::GetFont();
    const std::string ellipsis = font && font->IsGlyphInFont((ImWchar)0x2026) ? "\xE2\x80\xA6" : "...";
    const float room = std::max(0.0f, width - ImGui::CalcTextSize(ellipsis.c_str()).x);
    // the end says more than the start: two thirds of the room
    const char* tail = end;
    while (tail > begin) {
        const char* before = tail - 1;
        while (before > begin && ((unsigned char)*before & 0xC0) == 0x80) before--;
        if (ImGui::CalcTextSize(before, end).x > room * 0.66f) break;
        tail = before;
    }
    const char* head = begin;
    font->CalcTextSizeA(ImGui::GetFontSize(), std::max(0.0f, room - ImGui::CalcTextSize(tail, end).x), 0.0f, begin, tail, &head);
    return std::string(begin, head) + ellipsis + std::string(tail, end);
}

bool responsive::pathText(const char* text, float width, bool disabled) {
    if (width <= 0.0f) width = ImGui::GetContentRegionAvail().x;
    bool cut = false;
    const std::string shown = middle(text, width, &cut);
    if (disabled) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextUnformatted(shown.c_str());
    if (disabled) ImGui::PopStyleColor();
    if (cut && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", text);
    return cut;
}

float responsive::tableInnerWidth(float minWidth) {
    return ImGui::GetContentRegionAvail().x >= minWidth ? 0.0f : minWidth;
}
