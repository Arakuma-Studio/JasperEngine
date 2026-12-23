#version 450

// @shader mesh
// @name "Camera projection"
// @category "Effects"
// @description "Camera mapping: every point of the surface takes the texel of an image that a projecting camera sees there, so a painted or pre-rendered plate lies over simple geometry and the view can move a little. Give the projecting camera's position, rotation and vertical field of view as its GameObject has them, and the image's aspect; from the same camera the plate looks exactly like the image. A projecting camera that moves needs a script that writes these values. Unlit. What the frame does not cover (outside it, behind the camera) takes Outside. It does not know what hid a surface from the projecting camera: that surface takes the texel of what is in front of it."
// @require position color
// @require normals feature=ANGLE_FADE
// @state blend=opaque
// @property tint color (1, 1, 1, 1) "Tint"
// @property projectorPosition vector3 (0, 0, 0) "Camera position (world)"
// @property projectorRotation vector3 (0, 0, 0) "Camera rotation (degrees, as the Transform's)"
// @property fieldOfView range(1, 179) 60 "Camera field of view (vertical, degrees; camera.yfov is radians)"
// @property aspect float 1.777778 "Aspect (the image's width / height)"
// @property outsideColor color (0, 0, 0, 1) "Outside (alpha 0 with a transparent blend: nothing)"
// @property edgeFade range(0, 0.5) 0 "Fade towards the frame's edges (fraction of its size)"
// @property angleFadeStart range(0, 90) 60 "Angle fade start (degrees between the surface and the camera)" feature=ANGLE_FADE
// @property angleFadeEnd range(0, 90) 80 "Angle fade end (degrees: gone from here)" feature=ANGLE_FADE
// @texture u_baseTexture white "Image"
// @feature ANGLE_FADE "Fade on steep surfaces (the image is stretched there)"

// The pixel's world position in the projecting camera's axes (library/camera_projection.vert),
// divided by its distance along the view axis: a perspective division per pixel, so the image
// is straight on large triangles too. The frame is -1 .. 1 both ways, the image's top row up.
//
// Outside the frame, behind the camera, and by the fades, the surface goes to outsideColor. The
// mix weighs each colour by its alpha, so with a transparent blend and an Outside of alpha 0 the
// image fades to nothing without a dark fringe.
//
// ANGLE_FADE fades out surfaces that turn away from the projecting camera, where few texels
// cover a lot of surface, from angleFadeStart to angleFadeEnd (degrees between the normal and the
// direction to the camera); the ones that face away from it are gone.

uniform u_fs_customParams {
    vec4 tint;
    vec4 outsideColor;
    vec3 projectorPosition;
    float edgeFade;
    #ifdef ANGLE_FADE
        float angleFadeStart;
        float angleFadeEnd;
    #endif
} customParams;

uniform texture2D u_baseTexture;
uniform sampler u_base_smp;

in vec3 v_position;
#ifdef ANGLE_FADE
    in vec3 v_normal;
#endif
in vec4 v_color; // the instance colour
flat in vec4 v_projectorRight;
flat in vec4 v_projectorUp;
flat in vec3 v_projectorBack;

out vec4 g_finalColor;

#include "includes/output.glsl"

void main() {
    vec3 fromProjector = v_position - customParams.projectorPosition;
    float depth = -dot(fromProjector, v_projectorBack);
    // (held off 0: the division stays finite, and what is behind is left out below)
    float inverseDepth = 1.0 / max(depth, 0.0001);
    vec2 screen = vec2(dot(fromProjector, v_projectorRight.xyz) / v_projectorRight.w,
                       dot(fromProjector, v_projectorUp.xyz) / v_projectorUp.w) * inverseDepth;
    vec2 uv = vec2(screen.x, -screen.y) * 0.5 + 0.5;

    // held to the border texels' centres: a repeating sampler would mix in the opposite edge.
    // The mip level is the unclamped UV's (before any branch: derivatives need the whole quad)
    vec2 halfTexel = 0.5 / vec2(textureSize(sampler2D(u_baseTexture, u_base_smp), 0));
    vec4 image = sRGBToLinear(textureGrad(sampler2D(u_baseTexture, u_base_smp), clamp(uv, halfTexel, 1.0 - halfTexel), dFdx(uv), dFdy(uv)));
    image *= customParams.tint;

    vec2 toEdge = 0.5 - abs(uv - 0.5);
    float inside = min(toEdge.x, toEdge.y);
    float amount = depth > 0.0001 && inside >= 0.0 ? 1.0 : 0.0;
    amount *= clamp(inside / max(customParams.edgeFade, 0.00001), 0.0, 1.0);

    #ifdef ANGLE_FADE
        float facing = dot(normalize(v_normal), -normalize(fromProjector));
        float from = cos(radians(customParams.angleFadeStart));
        float to = cos(radians(customParams.angleFadeEnd));
        amount *= clamp((facing - to) / max(from - to, 0.0001), 0.0, 1.0);
    #endif

    float imageWeight = image.a * amount;
    float outsideWeight = customParams.outsideColor.a * (1.0 - amount);
    float alpha = imageWeight + outsideWeight;
    vec3 color = (image.rgb * imageWeight + customParams.outsideColor.rgb * outsideWeight) / max(alpha, 0.0001);

    g_finalColor = finalizeStraightColor(vec4(color, alpha) * v_color);
}
