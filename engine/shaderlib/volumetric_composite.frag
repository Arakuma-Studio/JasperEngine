#version 450

// Atmosphere/VolumetricComposite: drawn in the colour pass after the sky composite, a
// fullscreen triangle without depth test over every pixel, twice (composite.params.w: 0 the
// subtract pass, 1 the blend pass). It lays the Screen clouds (S_c, T_c) over the scene and puts
// the volumetric fog (S_v, T_v) of the near part [0, m] of each ray (m = the nearer of the
// surface and the volumetric distance) in place of the analytic height fog (S_a, T_a) the opaque
// surfaces took over that part:
//   colour' = ((colour T_c + C) - A) k + V,   k = T_v / T_a
// where C, A and V are the layers' display colours (premultiplied, as transparent surfaces
// blend: includes/atmosphere.glsl). Where the volumetric fog is the analytic one (no shadow,
// volumes or noise) k is 1 and V is A: the image is the analytic fog's, unchanged
// (docs/specs/S12-atmosphere.md R6). As colour' = colour M + q with M = T_c k and q possibly
// negative, the subtract pass takes max(-q, 0) / M away and the blend pass scales by M and adds
// max(q, 0). Sky pixels have no analytic fog to replace (A = 0).
//
// Over a surface that is an approximation: it took S_a in linear light, and A is not what S_a
// added to its display colour (a display colour is no sum of its parts), so where the volumetric
// fog is darker than the analytic one (shadow) much of the analytic light stays. A pass that can
// read its target (composite.params.w 2: one draw without blending, u_sceneColorTexture the copy
// of the colour target) replaces the fog of a surface in linear light instead (replaceFog). Its
// surfaces left the sun's share of S_a out (heightFogApply), so there S_a is the fog colour's.
//
// S_v also holds the sun's light in the analytic fog behind the near part (volumetric_fog.frag), so
// S_a holds it too, and the layers' opacity is the whole ray's: T_v and T_a times the transmittance of
// that part. k stays the near part's. The far light grows with the depth, and a texel of the reduced
// target has the farthest depth of its pixels: upsample takes it to the pixel's (includes/far_fog.glsl).
//
// The reduced targets upsample joint-bilaterally: the 4 nearest texels weigh bilinearly times
// exp(-|z_low - z_full| / (0.05 z_full)) on linear depths, so the fog of a near silhouette does
// not leak onto the far scene behind it; where every weight vanishes, the texel of the nearest
// depth is taken.

in vec2 v_texcoord;
out vec4 frag_color;

// this pass's full-resolution packed depth (the depth pre-pass)
uniform texture2D u_depthTexture;
uniform sampler u_depth_smp;
uniform texture2D u_fogTexture;
uniform sampler u_fog_smp;
uniform texture2D u_fogDepth;
uniform sampler u_fogDepth_smp;
uniform texture2D u_cloudsTexture;
uniform sampler u_clouds_smp;
uniform texture2D u_cloudsDepth;
uniform sampler u_cloudsDepth_smp;
// the replace pass: the viewport of the colour target as the pass has it so far
uniform texture2D u_sceneColorTexture;
uniform sampler u_sceneColor_smp;

uniform u_fs_volumetricComposite {
    vec4 screenToUV;          // camera uv = gl_FragCoord.xy * xy + zw
    vec4 fogSize;             // xy 1 / fog target size, zw its size
    vec4 cloudsSize;          // xy 1 / clouds target size, zw its size
    vec4 params;              // x 1: fog, y 1: clouds, z 1: RGBA8 (compressed) targets, w 0 subtract / 1 blend / 2 replace pass / 3 multisampled replace pass
    vec4 inverseProjectionZ;  // view distance = dot(z, ndc) / dot(w, ndc)
    vec4 inverseProjectionW;
    vec4 depthInfo;           // x 1 / far clip, yz the first pixel of u_sceneColorTexture
} composite;

#define USE_POST_COLOR
#include "includes/output.glsl"
#include "includes/depth_util.glsl"
#include "includes/atmosphere.glsl"
#include "includes/height_fog.glsl"
#include "includes/far_fog.glsl"

// a texel of a layer (0 the fog, 1 the clouds) and of its linear depth
vec4 layerTexel(int layer, vec2 uv){
    if (layer == 0)
        return textureLod(sampler2D(u_fogTexture, u_fog_smp), uv, 0.0);
    return textureLod(sampler2D(u_cloudsTexture, u_clouds_smp), uv, 0.0);
}

float layerDepth(int layer, vec2 uv){
    if (layer == 0)
        return decodeDepth(textureLod(sampler2D(u_fogDepth, u_fogDepth_smp), uv, 0.0));
    return decodeDepth(textureLod(sampler2D(u_cloudsDepth, u_cloudsDepth_smp), uv, 0.0));
}

// (S, T) of a layer's reduced target at this pixel, by the joint bilateral weights. The fog's texels are
// taken to this pixel's depth (farFogMove); farStart: farFogStart of this pixel. Where the pixel or
// a texel has light from behind the volumetric distance, the sky's texels and the surfaces' do not mix.
void upsample(int layer, vec4 size, vec2 cameraUV, float zFull, FarFog pixel, float farStart, out vec3 scattering, out float transmittance){
    vec2 position = atmosphereTargetUV(cameraUV) * size.zw - 0.5;
    vec2 base = floor(position);
    vec2 f = position - base;
    float tolerance = 0.05 * max(zFull, 1e-5);
    bool sky = zFull >= 0.999999;
    bool hasRays = false;
    FarFogRays rays = farFogNoRays();
    vec3 sum = vec3(0.0);
    float sumT = 0.0;
    float total = 0.0;
    float nearest = 1e10;
    vec3 nearestS = vec3(0.0);
    float nearestT = 1.0;
    // so little light that a texel without it serves as well
    bool far = pixel.opacity > 0.005;
    // 4 texels, then, only for an edge narrower than a texel (none of the 4 has a weight), the 3 x 3 about
    // the pixel's own: one at the pixel's depth, or of its kind (below) if none of the 4 is
    for (int i = 0; i < 13; i++){
        if (i == 4 && (total > 1e-4 || layer != 0 || !(sky || far)))
            break;
        vec2 offset = vec2(float(i & 1), float(i >> 1));
        vec2 texel = base + offset;
        if (i >= 4)
            texel = floor(position + 0.5) + vec2(float((i - 4) % 3), float((i - 4) / 3)) - 1.0;
        vec2 uv = clamp(texel + 0.5, vec2(0.5), size.zw - 0.5) * size.xy;
        float z = layerDepth(layer, uv);
        float difference = abs(z - zFull);
        float w = i < 4 ? (offset.x > 0.5 ? f.x : 1.0 - f.x) * (offset.y > 0.5 ? f.y : 1.0 - f.y) * exp(-difference / tolerance) : 0.0;
        vec3 s;
        float t;
        atmosphereUnpack(layerTexel(layer, uv), composite.params.z, s, t);
        if (layer == 0){
            FarFog from = farFogNone();
            if (z < 0.999999 && z > farStart){
                if (!hasRays)
                    rays = farFogRays(1.0 / composite.depthInfo.x);
                hasRays = true;
                from = farFog(rays, atmosphereTargetUV(uv), z);
            }
            farFogMove(s, t, from, pixel);
            // the nearest is one of the pixel's own kind, else one that was marched as far
            if (far && from.opacity == 0.0){
                difference += z >= 0.999999 ? 1.0 : 2.0;
                if (z >= 0.999999)
                    w = 0.0;
            }else if (sky && z < 0.999999){
                difference += from.opacity > 0.0 ? 1.0 : 2.0;
                if (from.opacity > 0.0)
                    w = 0.0;
            }
        }
        sum += s * w;
        sumT += t * w;
        total += w;
        if (difference < nearest && (i < 4 || nearest >= 1.0 || difference < 3.0 * tolerance)){
            nearest = difference;
            nearestS = s;
            nearestT = t;
        }
    }
    if (total > 1e-4){
        scattering = sum / total;
        transmittance = sumT / total;
    }else{
        scattering = nearestS;
        transmittance = nearestT;
    }
}

// the linear colour a display colour of the target encodes. The post-processing colour has no
// closed inverse: the ratio of the wanted and the reached colour corrects the guess, exact for
// an exposure at once and close for the curves after a few steps
vec3 linearFromTarget(vec3 display){
    vec3 wanted = sRGBToLinear(max(display, vec3(0.0)));
    #ifdef USE_POST_COLOR
        // (no LUT in this pass: the plain encoding, whose inverse is exact at any brightness)
        if (POST_COLOR_BLOCK.postColor_params.w < 0.5)
            return wanted;
        vec3 color = wanted;
        for (int i = 0; i < 4; i++)
            color = min(color * (wanted + 1e-4) / (sRGBToLinear(max(encodeOutput(color), vec3(0.0))) + 1e-4), vec3(64.0));
        return color;
    #else
        return wanted;
    #endif
}

// The display colour of a surface with its analytic fog (sa, ta: as the surface took it; sunlit:
// with the sun's share) replaced by the volumetric one (sv, tv, k = tv / ta), as a change of the
// colour the target holds: exactly the analytic fog's where the two are the same. What the
// volumetric fog has more than that (point and spot lights, lit volumes) blends as it does over the
// sky, so a light's halo has no edge at the horizon.
vec3 replaceFog(vec3 display, vec3 sa, vec3 sunlit, vec3 sv, float tv, float k){
    vec3 replaced = min(sv, sunlit);
    vec3 behind = max(linearFromTarget(display) - sa, vec3(0.0));
    return display + encodeOutput(behind * k + replaced) - encodeOutput(behind + sa)
        + atmosphereLayerColor(sv, tv).rgb - atmosphereLayerColor(replaced, tv).rgb;
}

void main(){
    vec2 cameraUV = gl_FragCoord.xy * composite.screenToUV.xy + composite.screenToUV.zw;
    float depth01 = min(decodeDepth(textureLod(sampler2D(u_depthTexture, u_depth_smp), atmosphereTargetUV(cameraUV), 0.0)), 1.0);
    bool sky = depth01 >= 1.0;
    float zFull = 0.9999999;
    if (!sky){
        vec4 ndc = vec4(cameraUV * 2.0 - 1.0, depth01 * 2.0 - 1.0, 1.0);
        zFull = min(dot(composite.inverseProjectionZ, ndc) / dot(composite.inverseProjectionW, ndc) * composite.depthInfo.x, 0.9999999);
    }

    // the near fog, volumetric and as the surfaces took it
    vec4 fogV = vec4(0.0);
    vec4 fogA = vec4(0.0);
    float k = 1.0;
    vec3 sv = vec3(0.0);
    float tv = 1.0;
    vec3 sa = vec3(0.0);
    vec3 sunlit = vec3(0.0);
    // the transmittance of the analytic fog behind the near part
    float farT = 1.0;
    FarFog pixel = farFogNone();
    if (composite.params.x > 0.5){
        vec3 origin = heightFogRayOrigin(gl_FragCoord.xy);
        vec3 toSurface = heightFogWorldPosition(gl_FragCoord.xy, depth01) - origin;
        float d = max(length(toSurface), 1e-6);
        pixel.dir = toSurface / d;
        float ta = 1.0;
        if (!sky){
            float marched = heightFog.start_volumetric_maxDist_inscatter.y;
            float whole = farFogTransmittance(origin, pixel.dir, d);
            ta = whole;
            if (d > marched){
                ta = farFogTransmittance(origin, pixel.dir, marched);
                pixel.opacity = ta - whole;
                farT = whole / max(ta, 1e-6);
            }
            pixel.nearTransmittance = ta;
            sa = heightFogColor(pixel.dir) * (1.0 - ta);
            sunlit = sa + heightFogSunInscatter(pixel.dir) * (1.0 - whole);
            fogA = atmosphereLayerColor(sunlit, whole);
        }
        upsample(0, composite.fogSize, cameraUV, zFull, pixel, farFogStart(zFull, d, 1.0 / composite.depthInfo.x), sv, tv);
        k = ta > 1e-4 ? clamp(tv / ta, 0.0, 1.0) : 1.0;
        fogV = atmosphereLayerColor(sv, tv * farT);
    }
    vec4 clouds = vec4(0.0, 0.0, 0.0, 0.0);
    float tc = 1.0;
    if (composite.params.y > 0.5){
        vec3 sc;
        upsample(1, composite.cloudsSize, cameraUV, zFull, pixel, 1.0, sc, tc);
        clouds = atmosphereLayerColor(sc, tc);
    }

    if (composite.params.w > 1.5){
        ivec2 texel = ivec2(gl_FragCoord.xy) - ivec2(composite.depthInfo.yz);
        vec4 target = texelFetch(sampler2D(u_sceneColorTexture, u_sceneColor_smp), texel, 0);
        // the sky, and the clouds over a surface, blend as below
        vec3 surface = replaceFog(target.rgb, sa, sunlit, sv, tv * farT, k);
        vec3 color = sky ? target.rgb * k + fogV.rgb : surface;
        color += (clouds.rgb - target.rgb * (1.0 - tc)) * k;
        color = max(color, vec3(0.0));
        if (composite.params.w > 2.5){
            // Multisampled: the copy is the mean of the pixel's samples. Blended premultiplied, each
            // sample becomes color + keep (sample - mean): the pixel's mean is color, and a sample keeps
            // its difference to the mean, so what is drawn later over some of the samples uncovers
            // nothing of the others. keep is the smallest color / mean of the channels, at most 1: a
            // channel that gets darker scales the differences down, and color - keep mean is never
            // below zero, which a UNORM target would clamp before it blends. (A channel without light
            // in the mean has none in a sample: it does not count.)
            vec3 ratio = mix(vec3(1.0), color / max(target.rgb, vec3(1.0 / 255.0)), step(vec3(0.5 / 255.0), target.rgb));
            float keep = sky ? tc * k : clamp(min(ratio.r, min(ratio.g, ratio.b)), 0.0, 1.0);
            frag_color = vec4(max(color - target.rgb * keep, vec3(0.0)), 1.0 - keep);
            return;
        }
        frag_color = vec4(color, 1.0 - (1.0 - target.a) * tc * k);
        return;
    }

    float multiplier = tc * k;
    vec3 q = (clouds.rgb - fogA.rgb) * k + fogV.rgb;
    if (composite.params.w < 0.5){
        // subtract pass: what the blend pass's scale would take below zero, taken first
        vec3 away = multiplier > 1e-3 ? max(-q, vec3(0.0)) / multiplier : vec3(0.0);
        frag_color = vec4(away, 0.0);
    }else{
        frag_color = vec4(max(q, vec3(0.0)), 1.0 - multiplier);
    }
}
