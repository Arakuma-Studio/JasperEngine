#version 450

// library:camera_projection: the shared vertex path, plus the projecting camera's axes (from its
// rotation, the same at every vertex: flat) and its lens, so no pixel computes a sine. The
// displacement hook only writes them; the position is unchanged.

// the instance colour only: the mesh's vertex colour is not read
#define SURFACE_NO_VERTEX_COLOR
#define SURFACE_DISPLACE
#include "includes/surface_vs.glsl"

uniform u_vs_customParams {
    vec3 projectorRotation; // degrees
    float fieldOfView;      // vertical, degrees
    float aspect;
} customParams;

flat out vec4 v_projectorRight; // w: the frame's half width at distance 1
flat out vec4 v_projectorUp;    // w: its half height
flat out vec3 v_projectorBack;

vec3 surfaceDisplace(vec3 objectPosition, vec3 objectNormal, vec4 color, vec2 uv){
    // the columns of Rz * Ry * Rx, the order of a Transform's Rotation (Quaternion.cpp, ZYX)
    vec3 angles = radians(customParams.projectorRotation);
    vec3 s = sin(angles);
    vec3 c = cos(angles);
    float halfHeight = tan(radians(clamp(customParams.fieldOfView, 1.0, 179.0)) * 0.5);
    v_projectorRight = vec4(c.y * c.z, c.y * s.z, -s.y, halfHeight * max(customParams.aspect, 0.0001));
    v_projectorUp = vec4(c.z * s.y * s.x - s.z * c.x, s.z * s.y * s.x + c.z * c.x, c.y * s.x, halfHeight);
    v_projectorBack = vec3(c.z * s.y * c.x + s.z * s.x, s.z * s.y * c.x - c.z * s.x, c.y * c.x);
    return objectPosition;
}
