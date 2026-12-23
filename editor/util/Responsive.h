// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Layout that follows the room a panel has, for every editor window: a panel is as narrow as a
// quarter of a portrait screen or as short as a strip under the Scene view, at any UI scale. Sizes
// are in ems (the current font size), never pixels. The decisions are pure functions, tested without
// a frame (ResponsiveTest.cpp); the widgets on top of them draw with them.
//
//   a row of tools        Flow: what does not fit goes on to the next row
//   a one-row toolbar     OverflowBar: what does not fit goes into a "»" menu, least needed first
//   panes side by side    Split: side by side, stacked, or one at a time under tabs
//   label and value       Form: the label above the value when both do not fit on one line
//   a dialog              dialogSize + dialogFooterHeight: never larger than the screen, its body
//                         scrolls and its buttons stay in view
//   nothing to show       emptyState: says why and offers the next step

#include "imgui.h"

#include <functional>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace jasperengine::editor::responsive {

    // `count` ems in pixels
    float em(float count);

    // ---- decisions ------------------------------------------------------------------------------

    // Which items of a one-row toolbar stay in it: all when they fit; else the ones of the highest
    // priority (ties: the first ones) that fit beside the "»" button of `moreWidth`
    std::vector<bool> fitItems(const std::vector<float>& widths, const std::vector<int>& priorities, float spacing, float room, float moreWidth);

    enum class Panes {
        SideBySide,
        Stacked,
        Tabs     // one at a time
    };
    // Two panes in `room`: side by side when both minimum widths fit, else stacked when both minimum
    // heights do, else one at a time
    Panes paneMode(const ImVec2& room, const ImVec2& minFirst, const ImVec2& minSecond, float gap);

    // The first pane's extent for a split at `fraction` of `total`, each keeping its minimum
    // (when both cannot, they share by their minimums)
    float splitSize(float fraction, float total, float minFirst, float minSecond, float gap);

    // A dialog of `wanted` pixels on a screen of `screen`: inside it with a margin
    ImVec2 fitDialog(const ImVec2& wanted, const ImVec2& screen, float margin);

    // The position nearest to `pos` where a window of `size` is wholly inside the screen (its top left
    // corner when it is larger)
    ImVec2 keepInside(const ImVec2& pos, const ImVec2& size, const ImVec2& screenMin, const ImVec2& screenMax);

    // ---- widgets --------------------------------------------------------------------------------

    // Items one after another that wrap onto further rows: call next(width) before each, the first
    // included, then draw it.
    //
    //   Flow row;
    //   row.nextButton("Record"); if (ImGui::Button("Record")) ...
    //   row.next(em(10)); ImGui::SetNextItemWidth(em(10)); ImGui::InputText(...)
    class Flow {
    public:
        // rightReserve: room kept free at the end of every row
        explicit Flow(float rightReserve = 0.0f);
        // On the current row when `width` fits, else on a new one; true when it stayed
        bool next(float width);
        bool nextButton(const char* label);
        bool nextSmallButton(const char* label);
        bool nextCheckbox(const char* label);   // radio buttons too
        bool nextText(const char* text);
        // The width for a field that wants `wanted`: no wider than a whole row
        float fieldWidth(float wanted) const;
        // Starts a new row for the next item (a group that belongs together)
        void breakRow() { first = true; }

    private:
        float right;
        bool first = true;
    };

    // A toolbar kept on one row. add() each tool in drawing order, then draw(): the ones without room
    // are entries of a "»" menu, in the same order, so no tool is ever out of reach.
    class OverflowBar {
    public:
        explicit OverflowBar(const char* id) : id(id) {}
        // priority: higher stays longer. draw: the widget, at most `width` wide. menu: the same tool as
        // menu items (an empty function: a tool that needs no menu entry, as a separator or a readout)
        void add(float width, int priority, std::function<void()> draw, std::function<void()> menu);
        // In the room left on the line, less rightReserve; returns the width it used
        float draw(float rightReserve = 0.0f);

    private:
        struct Tool {
            float width;
            int priority;
            std::function<void()> draw;
            std::function<void()> menu;
        };
        const char* id;
        std::vector<Tool> tools;
    };

    // Two panes with a splitter between them that keeps their share when the window is resized, and from
    // one session to the next: dragged shares are saved with the window layout (registerSplitSettings).
    //
    //   static float share = 0.3f; static int tab = 0;
    //   Split split("##panes", &share, &tab, "List", "Preview", ImVec2(em(12), em(8)), ImVec2(em(16), em(10)));
    //   if (split.beginFirst()) { ... } split.endFirst();
    //   if (split.beginSecond()) { ... } split.endSecond();
    class Split {
    public:
        Split(const char* id, float* share, int* tab, const char* firstName, const char* secondName, const ImVec2& minFirst, const ImVec2& minSecond,
              float bottomReserve = 0.0f, ImGuiChildFlags childFlags = ImGuiChildFlags_Borders, float defaultShare = 0.35f);
        bool beginFirst(ImGuiWindowFlags flags = 0);
        void endFirst();
        bool beginSecond(ImGuiWindowFlags flags = 0);
        void endSecond();
        Panes mode() const { return panes; }

    private:
        const char* id;
        std::string key;   // in the saved shares
        float* share;
        int* tab;
        ImVec2 minFirst;
        ImVec2 minSecond;
        ImVec2 room;
        ImGuiChildFlags childFlags;
        float defaultShare;
        Panes panes;
        float firstSize = 0.0f;
        bool firstOpen = false;
        bool secondOpen = false;
    };

    // Saves the dragged shares of every Split in ImGui's ini ([JasperSplit][<window>/<id>] Share=0.350), so
    // they come back with the layout. Once per ImGui context, before an ini is loaded
    void registerSplitSettings();

    // A splitter between two regions, `length` long, easy to grab (wider than it looks); double-click
    // puts *share back to defaultShare. vertical: the bar stands upright. True while it changes *share
    bool splitter(const char* id, bool vertical, float length, float total, float* share, float defaultShare, float thickness = 0.0f);

    // Label and value rows with one label column. row() draws the label and leaves the cursor and the
    // next item's width where the value goes: beside the label, or under it when the panel is narrow.
    class Form {
    public:
        // labelEms: the label column's wanted width; it never takes over 45% of the room
        explicit Form(float labelEms = 12.0f, float minValueEms = 9.0f);
        // valueReserve: room kept after the value on its line (a button, a unit)
        void row(const char* label, const char* tooltip = nullptr, float valueReserve = 0.0f);
        bool isStacked() const { return stacked; }

    private:
        float start;
        float labelWidth;
        bool stacked;
    };

    // Before Begin of a dialog: `wantedEms` wide and high the first time it shows, never larger than
    // the screen at any time, centred when it appears
    void dialogSize(const ImVec2& wantedEms, const ImVec2& minEms = ImVec2(18.0f, 8.0f));
    // The height of a dialog's last row (a separator and its buttons): BeginChild("##body", {0, -h})
    float dialogFooterHeight(int rows = 1);
    // The dialog's buttons at the right end of the row, wrapping when they do not fit; the index of the
    // pressed one, or -1; agents answer them too (EditorModal::button, each one's choice is its label's
    // EditorModal::choiceOf). The last is the one Escape stands for, as in Unity (OK, Cancel)
    int dialogButtons(std::initializer_list<const char*> labels, int disabledIndex = -1, const char* disabledReason = nullptr);

    // Keeps every floating window of the main screen reachable: one larger than it shrinks, one past
    // its edge moves in (a layout from another monitor, a smaller editor window). One that opens for the
    // first time with no size of its own gets a comfortable one, and none stays a sliver. Once a frame
    void keepWindowsOnScreen();

    // The middle of an empty panel: an icon (or null), what is missing, how to get it, and up to three
    // buttons; the index of the pressed one, or -1
    int emptyState(const char* icon, const char* title, const char* hint, std::initializer_list<const char*> actions = {});

    // `text` on one line in `width`, its middle left out when it is longer: a path keeps its root and
    // its file name. pathText draws it with the whole text in a tooltip
    std::string middle(std::string_view text, float width, bool* cut = nullptr);
    bool pathText(const char* text, float width = 0.0f, bool disabled = false);

    // A table's inner width for columns that need `minWidth`: with ImGuiTableFlags_ScrollX it scrolls
    // sideways below that instead of crushing them (0 when it fits)
    float tableInnerWidth(float minWidth);

}
