// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#ifndef FIELD_OF_VIEW_H
#define FIELD_OF_VIEW_H

#include "Export.h"

namespace jasperengine{

    struct CameraComponent;

    // The vertical angle (radians) a perspective camera draws with at its current aspect, or at the
    // aspect given: its yfov is the angle at the project's shape (Engine::getDesignAspect), and its
    // Field of View Axis says what another shape keeps. Anything that measures what a camera shows
    // takes this, not yfov.
    JASPERENGINE_API float viewVerticalFov(const CameraComponent& camera);
    JASPERENGINE_API float viewVerticalFov(const CameraComponent& camera, float aspect);

}

#endif //FIELD_OF_VIEW_H
