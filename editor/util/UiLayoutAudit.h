// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Finds text that does not fit its place in a frame the editor drew: text drawn over other text,
// text cut off by the box it is drawn in, labels wider than their widget, values cut to their field,
// widgets past their panel's edge and windows past the screen's. It reads the frame's
// draw lists (every glyph is a quad of the font atlas) and the labels ImGui reports through its
// test-engine hooks, so it sees every window without each one naming its widgets.
//
// With JASPER_UI_LAYOUT_AUDIT=<file> in the editor's environment, the findings of the last frame
// are written to that file as JSON, {"frame": n, "findings": [{"kind", "window", "text", "rect":
// [x0, y0, x1, y1]}]}, in pixels of the editor window, whenever they change: a UI sweep opens each
// surface at several UI scales and window sizes and reads what is wrong where. Without the variable
// every call returns at once (one getenv, cached).
//
// What it cannot see: a text cut where its box's edge falls between two words (no glyph crosses the
// edge), and an input field's text (it scrolls under the caret).

#include <string>
#include <vector>

struct ImDrawData;
struct ImGuiContext;
struct ImRect;

namespace jasperengine::editor::UiLayoutAudit {

    struct Finding {
        // "overlap": glyphs of two texts drawn over each other; "clipped": a text cut off by the
        // clip rectangle of its box (sideways, or at the bottom of a box that cannot scroll);
        // "label": a widget's label wider than the widget; "cut": a combo's value, a number or another
        // text cut to its box; "outside": a widget past the right edge of its panel or table column, with
        // no scrollbar to reach it; "offscreen": a window past its screen's edges
        std::string kind;
        std::string window;   // the ImGui window whose draw list holds it
        std::string text;     // "label" and "cut": the text; the others leave it empty
        float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;   // screen pixels
    };

    // The "overlap" and "clipped" findings of a frame's draw data (after ImGui::Render)
    std::vector<Finding> analyze(const ImDrawData& data);

    // Labels are checked while recording: ImGui's test-engine hooks report each widget's label
    // (UiItemLocator.cpp forwards them to itemInfo). takeLabelFindings returns what was found
    // since the last call.
    void setRecording(bool recording);
    bool recording();
    void itemInfo(ImGuiContext& context, unsigned int id, const char* label);
    void itemAdded(ImGuiContext& context, unsigned int id, const ImRect& rect);
    void textCut(ImGuiContext& context, const char* text, const char* textEnd, const ImRect& box);
    std::vector<Finding> takeLabelFindings();
    // The "offscreen" findings of the windows drawn this frame
    std::vector<Finding> offscreenWindows();

    bool enabled();
    // Once a frame after ImGui::Render, with JASPER_UI_LAYOUT_AUDIT set: every viewport's
    // findings and the labels', written when they changed
    void flush();

}
