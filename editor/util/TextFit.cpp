// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "TextFit.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <vector>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    const char* fitEllipsis() {
        ImFont* font = ImGui::GetFont();
        return font && font->IsGlyphInFont((ImWchar)0x2026) ? "\xE2\x80\xA6" : "...";
    }

    float fitTextWidth(const char* begin, const char* end) {
        return ImGui::CalcTextSize(begin, end, false).x;
    }

}

std::string textfit::line(std::string_view text, float width, bool* cut) {
    const char* begin = text.data();
    const char* end = begin + text.size();
    // a line ends at its first break: what follows it is cut too
    const char* newline = begin;
    while (newline < end && *newline != '\n') newline++;
    if (newline == end && fitTextWidth(begin, end) <= width) {
        if (cut) *cut = false;
        return std::string(text);
    }
    if (cut) *cut = true;
    const char* ellipsis = fitEllipsis();
    const float room = width - ImGui::CalcTextSize(ellipsis).x;
    // what fits in the room left beside the ellipsis
    const char* keep = newline;
    ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), room > 0.0f ? room : 0.0f, 0.0f, begin, newline, &keep);
    // no blank before the ellipsis
    while (keep > begin && (keep[-1] == ' ' || keep[-1] == '\t')) keep--;
    return std::string(begin, keep) + ellipsis;
}

std::string textfit::wrapped(std::string_view text, float width, int maxLines, bool* cut) {
    const char* s = text.data();
    const char* end = s + text.size();
    ImFont* font = ImGui::GetFont();
    const float size = ImGui::GetFontSize();
    std::vector<std::string_view> lines;
    while (s < end) {
        const char* lineEnd = font->CalcWordWrapPosition(size, s, end, width);
        if (lineEnd == s && *s != '\n') lineEnd = s + 1;
        while (lineEnd < end && ((unsigned char)*lineEnd & 0xC0) == 0x80) lineEnd++;
        lines.emplace_back(s, (size_t)(lineEnd - s));
        s = ImTextCalcWordWrapNextLineStart(lineEnd, end);
    }
    while (!lines.empty() && lines.back().empty()) lines.pop_back();
    const bool over = maxLines > 0 && (int)lines.size() > maxLines;
    if (cut) *cut = over;
    std::string out;
    const size_t kept = over ? (size_t)maxLines : lines.size();
    for (size_t i = 0; i < kept; i++) {
        if (i) out += '\n';
        if (over && i + 1 == kept) {
            // the rest of the text from here, cut to the last line
            const char* from = lines[i].data();
            out += line(std::string_view(from, (size_t)(end - from)), width);
        } else {
            out += lines[i];
        }
    }
    return out;
}

bool textfit::text(const char* text, float width) {
    if (width <= 0.0f) width = ImGui::GetContentRegionAvail().x;
    bool cut = false;
    const std::string shown = line(text, width, &cut);
    ImGui::TextUnformatted(shown.c_str());
    if (cut && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", text);
    return cut;
}

void textfit::wrappedColored(const ImVec4& color, const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

void textfit::wrappedDisabled(const char* text) {
    wrappedColored(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled), text);
}
