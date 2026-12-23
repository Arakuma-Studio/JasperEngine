// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// FitTable: the main column always stays and keeps its width, the others leave by priority as the
// panel narrows, the user's hidden columns stay hidden, and the first order of a sorted table is
// the one its window stored (real ImGui frames, no display or GPU)

#include <gtest/gtest.h>

#include "window/widget/FitTable.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace FitTableTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    struct TableContext {
        ImGuiContext* previous = ImGui::GetCurrentContext();
        ImGuiContext* context = ImGui::CreateContext();

        TableContext() {
            ImGui::SetCurrentContext(context);
            ImGuiIO& io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.DisplaySize = ImVec2(2000, 800);
            unsigned char* pixels;
            int width, height;
            io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        }

        ~TableContext() {
            ImGui::DestroyContext(context);
            ImGui::SetCurrentContext(previous);
        }

        void frame(float width, const std::function<void()>& draw) {
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImVec2(width, 400));
            ImGui::Begin("Panel");
            draw();
            ImGui::End();
            ImGui::EndFrame();
        }
    };

    const ImGuiTableColumnFlags NUMBER = ImGuiTableColumnFlags_PreferSortDescending;

    std::vector<FitTable::Column> profileColumns() {
        return {{"Name", 12.0f, FitTable::MAIN}, {"Total ms", 5.0f, 5, NUMBER}, {"Self ms", 5.0f, 4, NUMBER}, {"Calls", 4.0f, 3, NUMBER}, {"GC Alloc", 5.0f, 2, NUMBER}};
    }

    struct Drawn {
        std::vector<bool> shown;
        float mainWidth = 0.0f;
        int sortedColumn = -1;
        ImGuiSortDirection direction = ImGuiSortDirection_None;
    };

    Drawn drawProfile(TableContext& ui, float width, int sortColumn, bool ascending) {
        Drawn drawn;
        // two frames: ImGui settles the widths in the second
        for (int i = 0; i < 2; i++) {
            ui.frame(width, [&]() {
                FitTable table("##profile", profileColumns());
                table.sortedBy(sortColumn, ascending);
                if (!table.begin(ImGuiTableFlags_Resizable | ImGuiTableFlags_Sortable | ImGuiTableFlags_ScrollY)) return;
                if (const ImGuiTableSortSpecs* sort = ImGui::TableGetSortSpecs(); sort && sort->SpecsCount > 0) {
                    drawn.sortedColumn = sort->Specs[0].ColumnIndex;
                    drawn.direction = sort->Specs[0].SortDirection;
                }
                drawn.shown.clear();
                for (int c = 0; c < 5; c++) drawn.shown.push_back(table.isShown(c));
                table.nextRow(nullptr);
                ImGui::TableNextColumn();
                drawn.mainWidth = ImGui::GetContentRegionAvail().x;
                table.end();
            });
        }
        return drawn;
    }

}

TEST(FitTable, TheLeastNeededColumnLeavesFirstAndTheMainOneNever) {
    const std::vector<float> widths = {120.0f, 50.0f, 60.0f, 40.0f};
    const std::vector<int> priorities = {FitTable::MAIN, 3, 1, 2};
    const std::vector<bool> none(4, false);
    EXPECT_EQ(FitTable::fit(widths, priorities, none, 10.0f, 400.0f), (std::vector<bool>{true, true, true, true}));
    EXPECT_EQ(FitTable::fit(widths, priorities, none, 10.0f, 300.0f), (std::vector<bool>{true, true, false, true}));
    EXPECT_EQ(FitTable::fit(widths, priorities, none, 10.0f, 200.0f), (std::vector<bool>{true, true, false, false}));
    // not even the main one fits
    EXPECT_EQ(FitTable::fit(widths, priorities, none, 10.0f, 80.0f), (std::vector<bool>{true, false, false, false}));
    // a row's checkbox stays with it
    EXPECT_EQ(FitTable::fit(widths, {FitTable::MAIN, 3, FitTable::KEEP, 2}, none, 10.0f, 80.0f), (std::vector<bool>{true, false, true, false}));
}

TEST(FitTable, AHiddenColumnLeavesItsRoomToTheOthers) {
    const std::vector<float> widths = {120.0f, 50.0f, 60.0f, 40.0f};
    const std::vector<int> priorities = {FitTable::MAIN, 3, 1, 2};
    EXPECT_EQ(FitTable::fit(widths, priorities, {false, true, false, false}, 10.0f, 260.0f), (std::vector<bool>{true, false, true, true}));
}

TEST(FitTable, ANarrowPanelKeepsTheNamesReadable) {
    TableContext ui;
    const float em = 13.0f;   // ImGui's own font
    const Drawn wide = drawProfile(ui, 900.0f, 1, false);
    EXPECT_EQ(wide.shown, (std::vector<bool>{true, true, true, true, true}));
    for (const float width : {500.0f, 340.0f, 260.0f, 220.0f}) {
        const Drawn narrow = drawProfile(ui, width, 1, false);
        EXPECT_GE(narrow.mainWidth, std::min(em * 12.0f, width - 130.0f)) << width;
        EXPECT_TRUE(narrow.shown[0]) << width;
    }
    // and they come back
    EXPECT_EQ(drawProfile(ui, 900.0f, 1, false).shown, wide.shown);
}

TEST(FitTable, TheFirstOrderIsTheStoredOne) {
    {
        TableContext ui;
        const Drawn costliest = drawProfile(ui, 900.0f, 1, false);
        EXPECT_EQ(costliest.sortedColumn, 1);
        EXPECT_EQ(costliest.direction, ImGuiSortDirection_Descending);
    }
    {
        TableContext ui;
        const Drawn cheapest = drawProfile(ui, 900.0f, 2, true);
        EXPECT_EQ(cheapest.sortedColumn, 2);
        EXPECT_EQ(cheapest.direction, ImGuiSortDirection_Ascending);
    }
}

TEST(FitTable, AThirdClickOfATristateTableGoesBackToNoOrder) {
    // Systems: the run order comes back. Its window hands back the order the header has now
    TableContext ui;
    ImGuiSortDirection next = ImGuiSortDirection_Ascending;
    auto draw = [&](bool ascending) {
        ui.frame(900.0f, [&]() {
            FitTable table("##systems", profileColumns());
            table.sortedBy(1, ascending);
            if (!table.begin(ImGuiTableFlags_Sortable | ImGuiTableFlags_SortTristate)) return;
            ImGuiTable* drawn = ImGui::GetCurrentContext()->CurrentTable;
            next = ImGui::TableGetColumnNextSortDirection(&drawn->Columns[1]);
            table.end();
        });
    };
    draw(false);
    draw(false);
    EXPECT_EQ(next, ImGuiSortDirection_Ascending);
    ImGui::NewFrame();
    ImGui::Begin("Panel");
    ImGuiTable* stored = ImGui::TableFindByID(ImGui::GetID("##systems"));
    ASSERT_NE(stored, nullptr);
    stored->Columns[1].SortDirection = ImGuiSortDirection_Ascending;
    ImGui::End();
    ImGui::EndFrame();
    draw(true);
    EXPECT_EQ(next, ImGuiSortDirection_None);
}

TEST(FitTable, TheSortedColumnStaysSoTheOrderDoes) {
    TableContext ui;
    drawProfile(ui, 900.0f, 4, false);
    // GC Alloc is the least needed, but the rows are sorted by it
    for (const float width : {280.0f, 180.0f}) {
        const Drawn narrow = drawProfile(ui, width, 4, false);
        EXPECT_TRUE(narrow.shown[4]) << width;
        EXPECT_FALSE(narrow.shown[1]) << width;
        EXPECT_EQ(narrow.sortedColumn, 4) << width;
        EXPECT_EQ(narrow.direction, ImGuiSortDirection_Descending) << width;
    }
}

TEST(FitTable, ACutLabelKeepsItsId) {
    TableContext ui;
    ui.frame(400.0f, []() {
        bool cut = false;
        EXPECT_EQ(FitTable::label("short", 300.0f, "7", false, &cut), "short##7");
        EXPECT_FALSE(cut);
        const std::string path = FitTable::label("textures/environment/forest/wall_mossy.png", 150.0f, "row", true, &cut);
        EXPECT_TRUE(cut);
        EXPECT_NE(path.find("mossy.png##row"), std::string::npos) << path;
    });
}

}
