// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The Inspector's rows: the label column in panels of every width, when a value goes under its
// label, and that a stacked row really spans its table: what it draws is whole, takes the mouse
// across its width, and leaves the rows after it in their columns. On a real ImGui context, no GPU.

#include <gtest/gtest.h>

#include "util/UiLayoutAudit.h"
#include "window/InspectorRows.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <functional>
#include <set>
#include <string>
#include <vector>

namespace InspectorRowsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using inspectorrow::Field;

namespace {

    struct RowsContext {
        ImGuiContext* previous = ImGui::GetCurrentContext();
        ImGuiContext* context = ImGui::CreateContext();
        ImVec2 size;

        explicit RowsContext(float width) : size(width, 500.0f) {
            ImGui::SetCurrentContext(context);
            ImGuiIO& io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.DisplaySize = ImVec2(1200, 800);
            unsigned char* pixels;
            int w, h;
            io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
            inspectorrow::setLabelShare(0.0f);
            UiLayoutAudit::setRecording(true);
        }

        ~RowsContext() {
            UiLayoutAudit::setRecording(false);
            UiLayoutAudit::takeLabelFindings();
            inspectorrow::setLabelShare(0.0f);
            ImGui::DestroyContext(context);
            ImGui::SetCurrentContext(previous);
        }

        void frame(const std::function<void()>& draw) {
            UiLayoutAudit::takeLabelFindings();
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(10, 10));
            ImGui::SetNextWindowSize(size);
            ImGui::Begin("Panel", nullptr, ImGuiWindowFlags_NoSavedSettings);
            draw();
            ImGui::End();
            ImGui::Render();
        }

        std::string findings() {
            std::vector<UiLayoutAudit::Finding> found = UiLayoutAudit::analyze(*ImGui::GetDrawData());
            for (UiLayoutAudit::Finding& finding : UiLayoutAudit::takeLabelFindings()) found.push_back(finding);
            std::string text;
            for (const UiLayoutAudit::Finding& finding : found) text += finding.kind + " \"" + finding.text + "\" ";
            return text;
        }
    };

}

TEST(InspectorRows, TheLabelColumnIsFortyPercentAndUpToHalfForLongLabels) {
    // the usual widths look as they always have
    EXPECT_FLOAT_EQ(inspectorrow::labelWidth(300, 0, 60, 0, 14, 180), 120);
    EXPECT_FLOAT_EQ(inspectorrow::labelWidth(400, 0, 180, 0, 14, 180), 180);
    EXPECT_FLOAT_EQ(inspectorrow::labelWidth(300, 0, 400, 0, 14, 180), 150);
    EXPECT_FLOAT_EQ(inspectorrow::labelWidth(900, 0, 60, 0, 14, 180), 180);
    // a nested table's value column starts at the same x
    EXPECT_FLOAT_EQ(inspectorrow::labelWidth(300, 20, 60, 0, 14, 180), 100);
    // the user's share, with room left for both columns
    EXPECT_FLOAT_EQ(inspectorrow::labelWidth(400, 0, 180, 0.3f, 14, 180), 120);
    EXPECT_FLOAT_EQ(inspectorrow::labelWidth(200, 0, 60, 0.8f, 14, 180), 116);
}

TEST(InspectorRows, AValueWithoutItsRoomGoesUnderItsLabelAndTheHelpMarkGoesFirst) {
    EXPECT_FALSE(inspectorrow::place(150, 100, 20).stacked);
    EXPECT_TRUE(inspectorrow::place(150, 100, 20).helpBeside);
    EXPECT_FALSE(inspectorrow::place(110, 100, 20).stacked);
    EXPECT_FALSE(inspectorrow::place(110, 100, 20).helpBeside);
    EXPECT_TRUE(inspectorrow::place(90, 100, 20).stacked);
    EXPECT_FALSE(inspectorrow::place(90, 100, 20, false).stacked);
    EXPECT_FALSE(inspectorrow::place(150, 100, 0).helpBeside);
}

TEST(InspectorRows, ANumberDropsDecimalsBeforeItIsCut) {
    RowsContext context(300);
    context.frame([] {
        EXPECT_EQ(inspectorrow::fittedFormat(1.25, "%.2f", 500), "%.2f");
        EXPECT_EQ(inspectorrow::fittedFormat(-100.25, "%.2f\xC2\xB0", ImGui::CalcTextSize("-100\xC2\xB0").x), "%.0f\xC2\xB0");
        EXPECT_EQ(inspectorrow::fittedFormat(3.0, "%d", 1), "%d");
    });
}

TEST(InspectorRows, AStackedRowSpansItsTableAndTheNextRowIsInItsColumns) {
    RowsContext context(220);
    float vector[3] = {-100.25f, 2.0f, 33.125f};
    float number = 1.0f;
    bool on = true;
    ImRect first, last, toggle, field;
    bool stacked = false, toggleStacked = true;
    auto draw = [&] {
        ASSERT_TRUE(inspectorrow::beginTable("rows"));
        inspectorrow::row("Position", inspectorrow::need(Field::Vector3), "Where it is", true);
        stacked = inspectorrow::stacked();
        inspectorrow::dragVector("##position", vector, 3, 0.1f, "%.2f");
        first = ImGui::GetCurrentContext()->LastItemData.Rect;
        inspectorrow::help();
        inspectorrow::row("Visible", inspectorrow::need(Field::Toggle));
        toggleStacked = inspectorrow::stacked();
        ImGui::Checkbox("##visible", &on);
        toggle = ImGui::GetCurrentContext()->LastItemData.Rect;
        inspectorrow::row("Mass", inspectorrow::need(Field::Number), "Kilograms");
        ImGui::DragFloat("##mass", &number);
        field = ImGui::GetCurrentContext()->LastItemData.Rect;
        inspectorrow::help();
        inspectorrow::row("A label far too long for its column", inspectorrow::need(Field::Number));
        ImGui::DragFloat("##long", &number);
        inspectorrow::endTable();
        ImGui::Button("After");
        last = ImGui::GetCurrentContext()->LastItemData.Rect;
    };
    for (int i = 0; i < 3; i++) context.frame(draw);
    EXPECT_EQ(context.findings(), "");
    EXPECT_TRUE(stacked);
    EXPECT_FALSE(toggleStacked);
    const float left = 10 + ImGui::GetStyle().WindowPadding.x;
    const float right = 10 + 220 - ImGui::GetStyle().WindowPadding.x;
    // the vector has the whole line, under its label
    EXPECT_LT(first.Min.x, left + 8);
    EXPECT_GT(first.Max.x, right - 12);
    EXPECT_LE(first.Max.x, right);
    // the rows after it are in the value column again, and what follows the table under it
    EXPECT_GT(toggle.Min.x, left + 60);
    EXPECT_FLOAT_EQ(toggle.Min.x, field.Min.x);
    EXPECT_GT(toggle.Min.y, first.Max.y);
    EXPECT_FLOAT_EQ(last.Min.x, left);
    EXPECT_GT(last.Min.y, field.Max.y);
}

TEST(InspectorRows, AStackedFieldTakesTheMouseOverBothColumns) {
    RowsContext context(220);
    float vector[3] = {0, 0, 0};
    ImRect item;
    bool popup = false, child = false;
    auto draw = [&] {
        ASSERT_TRUE(inspectorrow::beginTable("rows"));
        inspectorrow::row("Position", inspectorrow::need(Field::Vector3));
        inspectorrow::dragVector("##position", vector, 3, 1.0f, "%.2f");
        item = ImGui::GetCurrentContext()->LastItemData.Rect;
        // a popup and a child window opened from a stacked cell
        inspectorrow::row("Texture", 1000.0f);
        if (ImGui::Button("Pick")) ImGui::OpenPopup("pick");
        if (ImGui::BeginPopup("pick")) {
            popup = ImGui::Selectable("None");
            ImGui::EndPopup();
        }
        child = ImGui::BeginChild("name", ImVec2(0, ImGui::GetFrameHeight()));
        ImGui::TextUnformatted("wood.png");
        ImGui::EndChild();
        inspectorrow::row("Mass", inspectorrow::need(Field::Number));
        ImGui::TextUnformatted("1");
        inspectorrow::endTable();
    };
    context.frame(draw);
    context.frame(draw);
    EXPECT_TRUE(child);
    ImGuiIO& io = ImGui::GetIO();
    // the first field, over the label column, then the last, over the value column
    for (float x : {item.Min.x + 20.0f, item.Max.x - 40.0f}) {
        io.AddMousePosEvent(x, item.GetCenter().y);
        context.frame(draw);
        io.AddMouseButtonEvent(0, true);
        context.frame(draw);
        io.AddMousePosEvent(x + 25.0f, item.GetCenter().y);
        context.frame(draw);
        context.frame(draw);
        io.AddMouseButtonEvent(0, false);
        context.frame(draw);
    }
    EXPECT_GT(vector[0], 0.0f);
    EXPECT_FLOAT_EQ(vector[1], 0.0f);
    EXPECT_GT(vector[2], 0.0f);
    EXPECT_EQ(context.findings(), "");
}

TEST(InspectorRows, TheColumnFollowsThePanelAndADragMovesEveryTable) {
    RowsContext context(600);
    float value = 0.0f;
    float x[2] = {};
    auto draw = [&] {
        for (int i = 0; i < 2; i++) {
            ASSERT_TRUE(inspectorrow::beginTable(i ? "second" : "first"));
            inspectorrow::row("Mass", inspectorrow::need(Field::Number));
            ImGui::PushID(i);
            ImGui::DragFloat("##mass", &value);
            ImGui::PopID();
            x[i] = ImGui::GetItemRectMin().x;
            inspectorrow::endTable();
        }
    };
    for (int i = 0; i < 3; i++) context.frame(draw);
    const float wide = x[0];
    context.size.x = 300;
    for (int i = 0; i < 3; i++) context.frame(draw);
    EXPECT_LT(x[0], wide - 20) << "the column kept the width it had in the wide panel";
    const float narrow = x[0];

    const ImGuiTable* table = nullptr;
    ImGuiContext& g = *ImGui::GetCurrentContext();
    for (int i = 0; i < g.Tables.GetMapSize(); i++) {
        if (ImGuiTable* known = g.Tables.TryGetMapData(i)) { table = known; break; }
    }
    ASSERT_NE(table, nullptr);
    ImGuiIO& io = ImGui::GetIO();
    const float divider = table->Columns[0].MaxX;
    const float y = table->OuterRect.GetCenter().y;
    io.AddMousePosEvent(divider, y);
    context.frame(draw);
    context.frame(draw);
    io.AddMouseButtonEvent(0, true);
    context.frame(draw);
    io.AddMousePosEvent(divider + 30, y);
    for (int i = 0; i < 3; i++) context.frame(draw);
    io.AddMouseButtonEvent(0, false);
    for (int i = 0; i < 2; i++) context.frame(draw);
    EXPECT_NEAR(x[0], narrow + 30, 3);
    EXPECT_FLOAT_EQ(x[0], x[1]);
    EXPECT_GT(inspectorrow::labelShare(), 0.0f);
}

TEST(InspectorRows, AStackedRowWithoutALabelLeavesNoBlankLine) {
    RowsContext context(220);
    float above = 0.0f, below = 0.0f;
    for (int i = 0; i < 2; i++) context.frame([&] {
        ASSERT_TRUE(inspectorrow::beginTable("rows"));
        inspectorrow::row("", 1000.0f);
        ImGui::Button("Create New Clip...");
        above = ImGui::GetItemRectMax().y;
        inspectorrow::row("", 1000.0f);
        ImGui::Button("Bake");
        below = ImGui::GetItemRectMin().y;
        inspectorrow::endTable();
    });
    EXPECT_GE(below, above);
    EXPECT_LT(below - above, 10.0f);
}

TEST(InspectorRows, AFieldLeavesRoomForTheButtonAfterIt) {
    for (float width : {240.0f, 400.0f}) {
        RowsContext context(width);
        for (int i = 0; i < 3; i++) context.frame([] {
            ASSERT_TRUE(inspectorrow::beginTable("rows"));
            const float button = ImGui::GetFrameHeight();
            inspectorrow::beginRow(inspectorrow::need(Field::Object), "Its help");
            inspectorrow::label("Color");
            inspectorrow::beginValue(-(button + ImGui::GetStyle().ItemSpacing.x));
            // a field that takes all the room it finds
            ImGui::Button("##field", ImVec2(ImGui::GetContentRegionAvail().x, 0));
            ImGui::SameLine();
            ImGui::Button("+", ImVec2(button, 0));
            inspectorrow::help();
            inspectorrow::endTable();
        });
        EXPECT_EQ(context.findings(), "") << width;
    }
}

TEST(InspectorRows, DraggingTheLabelDragsItsField) {
    RowsContext context(400);
    float mass = 0.0f;
    ImVec2 label;
    int ended = 0;
    auto draw = [&] {
        ASSERT_TRUE(inspectorrow::beginTable("rows"));
        inspectorrow::beginRow(inspectorrow::need(Field::Number), nullptr);
        inspectorrow::label("Mass");
        label = ImGui::GetCurrentContext()->LastItemData.Rect.GetCenter();
        inspectorrow::beginValue();
        inspectorrow::labelDrags("##mass");
        ImGui::DragFloat("##mass", &mass);
        ended += ImGui::IsItemDeactivatedAfterEdit();
        inspectorrow::endTable();
    };
    context.frame(draw);
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(label.x, label.y);
    context.frame(draw);
    context.frame(draw);
    io.AddMouseButtonEvent(0, true);
    context.frame(draw);
    io.AddMousePosEvent(label.x + 30, label.y);
    for (int i = 0; i < 3; i++) context.frame(draw);
    io.AddMouseButtonEvent(0, false);
    for (int i = 0; i < 2; i++) context.frame(draw);
    EXPECT_GT(mass, 0.0f);
    EXPECT_EQ(ended, 1) << "a drag of the label is one edit";
}

TEST(InspectorRows, MixedValuesShowADash) {
    RowsContext context(300);
    context.frame([] {
        EXPECT_STREQ(inspectorrow::displayFormat("##x", 12.5, "%.2f", 80, true), "\xE2\x80\x94");
        EXPECT_STREQ(inspectorrow::displayFormat("##x", 12.5, "%.2f", 80, false), "%.2f");
    });
}

TEST(InspectorRows, TheSearchTakesWordsInAnyCaseAndKeepsWhatIsDrawn) {
    RowsContext context(300);
    std::set<std::string> drawn;
    inspectorrow::recordLabels(&drawn);
    context.frame([] {
        ASSERT_TRUE(inspectorrow::beginTable("rows"));
        inspectorrow::row("Shadow Distance");
        inspectorrow::noteRow();
        ImGui::TextUnformatted("a note");
        inspectorrow::endTable();
    });
    inspectorrow::recordLabels(nullptr);
    EXPECT_EQ(drawn, std::set<std::string>{"Shadow Distance"});
    inspectorrow::setSearch("  dist SHADOW");
    EXPECT_TRUE(inspectorrow::searchMatches("Shadow Distance"));
    EXPECT_FALSE(inspectorrow::searchMatches("Shadow Fade"));
    inspectorrow::setSearch(" ");
    EXPECT_TRUE(inspectorrow::searchMatches("Shadow Fade"));
}

TEST(InspectorRows, ALabelUnderAKeptHeaderIsNotDragged) {
    // a component's header kept at the top clips the rows that scroll under it (InspectorWindowView.cpp)
    RowsContext context(400);
    float mass = 0.0f;
    ImRect label;
    bool covered = false;
    auto draw = [&] {
        const ImVec2 top = ImGui::GetCursorScreenPos();
        if (covered) ImGui::PushClipRect(ImVec2(top.x, top.y + 40.0f), ImVec2(top.x + 380.0f, top.y + 300.0f), true);
        ASSERT_TRUE(inspectorrow::beginTable("rows"));
        inspectorrow::row("Mass", inspectorrow::need(Field::Number));
        label = ImRect(top, ImVec2(top.x + 60.0f, top.y + 18.0f));
        inspectorrow::labelDrags("##mass");
        ImGui::DragFloat("##mass", &mass);
        inspectorrow::endTable();
        if (covered) ImGui::PopClipRect();
    };
    ImGuiIO& io = ImGui::GetIO();
    for (bool hide : {true, false}) {
        covered = hide;
        mass = 0.0f;
        io.AddMousePosEvent(label.Min.x + 10.0f, label.GetCenter().y);
        for (int i = 0; i < 3; i++) context.frame(draw);
        io.AddMousePosEvent(label.Min.x + 10.0f, label.GetCenter().y);
        context.frame(draw);
        io.AddMouseButtonEvent(0, true);
        context.frame(draw);
        io.AddMousePosEvent(label.Min.x + 50.0f, label.GetCenter().y);
        for (int i = 0; i < 3; i++) context.frame(draw);
        io.AddMouseButtonEvent(0, false);
        for (int i = 0; i < 2; i++) context.frame(draw);
        if (hide) EXPECT_FLOAT_EQ(mass, 0.0f) << "a press on the kept header dragged the field under it";
        else EXPECT_GT(mass, 0.0f);
    }
}

TEST(InspectorRows, AHiddenRowTakesItsButtonsWithIt) {
    RowsContext context(400);
    bool hide = false;
    float before = 0.0f, after = 0.0f;
    int pressed = 0, tooltips = 0;
    ImVec2 button;
    auto draw = [&] {
        ASSERT_TRUE(inspectorrow::beginTable("rows"));
        inspectorrow::row("Mass");
        ImGui::Button("above");
        before = ImGui::GetItemRectMax().y;
        if (hide) inspectorrow::hideRow();
        else {
            inspectorrow::row("Vertex 1");
            ImGui::Button("value");
        }
        // what every list draws after its row, not knowing it was hidden
        ImGui::SameLine();
        if (ImGui::Button("remove")) pressed++;
        if (!hide) button = ImGui::GetCurrentContext()->LastItemData.Rect.GetCenter();
        if (ImGui::IsItemHovered()) tooltips++;
        // and a line of buttons under it, and a note
        inspectorrow::row("");
        if (ImGui::SmallButton("up")) pressed++;
        inspectorrow::noteRow();
        ImGui::TextUnformatted("about the vertex");
        inspectorrow::row("Drag");
        ImGui::Button("below");
        after = ImGui::GetItemRectMin().y;
        inspectorrow::endTable();
    };
    ImGuiIO& io = ImGui::GetIO();
    auto click = [&] {
        io.AddMousePosEvent(button.x, button.y);
        for (int i = 0; i < 2; i++) context.frame(draw);
        io.AddMouseButtonEvent(0, true);
        context.frame(draw);
        io.AddMouseButtonEvent(0, false);
        context.frame(draw);
    };
    for (int i = 0; i < 2; i++) context.frame(draw);
    click();
    EXPECT_EQ(pressed, 1);
    EXPECT_GT(tooltips, 0);
    EXPECT_GT(after - before, 40.0f);

    hide = true;
    pressed = tooltips = 0;
    click();
    EXPECT_EQ(pressed, 0) << "a button of a row that does not show was pressed";
    EXPECT_EQ(tooltips, 0);
    EXPECT_LT(after - before, 8.0f) << "the hidden rows leave no gap, and the row after them shows";
}

TEST(InspectorRows, ARangeHoldsAPastedNumber) {
    EXPECT_DOUBLE_EQ((inspectorrow::Range{0.0, 1.0}.held(3.0)), 1.0);
    EXPECT_DOUBLE_EQ((inspectorrow::Range{0.0, 1.0}.held(-3.0)), 0.0);
    EXPECT_DOUBLE_EQ((inspectorrow::Range{}.held(-3.0)), -3.0);
}

}
