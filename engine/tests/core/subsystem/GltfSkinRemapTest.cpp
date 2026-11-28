// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A reload that keeps a scene's GameObjects (MeshSystem::loadGLTF with skipEntities, as a saved
// scene or prefab loads a model) pairs the saved bone and node GameObjects with the file's nodes
// by name (MeshSystem::remapNodesByName, #588): a re-export that reorders the nodes keeps every
// joint on its bone, on the generated skeleton and on the node hierarchy; a node change the saved
// GameObjects cannot cover is an error. On the skinned strip of fixtures/picking (Strip, Root >
// Tip), with its nodes written again in another order. CPU only.

#include "Engine.h"
#include "Scene.h"
#include "component/BoneComponent.h"
#include "component/ModelComponent.h"
#include "object/Model.h"
#include "subsystem/MeshSystem.h"

#include "LogCapture.h"
#include "TempDir.h"

#include "json.hpp"

#include <gtest/gtest.h>

#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace GltfSkinRemapTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    nlohmann::json readStrip(){
        std::ifstream in(JASPER_TEST_ASSET_DIR "/picking/skinned_morph.gltf");
        std::stringstream text;
        text << in.rdbuf();
        return nlohmann::json::parse(text.str());
    }

    // a second skin (the same joints) makes the load build the whole node hierarchy
    nlohmann::json withHierarchy(nlohmann::json gltf){
        gltf["skins"].push_back(gltf["skins"][0]);
        return gltf;
    }

    // the file with node i written at moved[i], every reference to a node renumbered
    nlohmann::json reordered(nlohmann::json gltf, const std::vector<int>& moved){
        nlohmann::json nodes = nlohmann::json::array();
        for (size_t i = 0; i < moved.size(); i++) nodes.push_back(nullptr);
        for (size_t i = 0; i < moved.size(); i++){
            nlohmann::json node = gltf["nodes"][i];
            if (node.contains("children"))
                for (auto& child : node["children"]) child = moved[child.get<int>()];
            nodes[moved[i]] = node;
        }
        gltf["nodes"] = nodes;
        for (auto& skin : gltf["skins"]){
            for (auto& joint : skin["joints"]) joint = moved[joint.get<int>()];
            if (skin.contains("skeleton")) skin["skeleton"] = moved[skin["skeleton"].get<int>()];
        }
        for (auto& scene : gltf["scenes"])
            for (auto& node : scene["nodes"]) node = moved[node.get<int>()];
        return gltf;
    }

    // the strip's nodes: 0 Strip (mesh, skin), 1 Root, 2 Tip; re-exported as 0 Tip, 1 Strip, 2 Root
    const std::vector<int> kMoved = {1, 2, 0};

    struct Loaded {
        Entity root = NULL_ENTITY;
        Entity tip = NULL_ENTITY;
    };

    class GltfSkinRemap : public ::testing::Test {
    protected:
        Scene scene;
        TempDir dir;

        std::string write(const std::string& name, const nlohmann::json& gltf){
            return dir.write(name, gltf.dump()).generic_string();
        }

        ModelComponent& modelOf(const Model& model){
            return scene.getComponent<ModelComponent>(model.getEntity());
        }

        // the joints the strip's skin binds after a reload of `file` that keeps the GameObjects
        std::vector<Entity> reloadJoints(Model& model, const std::string& file){
            EXPECT_TRUE(scene.getSystem<MeshSystem>()->loadGLTF(model.getEntity(), file, false, true, false)) << file;
            const ModelComponent& component = modelOf(model);
            EXPECT_FALSE(component.skinBindings.empty());
            return component.skinBindings.empty() ? std::vector<Entity>() : component.skinBindings[0].joints;
        }
    };

}

TEST_F(GltfSkinRemap, ReorderedNodesKeepTheSkeletonsBones){
    Model model(&scene);
    ASSERT_TRUE(model.loadModel(write("strip.gltf", readStrip())));
    ModelComponent& loaded = modelOf(model);
    ASSERT_TRUE(loaded.nodesIdMapping.empty()) << "one skin, no animation: a generated skeleton";
    ASSERT_EQ(loaded.bonesIdMapping.size(), 2u);
    const Entity root = loaded.bonesIdMapping.at(1), tip = loaded.bonesIdMapping.at(2);
    ASSERT_EQ(loaded.skinBindings.at(0).joints, (std::vector<Entity>{root, tip}));

    LogCapture log;
    EXPECT_EQ(reloadJoints(model, write("reexport.gltf", reordered(readStrip(), kMoved))), (std::vector<Entity>{root, tip}));
    const ModelComponent& reloaded = modelOf(model);
    EXPECT_EQ(reloaded.bonesIdMapping, (std::map<int, Entity>{{0, tip}, {2, root}}));
    EXPECT_EQ(reloaded.bonesNameMapping, (std::map<std::string, Entity>{{"Root", root}, {"Tip", tip}}));
    EXPECT_EQ(scene.getComponent<BoneComponent>(root).index, 0);
    EXPECT_EQ(scene.getComponent<BoneComponent>(tip).index, 1);
    EXPECT_EQ(log.count(D_LOG_WARN, "paired its GameObjects again by name"), 1u);
    EXPECT_EQ(log.count(D_LOG_ERROR), 0u) << log.describeErrors();
}

TEST_F(GltfSkinRemap, ReorderedNodesKeepTheHierarchysNodes){
    Model model(&scene);
    ASSERT_TRUE(model.loadModel(write("strip.gltf", withHierarchy(readStrip()))));
    ModelComponent& loaded = modelOf(model);
    ASSERT_EQ(loaded.nodesIdMapping.size(), 3u) << "two skins: the node hierarchy";
    const Entity strip = loaded.nodesIdMapping.at(0), root = loaded.nodesIdMapping.at(1), tip = loaded.nodesIdMapping.at(2);
    ASSERT_EQ(loaded.meshNodesMapping, (std::map<int, Entity>{{0, strip}}));

    LogCapture log;
    EXPECT_EQ(reloadJoints(model, write("reexport.gltf", reordered(withHierarchy(readStrip()), kMoved))), (std::vector<Entity>{root, tip}));
    const ModelComponent& reloaded = modelOf(model);
    EXPECT_EQ(reloaded.nodesIdMapping, (std::map<int, Entity>{{0, tip}, {1, strip}, {2, root}}));
    EXPECT_EQ(reloaded.meshNodesMapping, (std::map<int, Entity>{{1, strip}}));
    EXPECT_EQ(reloaded.bonesIdMapping, (std::map<int, Entity>{{0, tip}, {2, root}}));
    EXPECT_EQ(reloaded.skinBindings.at(0).mesh, strip);
    EXPECT_EQ(log.count(D_LOG_ERROR), 0u) << log.describeErrors();
}

TEST_F(GltfSkinRemap, ANodeTheSavedBonesCannotCoverIsAnError){
    // the re-export renamed Tip: no saved GameObject is its joint any more
    Model model(&scene);
    ASSERT_TRUE(model.loadModel(write("strip.gltf", readStrip())));
    const Entity root = modelOf(model).bonesIdMapping.at(1);
    nlohmann::json renamed = reordered(readStrip(), kMoved);
    renamed["nodes"][0]["name"] = "Tip_end";

    LogCapture log;
    const std::vector<Entity> joints = reloadJoints(model, write("renamed.gltf", renamed));
    EXPECT_EQ(joints, (std::vector<Entity>{root, NULL_ENTITY}));
    EXPECT_EQ(log.count(D_LOG_ERROR, "its nodes changed since the scene was saved"), 1u) << log.describeErrors();
    EXPECT_EQ(log.count(D_LOG_ERROR, "\"Tip_end\""), 1u) << log.describeErrors();
}

TEST_F(GltfSkinRemap, AnUnchangedFileKeepsItsMappings){
    Model model(&scene);
    const std::string file = write("strip.gltf", readStrip());
    ASSERT_TRUE(model.loadModel(file));
    const std::map<int, Entity> bones = modelOf(model).bonesIdMapping;

    LogCapture log;
    EXPECT_EQ(reloadJoints(model, file), (std::vector<Entity>{bones.at(1), bones.at(2)}));
    EXPECT_EQ(modelOf(model).bonesIdMapping, bones);
    EXPECT_EQ(log.count(D_LOG_ERROR), 0u) << log.describeErrors();
    EXPECT_EQ(log.count(D_LOG_WARN, "paired its GameObjects again"), 0u);
}

}  // namespace GltfSkinRemapTest_cpp
