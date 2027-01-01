// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "util/WaterWaves.h"

#include "math/PortableMath.h"

#include <algorithm>
#include <cmath>

namespace jasperengine{

    namespace {

        float waterFract(float x){
            if (!(std::fabs(x) < 1.0e9f))
                return x - std::floor(x);
            // floor without its call, which costs as much as the rest of a phase on x86-64
            const float whole = static_cast<float>(static_cast<int>(x));
            return x - (x < whole ? whole - 1.0f : whole);
        }

        // Vector3's normalized() and crossProduct(), here because Vector3.cpp is built with fused multiply-adds on arm64
        Vector3 unit(const Vector3& v){
            const float length = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
            if (!(length > 0.0f))
                return v;
            const float inverse = 1.0f / length;
            return Vector3(v.x * inverse, v.y * inverse, v.z * inverse);
        }

        Vector3 cross(const Vector3& a, const Vector3& b){
            return Vector3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
        }

        // water.glsl's waterGerstnerWave (velocity added: the phase falls by 2 pi c / l a second)
        void waterGerstnerWave(Vector2 xz, float time, Vector2 d, float l, float a, float c, float phaseOffset, float s,
                               WaterGerstnerSample& sample){
            const float WATER_TWO_PI = 6.28318530718f;
            // float k = WATER_TWO_PI / l;
            const float k = WATER_TWO_PI / l;
            // float phase = (dot(d, xz) / l - fract(time * c / l) + phaseOffset) * WATER_TWO_PI;
            const float dotX = d.x * xz.x;
            const float dotY = d.y * xz.y;
            const float dotDX = dotX + dotY;
            const float travel = time * c;
            const float phase = (dotDX / l - waterFract(travel / l) + phaseOffset) * WATER_TWO_PI;
            float sinPhase, cosPhase;
            portablemath::sincosToFloat(phase, sinPhase, cosPhase);
            // float q = s * 0.25 / k;
            const float q = s * 0.25f / k;
            // offset += vec3(d.x * q * cosPhase, a * sinPhase, d.y * q * cosPhase);
            const float sideways = q * cosPhase;
            sample.offset = sample.offset + Vector3(d.x * sideways, a * sinPhase, d.y * sideways);
            // float w = 0.25 * s * sinPhase * weight; float h = a * k * cosPhase * weight; (weight 1)
            const float w = 0.25f * s * sinPhase;
            const float h = a * k * cosPhase;
            sample.dPdx = sample.dPdx + Vector3(-w * d.x * d.x, h * d.x, -w * d.x * d.y);
            sample.dPdz = sample.dPdz + Vector3(-w * d.x * d.y, h * d.y, -w * d.y * d.y);
            const float omega = WATER_TWO_PI * c / l;
            const float rollSpeed = q * sinPhase * omega;
            sample.velocity = sample.velocity + Vector3(d.x * rollSpeed, -a * cosPhase * omega, d.y * rollSpeed);
        }

    }

    WaterWaveSample waterWaves(Vector2 xz, float time, Vector2 direction, float height, float waveLength, float speed){
        const float WATER_TWO_PI = 6.28318530718f;

        // vec2 first = direction / max(length(direction), 1e-4);
        const float directionX2 = direction.x * direction.x;
        const float directionY2 = direction.y * direction.y;
        const float directionLength = std::sqrt(directionX2 + directionY2);
        const float directionScale = std::max(directionLength, 1e-4f);
        const Vector2 first(direction.x / directionScale, direction.y / directionScale);
        // turned 50 degrees
        // vec2 second = vec2(first.x * 0.6428 - first.y * 0.7660, first.x * 0.7660 + first.y * 0.6428);
        const float secondXa = first.x * 0.6428f;
        const float secondXb = first.y * 0.7660f;
        const float secondYa = first.x * 0.7660f;
        const float secondYb = first.y * 0.6428f;
        const Vector2 second(secondXa - secondXb, secondYa + secondYb);
        // float length1 = max(waveLength, 1e-3);
        const float length1 = std::max(waveLength, 1e-3f);
        // float length2 = length1 * 0.6;
        const float length2 = length1 * 0.6f;

        // float phase1 = (dot(first, xz) / length1 - fract(time * speed / length1)) * WATER_TWO_PI;
        const float dot1x = first.x * xz.x;
        const float dot1y = first.y * xz.y;
        const float dot1 = dot1x + dot1y;
        const float travel = time * speed;
        const float phase1 = (dot1 / length1 - waterFract(travel / length1)) * WATER_TWO_PI;
        // float phase2 = (dot(second, xz) / length2 - fract(time * speed / length2) + 0.37) * WATER_TWO_PI;
        const float dot2x = second.x * xz.x;
        const float dot2y = second.y * xz.y;
        const float dot2 = dot2x + dot2y;
        const float phase2 = (dot2 / length2 - waterFract(travel / length2) + 0.37f) * WATER_TWO_PI;

        // float h = height * (sin(phase1) + 0.5 * sin(phase2));
        float sin1, cos1, sin2, cos2;
        portablemath::sincosToFloat(phase1, sin1, cos1);
        portablemath::sincosToFloat(phase2, sin2, cos2);
        const float halfSin2 = 0.5f * sin2;
        WaterWaveSample sample;
        sample.height = height * (sin1 + halfSin2);

        // vec2 slope = height * WATER_TWO_PI * (first * (cos(phase1) / length1) + second * (0.5 * cos(phase2) / length2));
        const float c1 = cos1 / length1;
        const float c2 = 0.5f * cos2 / length2;
        const float amplitude = height * WATER_TWO_PI;
        const float slopeX1 = first.x * c1;
        const float slopeX2 = second.x * c2;
        const float slopeZ1 = first.y * c1;
        const float slopeZ2 = second.y * c2;
        sample.slope = Vector2(amplitude * (slopeX1 + slopeX2), amplitude * (slopeZ1 + slopeZ2));

        // d/dt of h: each phase falls by WATER_TWO_PI * speed / length a second
        const float rate1 = cos1 * (WATER_TWO_PI * speed / length1);
        const float rate2 = 0.5f * cos2 * (WATER_TWO_PI * speed / length2);
        sample.heightRate = -height * (rate1 + rate2);
        return sample;
    }

    WaterGerstnerSample waterGerstner(Vector2 xz, float time, Vector2 direction, float height, float waveLength, float speed,
                                      float steepness){
        // vec2 d0 = direction / max(length(direction), 1e-4);
        const float directionX2 = direction.x * direction.x;
        const float directionY2 = direction.y * direction.y;
        const float directionScale = std::max(std::sqrt(directionX2 + directionY2), 1e-4f);
        const Vector2 d0(direction.x / directionScale, direction.y / directionScale);
        // vec2 d1 = vec2(d0.x * 0.6428 - d0.y * 0.7660, d0.x * 0.7660 + d0.y * 0.6428);
        const float d1xa = d0.x * 0.6428f;
        const float d1xb = d0.y * 0.7660f;
        const float d1ya = d0.x * 0.7660f;
        const float d1yb = d0.y * 0.6428f;
        const Vector2 d1(d1xa - d1xb, d1ya + d1yb);
        // vec2 d2 = vec2(d0.x * 0.8660 + d0.y * 0.5000, d0.y * 0.8660 - d0.x * 0.5000);
        const float d2xa = d0.x * 0.8660f;
        const float d2xb = d0.y * 0.5000f;
        const float d2ya = d0.y * 0.8660f;
        const float d2yb = d0.x * 0.5000f;
        const Vector2 d2(d2xa + d2xb, d2ya - d2yb);
        // vec2 d3 = vec2(d0.x * 0.1736 - d0.y * 0.9848, d0.x * 0.9848 + d0.y * 0.1736);
        const float d3xa = d0.x * 0.1736f;
        const float d3xb = d0.y * 0.9848f;
        const float d3ya = d0.x * 0.9848f;
        const float d3yb = d0.y * 0.1736f;
        const Vector2 d3(d3xa - d3xb, d3ya + d3yb);
        const float l0 = std::max(waveLength, 1e-3f);
        const float s = std::clamp(steepness, 0.0f, 0.95f);
        WaterGerstnerSample sample;
        sample.offset = Vector3(0.0f, 0.0f, 0.0f);
        sample.velocity = Vector3(0.0f, 0.0f, 0.0f);
        waterGerstnerWave(xz, time, d0, l0, height, speed, 0.0f, s, sample);
        waterGerstnerWave(xz, time, d1, l0 * 0.6f, height * 0.5f, speed * 0.7746f, 0.37f, s, sample);
        waterGerstnerWave(xz, time, d2, l0 * 0.37f, height * 0.28f, speed * 0.6083f, 0.71f, s, sample);
        waterGerstnerWave(xz, time, d3, l0 * 0.23f, height * 0.16f, speed * 0.4796f, 0.13f, s, sample);
        return sample;
    }

    WaterWaveSample waterSurfaceAt(const WaterWaveParams& params, Vector2 xz, float time){
        WaterWaveSample result;
        if (!params.waves)
            return result;
        if (!params.gerstner){
            result = waterWaves(xz, time, params.direction, params.height, params.length, params.speed);
            // as water.frag bends the flat surface's normal: (0, 1, 0) - (slope x, 0, slope z)
            result.normal = unit(Vector3(-result.slope.x, 1.0f, -result.slope.y));
            result.velocity = Vector3(0.0f, result.heightRate, 0.0f);
            return result;
        }

        const float tolerance = 1e-5f * std::max(params.length, 1e-3f);
        Vector2 rest = xz;
        WaterGerstnerSample point = waterGerstner(rest, time, params.direction, params.height, params.length, params.speed, params.steepness);
        for (int step = 0; step < 6; step++){
            const Vector2 residual(rest.x + point.offset.x - xz.x, rest.y + point.offset.z - xz.y);
            if (residual.x * residual.x + residual.y * residual.y <= tolerance * tolerance)
                break;
            // the sideways map's Jacobian: columns dPdx.xz and dPdz.xz
            const float a = point.dPdx.x, b = point.dPdz.x, c = point.dPdx.z, d = point.dPdz.z;
            const float det = a * d - b * c;
            if (det > 1e-4f){
                rest.x -= (d * residual.x - b * residual.y) / det;
                rest.y -= (a * residual.y - c * residual.x) / det;
            }else{
                rest.x -= residual.x;
                rest.y -= residual.y;
            }
            point = waterGerstner(rest, time, params.direction, params.height, params.length, params.speed, params.steepness);
        }

        Vector3 normal = cross(point.dPdz, point.dPdx);
        if (normal.y <= 1e-6f)
            normal = Vector3(0.0f, 1.0f, 0.0f);
        result.normal = unit(normal);
        result.height = point.offset.y;
        result.slope = Vector2(-result.normal.x / result.normal.y, -result.normal.z / result.normal.y);
        result.velocity = point.velocity;
        result.heightRate = point.velocity.y;
        return result;
    }

}
