// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The scenes' UI on other screens: Fit Width (the default Scaling Mode) gives a 1280x720 canvas 576
// units of height on a 20:9 phone and 960 on a 4:3 tablet, so UI placed for 16:9 can end up outside.
// check() lays a scene's UI out as a game would on a 20:9 phone, a 16:9 screen and a 4:3 tablet (turned
// for a portrait canvas) and lists the elements that are whole on the project's own canvas and not
// there: outside the screen, or under the strips a phone's camera cutout and rounded corners take.
// UI that is outside on the project's canvas too (a menu waiting to slide in) and what a scroll
// container holds are not problems.
//
// Covered: the elements of a UI scene (RectTransform) and the screen UI Documents of any scene.
// Used by the Scene Check's screen_shapes rule and by every export (a warning, or a note).
//
// Main thread, Edit mode only: the scene is laid out at each shape and put back as it was.

#include "ecs/Entity.h"

#include <string>
#include <vector>

namespace jasperengine::editor {
    class Project;
    struct SceneProject;
}

namespace jasperengine::editor::screenshapes {

    // one shape an element does not fit in
    struct Miss {
        std::string shape;       // "20:9", "16:9", "4:3"; "9:20", "9:16", "3:4" for a portrait canvas
        bool covered = false;    // on the screen, but under the cutout strips
        std::string edge;        // the edge it passes most: "left", "top", "right", "bottom"
        int amount = 0;          // how far, in UI units
    };

    struct Problem {
        Entity entity = NULL_ENTITY;    // the GameObject; an HTML element's UI Document
        std::string element;            // an HTML element: its selector
        std::string text;               // its text, shortened ("" without one)
        std::vector<Miss> misses;       // in the shapes' order

        bool outside() const;           // off the screen in some shape, not only covered
    };

    // cutouts: whether the phone shape has a camera cutout and rounded corners. In hierarchy order;
    // the children of a listed element are not listed. Nothing while a scene plays.
    std::vector<Problem> check(Project* project, SceneProject* sceneProject, bool cutouts);

    // the first text field that a phone's on-screen keyboard covers, laid out on the 20:9 screen with the
    // Device Simulator's keyboard height; "" none. Not one in an inactive GameObject, made by a script, off
    // the screen or scrolled away. No layout for a scene without a text field
    std::string fieldUnderKeyboard(Project* project, SceneProject* sceneProject);

    // "outside the screen at 20:9 (48 units past the bottom) and 4:3 (...)"
    std::string describe(const Problem& problem);
    // every problem of a scene in one line, for the export's log ("" without one)
    std::string summary(const SceneProject& sceneProject, const std::vector<Problem>& problems);

}
