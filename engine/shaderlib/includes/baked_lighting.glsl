// S104's baked lighting of a lightmapped receiver (docs/specs/S104-baked-dynamic-lighting.md R31-R36,
// R49, R69), included by includes/lights.glsl in a fragment stage of the baked receiver variants
// (MESH 'Bk2': BAKED_LIGHTING_MASKS, with 'Bk1' BAKED_LIGHTING_BOUNCE). Engine-internal: shaders
// reach it through lightShadow (with USE_SHADOWS) or getLight (without), which multiply each Mixed
// light by its baked term; mesh.frag also adds the bounce light and draws the Scene view's baked
// Draw Modes.
//
// The array texture (BakedLightingData.h): the mask layers of every page, then the bounce layers.
// What the lights' block holds for it (RenderSystem::writeBakedLightingTail):
//   bakedPlacement  xy, zw: the lightmap UV (v_lightmapUV) to the page's texture coordinate (uv * xy + zw)
//   bakedLayers     x the page's first mask layer, y its mask layers (0: the receiver moved off its
//                   baked transform and samples nothing), z the first bounce layer, w the bounce layers
//   bakedParams     x where the per-light vectors are (1: the block's bakedLights, or a Tiled view's
//                   rows; the records' base record + 1; 0: none this frame), y the Draw Mode view
//                   (0 shaded, 1 shadow mask, 2 texel density, 3 bounce) + 4 * (the selected light's
//                   mask channel + 1), z the bake's texels per metre, w the page's size in texels
// A light's first vector (RenderSystem::packBakedLight): x its mask channel + 1 (bits 0-4), bounce
// channel + 1 (5-8), pattern (9-12) and depth tile + 1 (13-23), an integer a float holds exactly
// (0: none); y its shadowStrength; z indirectMultiplier * bounceScale * the tint's largest
// component; w the tint over that component, 8 bits a channel (r + 256 g + 65536 b). Both packed
// numbers are integers a float holds exactly: read with int(), never rounded (+ 0.5 past 2^23
// rounds to the next even integer)

#ifndef BAKED_LIGHTING_GLSL
#define BAKED_LIGHTING_GLSL

in vec2 v_lightmapUV;
uniform texture2DArray u_bakedLighting;
uniform sampler u_bakedLighting_smp;

// the page's mask layers at this fragment, read once (bakedLightingBegin) for every light
vec4 bakedCoverage[4];
bool bakedLightingBegun = false;

vec2 bakedLightmapCoord(){
    return v_lightmapUV * objectLights.bakedPlacement.xy + objectLights.bakedPlacement.zw;
}

// the mask layers, before the light loop (mesh.frag), else at the first baked light
void bakedLightingBegin(){
    bakedLightingBegun = true;
    vec2 coord = bakedLightmapCoord();
    float first = objectLights.bakedLayers.x;
    int count = int(objectLights.bakedLayers.y + 0.5);
    for (int k = 0; k < 4; k++){
        bakedCoverage[k] = vec4(1.0);
        if (k < count){
            bakedCoverage[k] = textureLod(sampler2DArray(u_bakedLighting, u_bakedLighting_smp), vec3(coord, first + float(k)), 0.0);
        }
    }
}

// the first per-light vector of a pixel light (zero: it samples no baked data)
vec4 bakedLightVector(int index){
#if defined(LIGHTS_TILED)
    if (objectLights.bakedParams.x < 0.5){
        return vec4(0.0);
    }
    // after the tiles, two texels a light of the view (TiledLights::build)
    int local = tiledLightRecord(index) / TILED_LIGHTS_RECORD_TEXELS;
    int start = TILED_LIGHTS_LIST_START + int(objectLights.tileCount.x * objectLights.tileCount.y + 0.5) * TILED_LIGHTS_TILE_TEXELS;
    return tiledLightsTexel(start + local * 2);
#elif defined(LIGHTS_RECORDS)
    int base = int(objectLights.bakedParams.x + 0.5) - 1;
    if (base < 0){
        return vec4(0.0);
    }
    // rows of u_lightRecords after the frame's others, a record a scene light (syncLightRecords)
    return lightRecordTexel(base + int(lightRecordEntry(index).x + 0.5), 0);
#else
    return objectLights.bakedLights[index];
#endif
}

float bakedComponent(vec4 value, int component){
    return (component == 0) ? value.x : ((component == 1) ? value.y : ((component == 2) ? value.z : value.w));
}

// R33: a pixel light's baked term, mix(1, its channel's coverage, shadowStrength); 1 for a light
// that samples no baked data
float lightBakedShadow(int index){
    int layers = int(objectLights.bakedLayers.y + 0.5);
    if (layers == 0){
        return 1.0;
    }
    vec4 data = bakedLightVector(index);
    int channel = (int(data.x) & 31) - 1;
    if (channel < 0 || channel >= layers * 4){
        return 1.0;
    }
    if (!bakedLightingBegun){
        bakedLightingBegin();
    }
    return mix(1.0, bakedComponent(bakedCoverage[channel >> 2], channel & 3), data.y);
}

#ifdef BAKED_LIGHTING_BOUNCE
vec3 bakedTint(float packedTint){
    int bits = int(packedTint);
    return vec3(float(bits & 255), float((bits >> 8) & 255), float((bits >> 16) & 255)) * (1.0 / 255.0);
}

// R49: the summed bounce light of the pixel lights with a bounce channel, light to multiply by the
// diffuse albedo: colour * intensity (the effect's multiplier in it) * indirectMultiplier *
// bounceTint * the bounce factor, no N.L and none of the cone, mask, profile or pattern. The stored
// factor has Lambert's 1/PI in it already (BakedLightingData.h), as every function of
// includes/lights.glsl returns light to multiply by the albedo
vec3 bakedBounceLight(){
    vec3 bounce = vec3(0.0);
    int bounceLayers = int(objectLights.bakedLayers.w + 0.5);
    if (objectLights.bakedLayers.y < 0.5 || bounceLayers == 0){
        return bounce;
    }
    vec2 coord = bakedLightmapCoord();
    vec4 stored[2];
    for (int k = 0; k < 2; k++){
        stored[k] = vec4(0.0);
        if (k < bounceLayers){
            stored[k] = textureLod(sampler2DArray(u_bakedLighting, u_bakedLighting_smp), vec3(coord, objectLights.bakedLayers.z + float(k)), 0.0);
        }
    }
    for (int i = 0; i < LIGHT_CAPACITY; i++){
        if (i >= pixelLightCount()) break;
        vec4 data = bakedLightVector(i);
        int channel = ((int(data.x) >> 5) & 15) - 1;
        if (channel < 0 || channel >= bounceLayers * 4){
            continue;
        }
        Light light = getLightData(i);
        // (BakedLightingData.h: the stored square root, its scale in data.z)
        float s = bakedComponent(stored[channel >> 2], channel & 3);
        bounce += light.color * light.intensity * (s * s * data.z) * bakedTint(data.w);
    }
    return bounce;
}
#endif

// R69: the Scene view's baked Draw Modes, a colour replacing the shaded one (alpha 1 when a view
// is on). The view is the draw's, so this runs in uniform control flow (derivatives)
vec4 bakedLightingViewColor(vec3 worldPosition){
    int params = int(objectLights.bakedParams.y + 0.5);
    int view = params & 3;
    if (view == 0){
        return vec4(0.0);
    }
    vec2 texel = bakedLightmapCoord() * objectLights.bakedParams.w;
    if (view == 2){
        // a checker one texel wide, blue where denser than the bake's texels per metre, red where sparser
        float perMetre = length(fwidth(texel)) / max(length(fwidth(worldPosition)), 1e-6);
        float t = clamp(0.5 + 0.5 * log2(objectLights.bakedParams.z / max(perMetre, 1e-6)), 0.0, 1.0);
        vec3 tint = mix(vec3(0.15, 0.35, 1.0), vec3(1.0, 0.2, 0.1), t);
        float checker = mod(floor(texel.x) + floor(texel.y), 2.0);
        return vec4(tint * mix(0.45, 0.9, checker), 1.0);
    }
    if (objectLights.bakedLayers.y < 0.5){
        // a receiver off its baked transform samples nothing
        return vec4(vec3(0.05, 0.06, 0.09), 1.0);
    }
#ifdef BAKED_LIGHTING_BOUNCE
    if (view == 3){
        return vec4(bakedBounceLight(), 1.0);
    }
#else
    if (view == 3){
        return vec4(vec3(0.0), 1.0);
    }
#endif
    if (!bakedLightingBegun){
        bakedLightingBegin();
    }
    int selected = (params >> 2) - 1;
    int channels = int(objectLights.bakedLayers.y + 0.5) * 4;
    if (selected >= 0){
        float coverage = (selected < channels) ? bakedComponent(bakedCoverage[selected >> 2], selected & 3) : 0.0;
        return vec4(vec3(coverage), 1.0);
    }
    // every light: where the most covered one reaches
    float coverage = 0.0;
    for (int c = 0; c < 16; c++){
        if (c >= channels) break;
        coverage = max(coverage, bakedComponent(bakedCoverage[c >> 2], c & 3));
    }
    return vec4(vec3(coverage), 1.0);
}

#endif // BAKED_LIGHTING_GLSL
