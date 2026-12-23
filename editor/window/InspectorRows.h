// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The Inspector's rows: one label column for every table, and a value that always has the room it
// needs. A row says how much its value needs (by the kind of field, never by its current value, so
// rows do not jump while editing); when the value column is narrower, the row stacks: the label on
// a line of its own, the value under it across the whole width. A row's help is its label's
// tooltip, and a "(?)" beside the value while that leaves the value its room.
//
// A row drawn by hand:
//
//   if (inspectorrow::beginTable("scene_time_table", ImGui::CalcTextSize("Fixed Timestep").x)) {
//       if (inspectorrow::row("Fixed Timestep", inspectorrow::need(inspectorrow::Field::Number), help, step != 0.0f)) reset();
//       ImGui::InputFloat("##fixed_timestep", &step);   // its width is set
//       inspectorrow::help();
//       inspectorrow::endTable();
//   }
//
// InspectorWindow::beginTable, propertyHeader and propertyRow draw with this.

#include "imgui.h"

#include <set>
#include <string>
#include <vector>

namespace jasperengine::editor::inspectorrow {

    // ---- decisions (pure: InspectorRowsTest.cpp) ------------------------------------------------

    // The label column's width in a panel of `room`, for a table drawn `indent` in: 40% of the panel
    // (at most `most`), up to half of it for a table with a `longest` label; the user's own `share`
    // of the panel when there is one (0: none). The columns of nested tables end at the same x
    float labelWidth(float room, float indent, float longest, float share, float em, float most);

    struct Place {
        bool stacked = false;    // the value under its label
        bool helpBeside = false; // "(?)" after the value
    };
    // Where a value that needs `need` goes when its column is `column` wide
    Place place(float column, float need, float helpWidth, bool canStack = true);

    // `format` with as many of its decimals as fit `width`: "%.2f" becomes "%.1f" or "%.0f"
    std::string fittedFormat(double value, const char* format, float width);

    // The numbers a row accepts (none: any)
    struct Range {
        double min = 0.0;
        double max = 0.0;
        bool any() const { return !(min < max); }
        // the nearest one it accepts, as the field holds a drag
        double held(double number) const;
    };

    // ---- what a value needs, in pixels ----------------------------------------------------------

    enum class Field {
        Toggle,     // a checkbox, a small button: never stacks
        Number,
        Slider,
        Color,
        Text,       // text, a path, a curve, a gradient
        Object,     // a reference: its name and its buttons
        Vector2,
        Vector3,
        Vector4
    };
    float need(Field field);
    // a dropdown: its longest entry, within reason
    float needCombo(const char* const* names, int count);
    float needCombo(const std::vector<const char*>& names);

    // ---- tables and rows ------------------------------------------------------------------------

    // Two columns, label and value; the divider can be dragged, which moves every table's
    // (double-click: back to the default). False: nothing shows, do not end it
    bool beginTable(const char* id, float longestLabel = 0.0f, ImGuiTableFlags flags = 0);
    void endTable();

    // The next row: its label (with the arrow that resets it, when it can), then the cursor and the
    // next item's width where the value goes. True when the arrow was pressed
    bool row(const char* label, float need = 0.0f, const char* help = nullptr, bool canReset = false);
    // After the value: the row's "(?)", when there is room for it
    void help();
    // A row without a label, for a note or a warning: in the value column, or across the whole row
    // when that is narrow (wide: always)
    void noteRow(bool wide = false);
    // A row the search leaves out, in place of drawing it: no height, and whatever its caller draws
    // after it on its line (a remove button) is neither drawn nor clicked. The unlabelled rows and
    // notes right after it belong to it and go too
    void hideRow();
    // For a row without a label drawn another way: hides it when the row before was hidden
    bool hideIfFollowing();

    // the parts of row(), for a label drawn another way
    void beginRow(float need, const char* help, bool canReset = false);
    bool label(const char* text);             // true when it was cut
    bool resetArrow(const char* id);
    void beginValue(float width = -1.0f);     // > 0: no wider than that, when the column has it; < -1: that much left free after it
    bool stacked();
    // the value's width as beginValue left it, for a second item of the row
    float valueWidth();

    // ---- the search over rows (InspectorWindowView.cpp) -------------------------------------------

    // Labels show where they match ("": no search)
    void setSearch(const std::string& text);
    // Every word of the search is in the label, in any case; true without a search
    bool searchMatches(const std::string& label);
    // Every label drawn from now on is added to `labels` (null: to none)
    void recordLabels(std::set<std::string>* labels);

    // A line of text (printf) that wraps at the edge of its panel or cell
    void noteColored(const ImVec4& color, const char* format, ...) IM_FMTARGS(2);
    void noteDisabled(const char* format, ...) IM_FMTARGS(1);

    // ---- fields ---------------------------------------------------------------------------------

    // Before the numeric drag field of the row, with its label: dragging the row's label drags the
    // field, as in Unity
    void labelDrags(const char* fieldLabel);

    // What a numeric field shows: a dash while the selection's values differ, else the value with the
    // decimals that fit (all of them in a tooltip); the whole format while it is edited
    const char* displayFormat(const char* fieldLabel, double value, const char* format, float width, bool mixed);

    // ImGui::BeginCombo whose shown value ends with an ellipsis where it does not fit, whole in a tooltip
    bool beginCombo(const char* id, const std::string& shown, ImGuiComboFlags flags = 0);

    // The components of a vector: equal fields on one line, two lines of two when four do not fit
    class VectorFields {
    public:
        VectorFields(int count, float width);
        void next();                      // before each component
        float fieldWidth() const { return width; }

    private:
        int perLine;
        int index = 0;
        float width;
    };
    // The bar of an axis inside the last item (x, y, z, w), its name in the bar's tooltip
    void axisBar(int axis);
    // ImGui::DragFloat2/3/4 with the same ids, whose fields keep readable
    bool dragVector(const char* id, float* values, int count, float speed = 1.0f, const char* format = "%.3f");

    // ---- the label column's share, kept in the layout --------------------------------------------

    float labelShare();
    void setLabelShare(float share);
    // before the first frame loads the layout
    void registerSettingsHandler();

}
