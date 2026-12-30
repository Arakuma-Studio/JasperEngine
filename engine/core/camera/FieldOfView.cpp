// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "camera/FieldOfView.h"

#include "Engine.h"
#include "component/CameraComponent.h"

#include <cmath>

namespace jasperengine{

float viewVerticalFov(const CameraComponent& camera){
    return viewVerticalFov(camera, camera.aspect);
}

float viewVerticalFov(const CameraComponent& camera, float aspect){
    // a render target keeps the shape its camera was given
    if (camera.fovAxis == FieldOfViewAxis::VERTICAL || camera.renderToTexture)
        return camera.yfov;
    const float designAspect = Engine::getDesignAspect();
    if (!(designAspect > 0.0f) || !(aspect > 0.0f) || !std::isfinite(aspect) || aspect == designAspect)
        return camera.yfov;
    if (camera.fovAxis == FieldOfViewAxis::BOTH && aspect > designAspect)
        return camera.yfov;
    return 2.0f * std::atan(std::tan(camera.yfov * 0.5f) * designAspect / aspect);
}

}
