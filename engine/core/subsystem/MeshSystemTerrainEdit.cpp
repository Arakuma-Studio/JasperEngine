// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// T1 R23, DC10: a height edit keeps the node tree. Only the ranges over the edit and their ancestors
// are computed again, and what follows the surface reads the revision. The hook sits in the terrain
// loop of MeshSystem::update, guarded by the terrain's edit state.

#include "MeshSystem.h"

#include "Engine.h"
#include "Scene.h"
#include "component/TerrainComponent.h"
#include "object/TerrainEdit.h"
#include "texture/Texture.h"
#include "render/TextureRender.h"
#include "pool/TexturePool.h"
#include "texture/TextureData.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <vector>

using namespace jasperengine;
using jasperengine::terraincore::TexelRect;

namespace {

    // A node reads its leaves' texels a margin past its square (getTerrainHeightRangeArea), and
    // this is asked of nodes at every level: two texels keep rounding on the safe side
    constexpr int NODE_TEXEL_MARGIN = 2;

    TexelRect nodeTexels(const TerrainComponent& terrain, const TerrainNode& node, int mapWidth, int mapHeight) {
        const float half = terrain.terrainSize * 0.5f;
        const float size = node.size;
        const float left = node.position.x - size * 0.5f + half;
        const float top = node.position.y - size * 0.5f + half;
        const int firstX = static_cast<int>(std::floor(mapWidth * left / terrain.terrainSize)) - NODE_TEXEL_MARGIN;
        const int lastX = static_cast<int>(std::floor(mapWidth * (left + size) / terrain.terrainSize)) + NODE_TEXEL_MARGIN;
        const int firstY = static_cast<int>(std::floor(mapHeight * top / terrain.terrainSize)) - NODE_TEXEL_MARGIN;
        const int lastY = static_cast<int>(std::floor(mapHeight * (top + size) / terrain.terrainSize)) + NODE_TEXEL_MARGIN;
        return TexelRect{firstX, firstY, lastX - firstX + 1, lastY - firstY + 1};
    }

    // T1 DC9: what the frame's budget holds of an edited map's changed squares, written into its
    // texture in one block; the bytes taken. A square not written stays marked for the next frame
    size_t uploadEditedTerrainMap(Texture& texture, TerrainDirtyBlocks& dirty, size_t budget) {
        // a map not drawn yet (or whose texture went with a lost view), a framebuffer or a cooked
        // one: its next draw makes it from the pixels
        std::shared_ptr<TextureRender> render = texture.empty() || texture.isFramebuffer() ? nullptr : TexturePool::get(texture.getRenderId());
        if (!texture.hasData() || !texture.getData().getData()) {
            texture.invalidateRender();
            dirty.clear();
            return 0;
        }
        TextureData& data = texture.getData();
        const ColorFormat format = data.getColorFormat();
        const int width = data.getWidth();
        const int height = data.getHeight();
        // the first edit of a map makes its texture again as one that takes rectangles, from the
        // edited pixels (those holding the old one bind it again)
        const bool rebuild = render && (!render->takesRegions() || render->getWidth() != width || render->getHeight() != height);
        if (!render || rebuild) {
            data.setRegionUpdates(true);
            texture.invalidateRender();
            dirty.clear();
            return rebuild ? static_cast<size_t>(data.getSize()) : 0;
        }
        const ColorFormat uploadFormat = render->getUploadFormat();
        const size_t texelBytes = uploadFormat == ColorFormat::RED ? 1 : uploadFormat == ColorFormat::RED16 || uploadFormat == ColorFormat::R16F ? 2 : 4;
        const std::vector<TexelRect> rects = dirty.take(texelBytes, budget);
        std::vector<uint8_t> packed;
        std::vector<TextureRegion> regions;
        packTerrainMapRects(data.getData(), width, format, uploadFormat, rects, packed, regions);
        if (!render->updateRegions(regions, packed.data(), packed.size())) {
            // R46: updated this frame already (two terrains on one map), no staging room, or a loading
            // thread updates the scene: a later frame writes them
            for (const TexelRect& rect : rects) dirty.mark(rect, width, height);
            return 0;
        }
        return packed.size();
    }
}

bool MeshSystem::refitTerrainNode(TerrainComponent& terrain, size_t nodeIndex, int rectX, int rectY, int rectW, int rectH, int mapWidth, int mapHeight, bool widen) {
    TerrainNode& node = terrain.nodes[nodeIndex];
    if (terraincore::intersect(nodeTexels(terrain, node, mapWidth, mapHeight), TexelRect{rectX, rectY, rectW, rectH}).empty()) return false;

    if (!node.hasChilds) {
        const float half = terrain.terrainSize * 0.5f;
        const float oldMin = node.minHeight, oldMax = node.maxHeight;
        getTerrainHeightRangeArea(terrain, node.position.x - node.size * 0.5f + half, node.position.y - node.size * 0.5f + half,
                                  node.size, node.size, node.minHeight, node.maxHeight);
        if (widen) {
            node.minHeight = std::min(node.minHeight, oldMin);
            node.maxHeight = std::max(node.maxHeight, oldMax);
        }
        return true;
    }

    bool refitted = false;
    for (size_t child : node.childs) {
        refitted = refitTerrainNode(terrain, child, rectX, rectY, rectW, rectH, mapWidth, mapHeight, widen) || refitted;
    }
    if (refitted) {
        const TerrainNode* c = terrain.nodes.data();
        node.maxHeight = std::max(std::max(c[node.childs[0]].maxHeight, c[node.childs[1]].maxHeight), std::max(c[node.childs[2]].maxHeight, c[node.childs[3]].maxHeight));
        node.minHeight = std::min(std::min(c[node.childs[0]].minHeight, c[node.childs[1]].minHeight), std::min(c[node.childs[2]].minHeight, c[node.childs[3]].minHeight));
    }
    return refitted;
}

void MeshSystem::refitTerrainNodes(TerrainComponent& terrain, int rectX, int rectY, int rectW, int rectH, bool widen) {
    // A tree waiting to be built will read the map as it then is
    if (rectW <= 0 || rectH <= 0 || terrain.needUpdateTerrain || terrain.numNodes == 0 || terrain.nodes.empty()) return;
    if (terrain.heightMap.empty() || terrain.heightMap.isFramebuffer() || !terrain.heightMap.hasData()) return;

    TextureData& data = terrain.heightMap.getData();
    if (data.getWidth() <= 0 || data.getHeight() <= 0 || !data.getData()) return;

    for (int root = 0; root < terrain.rootGridSize * terrain.rootGridSize; root++) {
        refitTerrainNode(terrain, terrain.grid[root], rectX, rectY, rectW, rectH, data.getWidth(), data.getHeight(), widen);
    }
    terrain.needUpdateNodes = true;
}

void MeshSystem::flushTerrainEdit(TerrainComponent& terrain, double nowSeconds) {
    TerrainEditState& state = *terrain.editState;

    // DC9: before anything draws this frame. The maps share the budget, each first in its turn
    size_t left = state.uploadBudget > 0 ? state.uploadBudget : static_cast<size_t>(Engine::defaultTerrainUploadBytes());
    // (a write larger than the frame's staging buffer would be refused in every frame)
    left = std::min(left, static_cast<size_t>(std::max(Engine::getGpuResourceLimits().streamStagingBytes, 0)) / 2);
    bool heightsWait = false;
    state.frame++;
    for (size_t i = 0; i < state.uploads.size(); i++) {
        TerrainEditState::Upload& upload = state.uploads[(state.frame + i) % state.uploads.size()];
        if (upload.dirty.empty()) continue;
        Texture* texture = terrainMapTexture(terrain, upload.map);
        if (!texture) {
            upload.dirty.clear();
        } else if (left > 0) {
            left -= std::min(left, uploadEditedTerrainMap(*texture, upload.dirty, left));
        }
        heightsWait = heightsWait || (upload.map.kind == terraincore::MapKind::Height && !upload.dirty.empty());
    }

    // What is drawn is the texture: until all of an edit is there, a node's range holds the old
    // heights and the new ones
    if (!state.refit.empty()) {
        refitTerrainNodes(terrain, state.refit.x, state.refit.y, state.refit.w, state.refit.h, heightsWait);
        if (heightsWait) state.settle = unite(state.settle, state.refit);
        state.refit = TexelRect{};
    }
    if (!heightsWait && !state.settle.empty()) {
        refitTerrainNodes(terrain, state.settle.x, state.settle.y, state.settle.w, state.settle.h);
        state.settle = TexelRect{};
    }

    // R79: a game's edits move the revision (and the foliage it flags) at the stroke rate too
    const bool paced = state.strokes > 0 || state.runtimeDetached;
    if (state.surfaceMoved && (!paced || nowSeconds - state.lastRevisionAt >= TerrainEditState::REVISION_SECONDS)) {
        state.surfaceMoved = false;
        state.lastRevisionAt = nowSeconds;
        terrain.surfaceRevision++;
        // instances sit on the surface: they wait for the revision, not for every stamp
        terrain.needUpdateFoliage = true;
    }
}
