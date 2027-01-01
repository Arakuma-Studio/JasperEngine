// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef WATERWAVES_H
#define WATERWAVES_H

// The CPU twin of waterWaves in engine/shaderlib/library/water.glsl, the waves library:water
// draws with WAVES: a line-for-line float32 translation (the same constants, the same order of
// operations, GLSL's fract as x - floor(x), the same max guards), so what floats on the water
// (Buoyancy, Water.sample) rides the waves on screen. Each product of a dot product is its own
// statement, as the GPU's plain dot computes it.
//
// WaterWavesTest.GlslTwinPinned holds the SHA-256 of the GLSL functions (waterWaves, and
// waterGerstnerWave with waterGerstner): changing them in water.glsl without this file (or the
// other way round) fails it. Change both together.
//
// waterSurfaceAt is what every CPU reader evaluates (Water, WaterSystem): the waves of a
// material (WaterWaveParams) at a world XZ, for GERSTNER the surface point that the waves move
// over that XZ (Newton's method on the sideways motion, which the GPU has no need of).

#include "Export.h"
#include "math/Vector2.h"
#include "math/Vector3.h"

#include <algorithm>
#include <cmath>

namespace jasperengine{

    struct WaterWaveSample{
        float height = 0.0f;        // above the rest level, world units
        Vector2 slope;              // dh/dx, dh/dz
        float heightRate = 0.0f;    // dh/dt, world units per second
        // the surface's normal there, and how the water there moves (world units per second:
        // the sines only rise and fall, (0, heightRate, 0); a Gerstner surface also rolls back
        // and forth); waterSurfaceAt fills them
        Vector3 normal = Vector3(0.0f, 1.0f, 0.0f);
        Vector3 velocity;
    };

    // The sines are the engine's own (math/PortableMath.h) and WaterWaves.cpp is built without fused
    // multiply-adds: bodies float on this surface, and it is the same bits on every device.

    // xz: world position, time: the shader clock (Engine::getShaderTime), direction: the
    // material's waveDirection, height/waveLength/speed: waveHeight/waveLength/waveSpeed
    JASPERENGINE_API WaterWaveSample waterWaves(Vector2 xz, float time, Vector2 direction, float height, float waveLength, float speed);

    // a point of a Gerstner surface (waterGerstner): its offset from its rest position, the
    // tangents of the surface along world X and Z there, and its velocity
    struct WaterGerstnerSample{
        Vector3 offset;
        Vector3 dPdx = Vector3(1.0f, 0.0f, 0.0f);
        Vector3 dPdz = Vector3(0.0f, 0.0f, 1.0f);
        Vector3 velocity;
    };

    // water.glsl's waterGerstner (every slope weight 1): the point of the surface at rest at the
    // world xz, at a time of the shader clock
    JASPERENGINE_API WaterGerstnerSample waterGerstner(Vector2 xz, float time, Vector2 direction, float height, float waveLength, float speed,
                                      float steepness);

    // The waves of a library:water material (Water::readWaves): WAVES, GERSTNER and their values
    struct WaterWaveParams{
        bool waves = false;
        bool gerstner = false;
        Vector2 direction = Vector2(1.0f, 0.3f);
        float height = 0.0f;
        float length = 1.0f;
        float speed = 0.0f;
        float steepness = 0.0f;

        // the most the surface leaves its rest level (world units): 1.5 heights for the sines,
        // 1.94 (the four Gerstner heights) for GERSTNER, 0 without waves
        float getBand() const{
            if (!waves)
                return 0.0f;
            return std::fabs(height) * (gerstner ? 1.94f : 1.5f);
        }
        // the most a point of the surface moves sideways (world units): steepness / 4 times the
        // sum of the four 1 / k, 0 for the sines
        float getHorizontalReach() const{
            if (!waves || !gerstner)
                return 0.0f;
            const float s = std::clamp(steepness, 0.0f, 0.95f);
            return s * 0.25f * std::max(length, 1e-3f) * 2.2f / 6.28318530718f;
        }
    };

    // The surface the waves make over a world xz at a time of the shader clock: its height above
    // the rest level, slope, normal and the water's velocity there. GERSTNER finds the rest point
    // the waves move over xz by Newton's method on its sideways motion (at most 6 steps, from xz;
    // the 2x2 Jacobian of the motion; a plain fixed-point step where it is nearly singular).
    JASPERENGINE_API WaterWaveSample waterSurfaceAt(const WaterWaveParams& params, Vector2 xz, float time);

}

#endif //WATERWAVES_H
