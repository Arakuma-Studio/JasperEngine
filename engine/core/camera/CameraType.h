// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef CAMERA_TYPE_H
#define CAMERA_TYPE_H

namespace jasperengine{

    enum class CameraType{
        CAMERA_UI,
        CAMERA_ORTHO,
        CAMERA_PERSPECTIVE
    };

    // which side of a perspective camera's view keeps its angle when the screen's shape is not the
    // project's (Canvas Size): its height, its width, or the wider of both, so the view of the
    // project's shape stays whole. Unity's Field of View Axis only names the angle the Inspector shows
    enum class FieldOfViewAxis{
        VERTICAL,
        HORIZONTAL,
        BOTH
    };

    // when a render-to-texture camera renders (docs/specs/scene-rendering-controls.md Part B):
    // each frame, when something drawn shows its texture, every updateInterval seconds of scene
    // time, or only after Camera::render()
    enum class CameraUpdateMode{
        EVERY_FRAME,
        WHEN_VISIBLE,
        INTERVAL,
        VIA_SCRIPTING
    };

}

#endif //CAMERA_TYPE_H
