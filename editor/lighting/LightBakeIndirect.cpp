// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The light baker's indirect light (docs/specs/baked-probes-and-indirect.md R3-R7, R14): the sky,
// the path tracer the receivers' texels, the light probes and the reflection captures share, the
// gather points and their chart-bounded upsampling (S105 R46-R48's, which the bounce uses too).
// Every number is a function of its seed: the samples come from hashes of the receiver, texel,
// probe and path, so the bytes do not depend on the worker count (S105 R24).

#include "lighting/LightBakeInternal.h"

#include "math/HashRandom.h"
#include "render/AmbientGradient.h"

#include <algorithm>

namespace jasperengine::editor::lightbake {

    namespace {

        constexpr float INDIRECT_PI = 3.14159265358979f;
        // a ray that meets nothing this far leaves the scene
        constexpr float INDIRECT_FAR = 1.0e30f;
        // 1 / the golden ratio: the Fibonacci spiral's turn
        constexpr float INDIRECT_GOLDEN = 0.6180339887498949f;

        float radicalInverseBits(uint32_t bits){
            bits = (bits << 16u) | (bits >> 16u);
            bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
            bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
            bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
            bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
            return (float)((double)bits * 2.3283064365386963e-10);
        }

        float fraction(float value){
            return value - std::floor(value);
        }

        // IBLEnvironment's cube convention (0=+X, 1=-X, 2=+Y, 3=-Y, 4=+Z, 5=-Z), u and v in [-1, 1]
        void indirectFaceOf(const Vector3& d, int& face, float& u, float& v){
            const float ax = std::fabs(d.x), ay = std::fabs(d.y), az = std::fabs(d.z);
            if (ax >= ay && ax >= az){
                if (d.x > 0.0f){ face = 0; u = -d.z / ax; v = -d.y / ax; }
                else{ face = 1; u = d.z / ax; v = -d.y / ax; }
            }else if (ay >= ax && ay >= az){
                if (d.y > 0.0f){ face = 2; u = d.x / ay; v = d.z / ay; }
                else{ face = 3; u = d.x / ay; v = -d.z / ay; }
            }else{
                if (d.z > 0.0f){ face = 4; u = d.x / az; v = -d.y / az; }
                else{ face = 5; u = -d.x / az; v = -d.y / az; }
            }
        }

    }

    float hashUnit01(uint64_t seed, int64_t index){
        return (float)hashUnit(seed, index);
    }

    uint64_t mixBakeSeed(uint64_t a, uint64_t b){
        uint64_t x = a * 0x9E3779B97F4A7C15ull ^ (b + 0x7F4A7C159E3779B9ull + (a << 6) + (a >> 2));
        x ^= x >> 31;
        x *= 0xBF58476D1CE4E5B9ull;
        x ^= x >> 29;
        return x;
    }

    float pathOffset(const Vector3& p){
        return 1e-3f + 1e-4f * (1.0f + std::max({std::fabs(p.x), std::fabs(p.y), std::fabs(p.z)}));
    }

    Vector3 cosineDirection(const Vector3& n, float a, float b){
        Vector3 b1, b2;
        basis(n, b1, b2);
        const float r = std::sqrt(a);
        const float phi = 2.0f * INDIRECT_PI * b;
        const float z = std::sqrt(std::max(0.0f, 1.0f - a));
        return normalizeOr(b1 * (r * std::cos(phi)) + b2 * (r * std::sin(phi)) + n * z, n);
    }

    Vector3 sphereDirection(int i, int count, float turn){
        const float z = 1.0f - 2.0f * ((float)i + 0.5f) / (float)std::max(count, 1);
        const float r = std::sqrt(std::max(0.0f, 1.0f - z * z));
        const float phi = 2.0f * INDIRECT_PI * fraction((float)i * INDIRECT_GOLDEN + turn);
        return Vector3(r * std::cos(phi), z, r * std::sin(phi));
    }

    Vector3 skyRadiance(const LightBakeSky& sky, const Vector3& direction){
        switch (sky.kind){
            case LightBakeSky::Kind::COLOR:
                return sky.color;
            case LightBakeSky::Kind::GRADIENT: {
                // AmbientGradient's radiance: linear in the height above and below the horizon
                const float y = std::clamp(direction.y, -1.0f, 1.0f);
                if (y >= 0.0f) return sky.equator + (sky.sky - sky.equator) * y;
                return sky.equator + (sky.ground - sky.equator) * (-y);
            }
            case LightBakeSky::Kind::CUBE: {
                const int size = sky.cubeSize;
                if (size <= 0 || sky.cube.size() < (size_t)size * (size_t)size * 18) return sky.color;
                // includes/ibl.glsl rotateEnv
                const float c = std::cos(sky.rotation), s = std::sin(sky.rotation);
                const Vector3 d(c * direction.x - s * direction.z, direction.y, s * direction.x + c * direction.z);
                int face = 0;
                float u = 0.0f, v = 0.0f;
                indirectFaceOf(d, face, u, v);
                const int x = std::clamp((int)((u * 0.5f + 0.5f) * (float)size), 0, size - 1);
                const int y = std::clamp((int)((v * 0.5f + 0.5f) * (float)size), 0, size - 1);
                const float* texel = &sky.cube[(((size_t)face * (size_t)size + (size_t)y) * (size_t)size + (size_t)x) * 3];
                return Vector3(texel[0] * sky.tint.x, texel[1] * sky.tint.y, texel[2] * sky.tint.z);
            }
        }
        return sky.color;
    }

    void projectSh(const std::vector<Vector3>& radiance, const std::vector<Vector3>& directions, Vector4 sh[3]){
        // docs/specs/baked-probes-and-indirect.md §6.4: w the mean radiance, xyz twice the mean of
        // radiance times direction (L1's cosine convolution over pi)
        double constant[3] = {0.0, 0.0, 0.0};
        double linear[3][3] = {{0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}};
        const size_t count = std::min(radiance.size(), directions.size());
        for (size_t i = 0; i < count; i++){
            const float rgb[3] = {radiance[i].x, radiance[i].y, radiance[i].z};
            const float dir[3] = {directions[i].x, directions[i].y, directions[i].z};
            for (int c = 0; c < 3; c++){
                constant[c] += rgb[c];
                for (int k = 0; k < 3; k++) linear[c][k] += (double)rgb[c] * dir[k];
            }
        }
        const double inv = count > 0 ? 1.0 / (double)count : 0.0;
        for (int c = 0; c < 3; c++){
            sh[c] = Vector4((float)(2.0 * linear[c][0] * inv), (float)(2.0 * linear[c][1] * inv), (float)(2.0 * linear[c][2] * inv),
                            (float)(constant[c] * inv));
        }
    }

    void skyAmbientSh(const LightBakeSky& sky, Vector4 sh[3]){
        if (sky.kind == LightBakeSky::Kind::COLOR){
            for (int c = 0; c < 3; c++) sh[c] = Vector4(0.0f, 0.0f, 0.0f, sky.color[c]);
            return;
        }
        if (sky.kind == LightBakeSky::Kind::GRADIENT){
            AmbientGradient::project(sky.sky, sky.equator, sky.ground, sh);
            return;
        }
        constexpr int COUNT = 2048;
        std::vector<Vector3> directions((size_t)COUNT), radiance((size_t)COUNT);
        for (int i = 0; i < COUNT; i++){
            directions[(size_t)i] = sphereDirection(i, COUNT, 0.0f);
            radiance[(size_t)i] = skyRadiance(sky, directions[(size_t)i]);
        }
        projectSh(radiance, directions, sh);
    }

    // ---- the path tracer

    Vector3 PathTracer::radiance(const Vector3& origin, const Vector3& direction, int bounces, uint64_t seed, bool* escaped, uint64_t& rays) const{
        Vector3 result(0.0f, 0.0f, 0.0f);
        Vector3 throughput(1.0f, 1.0f, 1.0f);
        Vector3 o = origin;
        Vector3 d = direction;
        if (escaped) *escaped = false;
        for (int depth = 0;; depth++){
            Occluders::Hit hit;
            rays++;
            if (!occluders.closest(o, d, INDIRECT_FAR, hit)){
                if (depth == 0 && escaped) *escaped = true;
                result = result + throughput * skyRadiance(sky, d);
                break;
            }
            // a surface emits from both sides, as hits are double sided (S105 R19)
            const Occluders::Surface& surface = occluders.surface(hit.group);
            result = result + throughput * surface.emission;
            if (depth >= bounces) break;
            throughput = throughput * surface.albedo;
            if (std::max({throughput.x, throughput.y, throughput.z}) < 1e-5f) break;
            const Vector3 p = o + d * hit.t;
            o = p + hit.normal * pathOffset(p);
            d = cosineDirection(hit.normal, hashUnit01(seed, 2 * depth), hashUnit01(seed, 2 * depth + 1));
        }
        return result;
    }

    void PathTracer::gather(const Vector3& origin, const Vector3& normal, int samples, int bounces, uint64_t seed,
                            Vector3& light, float& visibility, uint64_t& rays) const{
        // a Hammersley set on the cosine lobe, rotated per point (Cranley-Patterson); the estimate of
        // the irradiance over pi is the mean radiance of cosine-weighted paths
        const float rotateA = hashUnit01(seed, 0), rotateB = hashUnit01(seed, 1);
        double sum[3] = {0.0, 0.0, 0.0};
        int open = 0;
        for (int s = 0; s < samples; s++){
            const float a = fraction(((float)s + 0.5f) / (float)samples + rotateA);
            const float b = fraction(radicalInverseBits((uint32_t)s) + rotateB);
            const Vector3 direction = cosineDirection(normal, a, b);
            bool escaped = false;
            const Vector3 value = radiance(origin, direction, bounces, mixBakeSeed(seed, (uint64_t)s + 7u), &escaped, rays);
            sum[0] += value.x;
            sum[1] += value.y;
            sum[2] += value.z;
            if (escaped) open++;
        }
        const double inv = samples > 0 ? 1.0 / (double)samples : 0.0;
        light = Vector3((float)(sum[0] * inv), (float)(sum[1] * inv), (float)(sum[2] * inv));
        visibility = samples > 0 ? (float)open / (float)samples : 0.0f;
    }

    // ---- gather points

    void chooseGatherPoints(const Receiver& receiver, int step, GatherPoints& out){
        out = GatherPoints();
        out.step = std::max(step, 1);
        const int size = receiver.size;
        const int blocks = (size + out.step - 1) / out.step;
        out.blocksPerRow = blocks;
        std::vector<int32_t> texelAt((size_t)size * (size_t)size, -1);
        for (size_t t = 0; t < receiver.texels.size(); t++){
            texelAt[(size_t)receiver.texels[t].j * (size_t)size + receiver.texels[t].i] = (int32_t)t;
        }
        out.blockStart.push_back(0);
        std::vector<float> distance;
        for (int by = 0; by < blocks; by++){
            for (int bx = 0; bx < blocks; bx++){
                const size_t first = out.points.size();
                const float cx = (float)(bx * out.step) + (float)out.step * 0.5f, cy = (float)(by * out.step) + (float)out.step * 0.5f;
                distance.clear();
                for (int j = by * out.step; j < std::min(size, (by + 1) * out.step); j++){
                    for (int i = bx * out.step; i < std::min(size, (bx + 1) * out.step); i++){
                        const int32_t t = texelAt[(size_t)j * (size_t)size + (size_t)i];
                        if (t < 0) continue;
                        const uint32_t chart = receiver.triangles[receiver.texels[(size_t)t].triangle].chart;
                        const float d = ((float)i + 0.5f - cx) * ((float)i + 0.5f - cx) + ((float)j + 0.5f - cy) * ((float)j + 0.5f - cy);
                        size_t k = first;
                        while (k < out.points.size() && out.points[k].chart != chart) k++;
                        if (k == out.points.size()){
                            out.points.push_back({(uint32_t)t, chart});
                            distance.push_back(d);
                        }else if (d < distance[k - first]){
                            out.points[k].texel = (uint32_t)t;
                            distance[k - first] = d;
                        }
                    }
                }
                out.blockStart.push_back((uint32_t)out.points.size());
            }
        }
    }

    void upsampleGather(const Receiver& receiver, const GatherPoints& points, const std::vector<float>& values, size_t channels,
                        const std::function<bool(size_t texel, size_t channel)>& wanted, std::vector<float>& out){
        out.assign(receiver.texels.size() * channels, 0.0f);
        const float radius = 2.0f * (float)points.step;
        std::vector<double> rhs(channels * 3);
        for (size_t t = 0; t < receiver.texels.size(); t++){
            const Texel& texel = receiver.texels[t];
            const ReceiverTriangle& triangle = receiver.triangles[texel.triangle];
            const int bx = texel.i / points.step, by = texel.j / points.step;
            std::fill(rhs.begin(), rhs.end(), 0.0);
            double m00 = 0.0, m01 = 0.0, m02 = 0.0, m11 = 0.0, m12 = 0.0, m22 = 0.0;
            int own = -1;
            for (int ny = std::max(0, by - 1); ny <= std::min(points.blocksPerRow - 1, by + 1); ny++){
                for (int nx = std::max(0, bx - 1); nx <= std::min(points.blocksPerRow - 1, bx + 1); nx++){
                    const size_t block = (size_t)ny * (size_t)points.blocksPerRow + (size_t)nx;
                    for (uint32_t p = points.blockStart[block]; p < points.blockStart[block + 1]; p++){
                        if (points.points[p].chart != triangle.chart) continue;
                        if (nx == bx && ny == by) own = (int)p;
                        const Texel& other = receiver.texels[points.points[p].texel];
                        const double dx = (double)other.i - (double)texel.i, dy = (double)other.j - (double)texel.j;
                        const float wx = 1.0f - (float)std::fabs(dx) / radius;
                        const float wy = 1.0f - (float)std::fabs(dy) / radius;
                        const float facing = std::max(0.0f, dot(triangle.normal, receiver.triangles[other.triangle].normal));
                        const double wt = (double)(std::max(0.0f, wx) * std::max(0.0f, wy) * facing * facing);
                        if (wt <= 0.0) continue;
                        m00 += wt;
                        m01 += wt * dx;
                        m02 += wt * dy;
                        m11 += wt * dx * dx;
                        m12 += wt * dx * dy;
                        m22 += wt * dy * dy;
                        for (size_t k = 0; k < channels; k++){
                            const double v = (double)values[p * channels + k];
                            rhs[k * 3] += wt * v;
                            rhs[k * 3 + 1] += wt * v * dx;
                            rhs[k * 3 + 2] += wt * v * dy;
                        }
                    }
                }
            }
            // the plane's value at the texel (Cramer's rule), else the weighted mean
            const double c00 = m11 * m22 - m12 * m12, c01 = m02 * m12 - m01 * m22, c02 = m01 * m12 - m02 * m11;
            const double det = m00 * c00 + m01 * c01 + m02 * c02;
            const bool plane = m00 > 0.0 && det > 1e-6 * m00 * m00 * m00;
            for (size_t k = 0; k < channels; k++){
                if (!wanted(t, k)) continue;
                double value = 0.0;
                if (plane) value = (rhs[k * 3] * c00 + rhs[k * 3 + 1] * c01 + rhs[k * 3 + 2] * c02) / det;
                else if (m00 > 0.0) value = rhs[k * 3] / m00;
                else if (own >= 0) value = (double)values[(size_t)own * channels + k];
                out[t * channels + k] = (float)std::max(0.0, value);
            }
        }
    }

}
