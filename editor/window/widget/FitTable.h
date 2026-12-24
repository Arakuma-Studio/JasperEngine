// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// A table for a panel of any width: its main column (a name, a path, a message) never goes and
// keeps a readable width; the others leave, the least needed first, as the panel narrows, and come
// back when it widens. What a row does not show is in its tooltip. The columns the user hides from
// the header's menu (ImGuiTableFlags_Hideable) stay hidden, and leave their room to the others.
//
//   FitTable table("##history", {{"Message", 12, FitTable::MAIN}, {"Author", 8, 2}, {"Date", 9, 1}});
//   if (table.begin(ImGuiTableFlags_ScrollY)) {
//       for (...) {
//           table.nextRow([&](int column) { return ...; });
//           ImGui::TableNextColumn(); table.text(entry.message);
//           ...
//       }
//       table.end();
//   }

#include "imgui.h"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace jasperengine::editor {

    class FitTable {
    public:
        // the priority of the column that always stays
        static constexpr int MAIN = 1000;
        // of a column that stays too, at its own width (a row's checkbox, its one button)
        static constexpr int KEEP = 999;

        struct Column {
            const char* name;
            float ems;          // its width, in font sizes (wider when its header needs it); of a stretched one the least
            int priority;       // the higher, the longer it stays
            ImGuiTableColumnFlags flags = 0;    // the main column is stretched, the others fixed unless they say so
            float weight = 0.0f;                // a stretched column's share of what is left (0: as its ems)
        };

        FitTable(const char* id, std::vector<Column> columns);

        // The column the rows are sorted by the first time the table shows, and its direction (what the
        // window stored). It always stays too: ImGui forgets the order of a column that goes.
        // Give number columns ImGuiTableColumnFlags_PreferSortDescending: the largest first, as Unity's
        FitTable& sortedBy(int column, bool ascending);

        // BeginTable, the columns and the header row (frozen with ScrollY); end() only when true
        bool begin(ImGuiTableFlags flags, const ImVec2& size = ImVec2(0.0f, 0.0f));
        void end();

        bool isShown(int column) const { return shown[(size_t)column]; }
        bool anyLeftOut() const { return leftOut; }

        // The next row; `value` names a column's value for the tooltip, asked only of the hovered row
        // and only while a column is left out ("" leaves it out of the tooltip)
        void nextRow(const std::function<std::string(int)>& value);
        // Text cut to its cell, the whole in a tooltip (the row's tooltip has it while there is one);
        // a path loses its middle, any other text its end
        void text(std::string_view text, bool path = false) const;

        // Which columns fit in `room`, `padding` being what each takes beyond its width: the decision
        // begin() draws with. A `hidden` column takes no room
        static std::vector<bool> fit(const std::vector<float>& widths, const std::vector<int>& priorities, const std::vector<bool>& hidden, float padding, float room);

        // A row's or a button's label cut to `width` with a stable id: "Some long na…##id"
        static std::string label(std::string_view text, float width, std::string_view id, bool path = false, bool* cut = nullptr);

    private:
        const char* id;
        std::vector<Column> columns;
        std::vector<bool> shown;
        int sortColumn = -1;
        bool sortAscending = false;
        bool leftOut = false;
    };

}
