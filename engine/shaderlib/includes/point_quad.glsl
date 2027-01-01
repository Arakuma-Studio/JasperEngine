// Points drawn as instanced screen-facing quads: Direct3D 11 has no point size, and the largest
// point the other APIs draw differs by GPU. A points shader is written for point primitives
// (gl_PointSize in its vertex stage, gl_PointCoord in its fragment stage);
// ShaderVariantCompiler gives those names to the variables below in every points variant, a
// project's fork included, and wraps the vertex main: it runs once per corner, then
// pointQuadExpand moves the corner out. The quad covers the pixels the point did, at one depth.

#ifndef POINT_QUAD_GLSL
#define POINT_QUAD_GLSL

in vec2 a_corner;               // the quad corner, -0.5 .. 0.5

uniform u_vs_pointQuadParams {
    vec4 viewport;              // xy = the pass's viewport in pixels
} pointQuadParams;

out vec2 v_pointQuadCoord;      // gl_PointCoord: 0..1, from the top left

void pointQuadExpand(){
    // no API draws a point under 1 pixel: a far one stays a dot
    gl_Position.xy += a_corner * (2.0 * max(pointQuadSize, 1.0) * gl_Position.w) / pointQuadParams.viewport.xy;
    v_pointQuadCoord = vec2(a_corner.x + 0.5, 0.5 - a_corner.y);
}

#endif
