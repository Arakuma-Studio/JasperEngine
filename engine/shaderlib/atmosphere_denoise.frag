#version 450

// Atmosphere/Denoise: one 3x3 (or, the Low tier's volumetric fog, 5x5: docs/specs/S101-vapor.md R15)
// depth-aware blur of a reduced-resolution (S, T) target (the volumetric fog, the Screen
// clouds), which removes the static jitter's pattern without bleeding across depth edges: each
// neighbour weighs by a binomial kernel times exp(-|z - zCentre| / (0.05 zCentre)) on the
// linear depths of atmosphere_depth.frag. The fog's neighbours are taken to the centre's depth first
// (includes/far_fog.glsl).

in vec2 v_texcoord;
out vec4 frag_color;

uniform texture2D u_atmosphereTexture;
uniform sampler u_atmosphere_smp;
uniform texture2D u_depthTexture;
uniform sampler u_depth_smp;

uniform u_fs_atmosphereDenoise {
    vec4 target;   // xy 1 / target size, z 1: RGBA8 (compressed) texels, w radius (1: 3x3, 2: 5x5)
    vec4 fog;      // x 1: the volumetric fog (0 the clouds), y far clip
} denoise;

#include "includes/depth_util.glsl"
#include "includes/atmosphere.glsl"
#include "includes/height_fog.glsl"
#include "includes/far_fog.glsl"

// the binomial kernel's weight of an offset: 1 2 1, or 1 4 6 4 1
float binomialWeight(int offset, int radius){
    if (radius == 1)
        return (offset == 0) ? 2.0 : 1.0;
    int a = (offset < 0) ? -offset : offset;
    return (a == 0) ? 6.0 : ((a == 1) ? 4.0 : 1.0);
}

void main(){
    vec2 texel = denoise.target.xy;
    vec2 centre = gl_FragCoord.xy * texel;
    float zCentre = decodeDepth(textureLod(sampler2D(u_depthTexture, u_depth_smp), centre, 0.0));
    float tolerance = 0.05 * max(zCentre, 1e-5);
    vec3 scattering = vec3(0.0);
    float transmittance = 0.0;
    float total = 0.0;
    bool fog = denoise.fog.x > 0.5;
    FarFogRays rays = farFogNoRays();
    FarFog reader = farFogNone();
    float farStart = 1.0;
    if (fog){
        rays = farFogRays(denoise.fog.y);
        reader = farFog(rays, atmosphereTargetUV(centre), zCentre);
        farStart = farFogStart(zCentre, reader.surface, denoise.fog.y);
    }
    int radius = (denoise.target.w > 1.5) ? 2 : 1;
    for (int y = -2; y <= 2; y++){
        if (y < -radius || y > radius)
            continue;
        for (int x = -2; x <= 2; x++){
            if (x < -radius || x > radius)
                continue;
            vec2 uv = centre + vec2(float(x), float(y)) * texel;
            float z = decodeDepth(textureLod(sampler2D(u_depthTexture, u_depth_smp), uv, 0.0));
            float w = binomialWeight(x, radius) * binomialWeight(y, radius) * exp(-abs(z - zCentre) / tolerance);
            vec3 s;
            float t;
            atmosphereUnpack(textureLod(sampler2D(u_atmosphereTexture, u_atmosphere_smp), uv, 0.0), denoise.target.z, s, t);
            if (fog){
                FarFog from = farFogNone();
                if (z > farStart)
                    from = farFog(rays, atmosphereTargetUV(uv), z);
                farFogMove(s, t, from, reader);
                // the sky has no light behind the volumetric distance
                if ((reader.opacity > 0.0 && z >= 0.999999) || (from.opacity > 0.0 && zCentre >= 0.999999))
                    w = 0.0;
            }
            scattering += s * w;
            transmittance += t * w;
            total += w;
        }
    }
    frag_color = atmospherePack(scattering / total, transmittance / total, denoise.target.z);
}
