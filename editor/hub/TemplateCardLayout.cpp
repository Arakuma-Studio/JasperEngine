// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "hub/TemplateCardLayout.h"

#include "Theme.h"
#include "util/TextFit.h"

#include <algorithm>
#include <cmath>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    // a card's wanted and largest width, in unscaled pixels; its picture is 16:9
    constexpr float kTemplateCardWidth = 230.0f;
    constexpr float kTemplateCardWidest = 280.0f;

}

hub::TemplateCardGrid hub::layoutTemplateCards(const std::vector<TemplateCardText>& cards, float width) {
    TemplateCardGrid grid;
    const ImGuiStyle& style = ImGui::GetStyle();
    // as many as fit, stretched over the row; one alone is never wider than the page
    const float wanted = Theme::dpi(kTemplateCardWidth);
    const int columns = std::max(1, (int)((width + style.ItemSpacing.x) / (wanted + style.ItemSpacing.x)));
    const float cardWidth = std::floor(std::clamp((width - (float)(columns - 1) * style.ItemSpacing.x) / (float)columns, 1.0f, Theme::dpi(kTemplateCardWidest)));
    const float pictureHeight = std::floor(cardWidth * 9.0f / 16.0f);
    const ImVec2 padding(Theme::dpi(8.0f), Theme::dpi(6.0f));
    const float lineHeight = ImGui::GetTextLineHeight();
    const float textWidth = std::max(1.0f, cardWidth - 2.0f * padding.x);

    grid.cards.resize(cards.size());
    float rowTop = 0.0f;
    for (size_t rowStart = 0; rowStart < cards.size(); rowStart += (size_t)columns) {
        const size_t rowEnd = std::min(cards.size(), rowStart + (size_t)columns);
        float rowHeight = 0.0f;
        for (size_t i = rowStart; i < rowEnd; i++) {
            TemplateCardRect& card = grid.cards[i];
            bool nameCut = false, descriptionCut = false;
            card.name = textfit::line(cards[i].name, textWidth, &nameCut);
            card.description = textfit::wrapped(cards[i].description, textWidth, MAX_DESCRIPTION_LINES, &descriptionCut);
            card.cut = nameCut || descriptionCut;
            card.wrapWidth = textWidth;
            const float descriptionHeight = card.description.empty() ? 0.0f : ImGui::CalcTextSize(card.description.c_str(), nullptr, false, textWidth).y;
            rowHeight = std::max(rowHeight, pictureHeight + padding.y + lineHeight + descriptionHeight + padding.y);
        }
        for (size_t i = rowStart; i < rowEnd; i++) {
            TemplateCardRect& card = grid.cards[i];
            const float x = (float)(i - rowStart) * (cardWidth + style.ItemSpacing.x);
            card.min = ImVec2(x, rowTop);
            card.max = ImVec2(x + cardWidth, rowTop + rowHeight);
            card.pictureBottom = rowTop + pictureHeight;
            card.namePos = ImVec2(x + padding.x, card.pictureBottom + padding.y);
            card.descriptionPos = ImVec2(card.namePos.x, card.namePos.y + lineHeight);
            grid.size.x = std::max(grid.size.x, card.max.x);
        }
        grid.size.y = rowTop + rowHeight;
        rowTop += rowHeight + style.ItemSpacing.y;
    }
    return grid;
}
