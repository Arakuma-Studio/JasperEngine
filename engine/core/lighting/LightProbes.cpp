// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "lighting/LightProbes.h"

#include <algorithm>
#include <cmath>

using namespace jasperengine;
using namespace jasperengine::lightprobes;

int64_t Index::key(int x, int y, int z) const{
    // 21 bits a coordinate: a reach of 0.5 m holds a million metres
    const int64_t mask = (1 << 21) - 1;
    return ((int64_t)(x & mask) << 42) | ((int64_t)(y & mask) << 21) | (int64_t)(z & mask);
}

int Index::cellOf(float value) const{
    return (int)std::floor(value / reach);
}

void Index::clear(){
    cells.clear();
    spacing = 0.0f;
    reach = 0.0f;
}

void Index::build(const std::vector<BakedLightProbe>& probes, float probeSpacing){
    clear();
    if (probes.empty() || !(probeSpacing > 0.0f))
        return;
    spacing = probeSpacing;
    reach = 2.0f * probeSpacing;
    for (uint32_t i = 0; i < (uint32_t)probes.size(); i++){
        const Vector3& p = probes[i].position;
        cells[key(cellOf(p.x), cellOf(p.y), cellOf(p.z))].push_back(i);
    }
}

bool Index::blend(const std::vector<BakedLightProbe>& probes, const Vector3& at, Blend& out,
                  const std::vector<uint8_t>* removed, int64_t exclude) const{
    out = Blend();
    if (cells.empty())
        return false;
    // the nearest within reach, nearest first (ties by index, so the result is the same everywhere)
    struct Near {
        float distance2;
        uint32_t probe;
    };
    Near nearest[bakedlighting::PROBE_BLEND_COUNT];
    int count = 0;
    const float reach2 = reach * reach;
    const int cx = cellOf(at.x), cy = cellOf(at.y), cz = cellOf(at.z);
    for (int dz = -1; dz <= 1; dz++){
        for (int dy = -1; dy <= 1; dy++){
            for (int dx = -1; dx <= 1; dx++){
                auto found = cells.find(key(cx + dx, cy + dy, cz + dz));
                if (found == cells.end())
                    continue;
                for (uint32_t index : found->second){
                    if ((int64_t)index == exclude || (removed && index < removed->size() && (*removed)[index]))
                        continue;
                    const Vector3 d = probes[index].position - at;
                    const float distance2 = d.x * d.x + d.y * d.y + d.z * d.z;
                    if (distance2 >= reach2)
                        continue;
                    const Near candidate{distance2, index};
                    auto better = [](const Near& a, const Near& b){
                        return a.distance2 != b.distance2 ? a.distance2 < b.distance2 : a.probe < b.probe;
                    };
                    constexpr int last = bakedlighting::PROBE_BLEND_COUNT - 1;
                    if (count > last && !better(candidate, nearest[last]))
                        continue;
                    // insertion into the sorted list, the farthest dropped when it is full
                    int slot = count > last ? last : count++;
                    while (slot > 0 && slot <= last && better(candidate, nearest[slot - 1])){
                        nearest[slot] = nearest[slot - 1];
                        slot--;
                    }
                    nearest[slot] = candidate;
                }
            }
        }
    }
    if (count == 0)
        return false;
    const float softening = (0.1f * spacing) * (0.1f * spacing);
    double total = 0.0;
    double weights[bakedlighting::PROBE_BLEND_COUNT];
    for (int k = 0; k < count; k++){
        weights[k] = 1.0 / ((double)nearest[k].distance2 + (double)softening);
        total += weights[k];
    }
    double sh[3][4] = {};
    double sky = 0.0;
    for (int k = 0; k < count; k++){
        const double w = weights[k] / total;
        const BakedLightProbe& probe = probes[nearest[k].probe];
        for (int c = 0; c < 3; c++){
            sh[c][0] += w * probe.sh[c].x;
            sh[c][1] += w * probe.sh[c].y;
            sh[c][2] += w * probe.sh[c].z;
            sh[c][3] += w * probe.sh[c].w;
        }
        sky += w * probe.skyVisibility;
        out.probes[k] = nearest[k].probe;
        out.weights[k] = (float)w;
    }
    for (int c = 0; c < 3; c++)
        out.sh[c] = Vector4((float)sh[c][0], (float)sh[c][1], (float)sh[c][2], (float)sh[c][3]);
    out.skyVisibility = (float)sky;
    out.count = count;
    return true;
}
