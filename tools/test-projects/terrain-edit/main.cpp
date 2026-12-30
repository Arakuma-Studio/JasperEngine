// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// T1 AC5: the terrain operation engine in wasm. The same op sequences TerrainGolden.* pins on the
// native core suite run here, and the digest of their hashes goes to the console for the gate to
// compare (WEB_PROJECT=terrain-edit tools/build.sh web, GATE=terrain-edit tools/build.sh web-gate).
// AC37: then a game's edit of a 4097 x 4097 map, drawn: the camera looks along flat ground at a red
// sky, and a hill raised in front of it covers the canvas in the ground's green.

#include "JasperEngine.h"

#include "object/TerrainEdit.h"
#include "subsystem/RenderSystem.h"
#include "terrain/TerrainOps.h"

#include "../../../engine/tests/core/terrain/TerrainGoldenSequences.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

using namespace jasperengine;

namespace {

    constexpr int MAP_SIDE = 4097;

    void flatHeightMap(TerrainComponent& terrain){
        const size_t texels = static_cast<size_t>(MAP_SIDE) * MAP_SIDE;
        uint16_t* heights = static_cast<uint16_t*>(std::malloc(texels * 2));
        for (size_t i = 0; i < texels; i++) heights[i] = 6000;
        TextureData data(MAP_SIDE, MAP_SIDE, static_cast<unsigned int>(texels * 2), ColorFormat::RED16, 1, heights);
        data.setDataOwned(false);
        terrain.heightMap.setData("terrain-edit-height", data);
        terrain.heightMap.getData().setDataOwned(true);
        terrain.heightMap.setReleaseDataAfterLoad(false);
    }

    void fullFirstLayer(TerrainComponent& terrain){
        static unsigned char texel[4] = {255, 0, 0, 255};
        terrain.blendMaps.resize(1);
        terrain.blendMaps[0].setData("terrain-edit-blend", TextureData(1, 1, 4, ColorFormat::RGBA, 4, texel));
        TerrainSurfaceLayer layer;
        layer.pbr = true;
        layer.colorFactor = Vector4(0.157f, 0.784f, 0.353f, 1.0f);
        terrain.surfaceLayers.assign(1, layer);
    }

}

Scene scene;
Camera sceneCamera(&scene);
std::unique_ptr<Terrain> ground;

JASPERENGINE_INIT void init(){
    Engine::setCanvasSize(320, 180);

    const uint64_t digest = terraingolden::digestOf(terraingolden::runAll());
    char text[64];
    std::snprintf(text, sizeof(text), "[gate] terrain-edit %016llx", static_cast<unsigned long long>(digest));
    Log::print("%s", text);

    ground = std::make_unique<Terrain>(&scene);
    ground->setSize(64.0f);
    ground->setMaxHeight(40.0f);
    ground->setReceiveLights(false);
    TerrainComponent& terrain = ground->getComponent<TerrainComponent>();
    flatHeightMap(terrain);
    fullFirstLayer(terrain);
    terrain.allowRuntimeEdits = true;

    scene.setBackgroundColor(0.9f, 0.1f, 0.1f, 1.0f);
    sceneCamera.setType(CameraType::CAMERA_PERSPECTIVE);
    sceneCamera.setPosition(0.0f, 12.0f, 28.0f);
    sceneCamera.setTarget(0.0f, 12.0f, 0.0f);
    sceneCamera.activate();
    Engine::setScene(&scene);

    Engine::onUpdate.add("terrainEditGate", [](){
        static int drawn = 0;
        static int whole = 0;
        if (drawn > 10){
            // a large edit arrives over several frames: the gate takes its picture after this line
            const TerrainComponent& terrain = ground->getComponent<TerrainComponent>();
            if (!terrain.editState || !terrain.editState->runtimeDetached) return;
            for (const TerrainEditState::Upload& upload : terrain.editState->uploads)
                if (!upload.dirty.empty()) return;
            if (++whole == 3) Log::print("[gate] the edit has arrived");
            return;
        }
        if (!scene.getSystem<RenderSystem>()->isAllLoaded()) return;
        // once the flat ground has been drawn from its texture: the edit has to reach that one
        if (++drawn <= 10) return;
        TerrainComponent& terrain = ground->getComponent<TerrainComponent>();
        // what Terrain:applyOps asks: the game may write maps of its own
        if (!terrain.editState || !terrain.editState->runtimeDetached){
            Log::error("[gate] the 4097 x 4097 height map may not be edited on this device");
            return;
        }
        TerrainComponentStore store(&scene, ground->getEntity(), terrain);
        terraincore::Op hill;
        hill.type = terraincore::OpType::Raise;
        hill.delta = 25.0f;
        hill.shape.type = terraincore::ShapeType::Circle;
        hill.shape.radius = 20.0f;
        if (!terraincore::applyOps(store, std::vector<terraincore::Op>{hill}).ok) Log::error("[gate] the edit failed");
    });
}
