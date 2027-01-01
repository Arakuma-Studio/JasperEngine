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
#include "texture/TexturePrepare.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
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

    // the texels of the map's smaller texture that a changed rectangle of the map reaches: the filter reads
    // two of them each way, and one keeps rounding on the safe side
    TexelRect shrunkTexels(const TexelRect& rect, int width, int height, int toWidth, int toHeight) {
        constexpr int REACH = 3;
        const auto scaled = [](int at, int from, int to) { return static_cast<int>(static_cast<int64_t>(at) * to / from); };
        const int firstX = scaled(rect.x, width, toWidth) - REACH, firstY = scaled(rect.y, height, toHeight) - REACH;
        return TexelRect{firstX, firstY, scaled(rect.right(), width, toWidth) + REACH + 1 - firstX, scaled(rect.bottom(), height, toHeight) + REACH + 1 - firstY};
    }

    // A map larger than the device takes is drawn from a texture shrunk to its limit (TexturePool): changed
    // squares of the map as that texture's texels, resized as the whole map was. `rects` gets the squares taken
    bool packShrunkMapRects(TextureData& data, const TextureProcessing& processing, int toWidth, int toHeight, ColorFormat format, ColorFormat uploadFormat,
                            size_t texelBytes, TerrainDirtyBlocks& dirty, size_t budget, std::vector<TexelRect>& rects, std::vector<uint8_t>& packed,
                            std::vector<TextureRegion>& regions) {
        // a square of the map and the filter's reach touch nine of the texture's at the most; those the
        // squares share are written once
        constexpr size_t MOST_REACHED = 9;
        const size_t squareBytes = static_cast<size_t>(TerrainDirtyBlocks::SIDE) * TerrainDirtyBlocks::SIDE * texelBytes;
        TerrainDirtyBlocks reached;
        do {
            for (const TexelRect& rect : dirty.take(texelBytes, squareBytes)) {
                reached.mark(shrunkTexels(rect, data.getWidth(), data.getHeight(), toWidth, toHeight), toWidth, toHeight);
                rects.push_back(rect);
            }
        } while (!dirty.empty() && (reached.squares() + MOST_REACHED) * squareBytes <= budget);
        std::vector<uint8_t> texels, part;
        std::vector<TextureRegion> partRegions;
        for (const TexelRect& to : reached.take(texelBytes, std::numeric_limits<size_t>::max())) {
            if (!TexturePrepare::shrinkRect(data, processing, toWidth, toHeight, to.x, to.y, to.w, to.h, texels)) return false;
            packTerrainMapRects(texels.data(), to.w, format, uploadFormat, std::vector<TexelRect>{{0, 0, to.w, to.h}}, part, partRegions);
            regions.push_back(TextureRegion{to.x, to.y, to.w, to.h, packed.size()});
            packed.insert(packed.end(), part.begin(), part.end());
        }
        return true;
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
        // what a device that takes no texture of the map's size draws it from
        const TextureProcessing processing = TexturePool::pixelProcessing(data, 1, texture.getMinFilter(), texture.getWrapU(), texture.getWrapV());
        int textureWidth = width, textureHeight = height;
        TexturePrepare::targetSize(width, height, processing, textureWidth, textureHeight);
        const bool shrunk = textureWidth != width || textureHeight != height;
        // the first edit of a map makes its texture again as one that takes rectangles, from the
        // edited pixels (those holding the old one bind it again)
        const bool rebuild = render && (!render->takesRegions() || render->getWidth() != textureWidth || render->getHeight() != textureHeight);
        if (!render || rebuild) {
            data.setRegionUpdates(true);
            texture.invalidateRender();
            dirty.clear();
            return rebuild ? static_cast<size_t>(data.getSize()) : 0;
        }
        const ColorFormat uploadFormat = render->getUploadFormat();
        const size_t texelBytes = uploadFormat == ColorFormat::RED ? 1 : uploadFormat == ColorFormat::RED16 || uploadFormat == ColorFormat::R16F ? 2 : 4;
        std::vector<TexelRect> rects;
        std::vector<uint8_t> packed;
        std::vector<TextureRegion> regions;
        if (!shrunk) {
            rects = dirty.take(texelBytes, budget);
            packTerrainMapRects(data.getData(), width, format, uploadFormat, rects, packed, regions);
        } else if (!packShrunkMapRects(data, processing, textureWidth, textureHeight, format, uploadFormat, texelBytes, dirty, budget, rects, packed, regions)) {
            texture.invalidateRender();
            dirty.clear();
            return 0;
        }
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
