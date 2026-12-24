// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What the Animation and Animator windows keep with the editor layout (imgui.ini, the
// JasperAnimationWindow section): pane sizes and the view shown. A value left at its default is not
// written, and an older layout without it opens as before.

namespace jasperengine::editor {

    struct AnimationUiSettings {
        float clipLabelWidth = -1.0f;       // the property column of a clip, unscaled; < 0: never set
        int clipView = -1;                  // 0 Dopesheet, 1 Curves; < 0: never set
        float entityLabelWidth = -1.0f;     // the property column of an Animation GameObject, unscaled
        float animatorShare = -1.0f;        // the Layers / Parameters pane's share of the Animator window
        bool animatorPane = true;           // that pane shown

        static AnimationUiSettings& get();
        // Marks the layout as changed: call after changing a value
        static void save();
        // Called by the App right after it creates the ImGui context, before the ini is read
        static void registerHandler();
    };

}
