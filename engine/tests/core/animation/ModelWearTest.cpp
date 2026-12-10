// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Wear on Skeleton (docs/specs/skeleton-sharing-spring-bones-variations.md AC1-AC5): an outfit's
// joints match the character's bones by name (exactly, then ignoring case and a namespace), the
// skins use them with their own inverse binds and the outfit's matched bones are deactivated, all
// undone when the field is cleared; the outfit's palette follows a moved source bone; an Animator
// in Write Bones Exposed writes the joints an outfit outside its GameObject wears; a bind pose
// moved on one rig is reported; refused sources; a runtime clone wears its own character.

#include <gtest/gtest.h>

#include "AnimatorTestUtil.h"

#include "Scene.h"
#include "animation/ClipBinding.h"
#include "animation/ModelWear.h"
#include "component/MeshComponent.h"
#include "component/ModelComponent.h"
#include "component/Transform.h"
#include "registry/EntityCloner.h"
#include "render/CpuSkin.h"
#include "object/Model.h"
#include "script/LuaBinding.h"

#include "lua.hpp"
#include "LuaBridge.h"
#include "subsystem/MeshSystem.h"
#include "subsystem/TransformPropagation.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace ModelWearTest_cpp {

using namespace jasperengine;
using namespace jasperengine::anim;
using namespace animatortest;

namespace {

    // a model: a root, its bones (name, parent index, local position) and one skinned mesh over them
    struct WearModel {
        Entity root = NULL_ENTITY;
        Entity mesh = NULL_ENTITY;
        std::vector<Entity> bones;
    };

    Entity wearNode(Scene& scene, Entity parent, const std::string& name, Vector3 position){
        Entity entity = scene.createEntity();
        scene.setEntityName(entity, name);
        Transform transform;
        transform.position = position;
        scene.addComponent<Transform>(entity, transform);
        if (parent != NULL_ENTITY) scene.addEntityChild(parent, entity, false);
        return entity;
    }

    WearModel wearModel(Scene& scene, Entity parent, const std::string& name, const std::vector<std::pair<std::string, int>>& bones,
                        const std::vector<Vector3>& positions){
        WearModel out;
        out.root = wearNode(scene, parent, name, Vector3(0, 0, 0));
        for (size_t b = 0; b < bones.size(); b++){
            const Entity boneParent = bones[b].second < 0 ? out.root : out.bones[(size_t)bones[b].second];
            out.bones.push_back(wearNode(scene, boneParent, bones[b].first, positions[b]));
        }
        out.mesh = wearNode(scene, out.root, name + "Mesh", Vector3(0, 0, 0));
        MeshComponent mesh;
        mesh.bonesMatrix.resize(bones.size());
        scene.addComponent<MeshComponent>(out.mesh, mesh);
        ModelComponent model;
        model.needUpdateModel = false;
        model.loadGeneration = 1;
        ModelSkinBinding binding;
        binding.mesh = out.mesh;
        for (size_t b = 0; b < out.bones.size(); b++){
            model.nodesIdMapping[(int)b] = out.bones[b];
            model.bonesNameMapping[bones[b].first] = out.bones[b];
            binding.joints.push_back(out.bones[b]);
            binding.inverseBindMatrices.push_back(computeWorldPose(scene, out.bones[b]).modelMatrix.inverse() *
                                                  computeWorldPose(scene, out.mesh).modelMatrix);
        }
        model.skinBindings.push_back(binding);
        scene.addComponent<ModelComponent>(out.root, model);
        return out;
    }

    const std::vector<std::pair<std::string, int>> kHero = {{"Hips", -1}, {"Spine", 0}, {"Head", 1}, {"LeftArm", 1}};
    const std::vector<Vector3> kHeroAt = {Vector3(0, 1, 0), Vector3(0, 0.3f, 0), Vector3(0, 0.4f, 0), Vector3(0.2f, 0.3f, 0)};

    struct WearScene {
        Scene scene;
        WearModel hero;
        WearModel coat;

        // the coat beside the hero: Hips, mixamorig:Spine (a namespace), leftarm (case), Tail (no match)
        WearScene(){
            hero = wearModel(scene, NULL_ENTITY, "Hero", kHero, kHeroAt);
            coat = wearModel(scene, NULL_ENTITY, "Coat", {{"Hips", -1}, {"mixamorig:Spine", 0}, {"leftarm", 1}, {"Tail", 0}},
                             {Vector3(0, 1, 0), Vector3(0, 0.3f, 0), Vector3(0.2f, 0.3f, 0), Vector3(0, -0.1f, -0.2f)});
        }
        ModelComponent& coatModel(){ return scene.getComponent<ModelComponent>(coat.root); }
        MeshSystem& meshes(){ return *scene.getSystem<MeshSystem>(); }
    };

    float angleBetweenRotations(const Quaternion& a, const Quaternion& b){
        const float dot = std::fabs(a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z);
        return 2.0f * std::acos(std::min(1.0f, dot)) * 57.29577951f;
    }

    float matrixDistance(const Matrix4& a, const Matrix4& b){
        float most = 0.0f;
        for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) most = std::max(most, std::fabs(a[c][r] - b[c][r]));
        return most;
    }

}

TEST(ModelWear, MatchesByNameThenKey){
    WearScene s;
    const WearMatch match = matchWear(&s.scene, s.coat.root, s.hero.root);
    ASSERT_TRUE(match.error.empty()) << match.error;
    EXPECT_EQ(match.total, 4);
    EXPECT_EQ(match.matched, 3);
    EXPECT_EQ(match.unmatched, (std::vector<std::string>{"Tail"}));
    ASSERT_EQ(match.joints.size(), 1u);
    EXPECT_EQ(match.joints[0][0], s.hero.bones[0]) << "Hips by its exact name";
    EXPECT_EQ(match.joints[0][1], s.hero.bones[1]) << "mixamorig:Spine without its namespace";
    EXPECT_EQ(match.joints[0][2], s.hero.bones[3]) << "leftarm whatever its case";
    EXPECT_EQ(match.joints[0][3], NULL_ENTITY);
    EXPECT_FALSE(match.bindMismatch);
    EXPECT_EQ(wearNameKey("mixamorig:LeftArm"), "leftarm");
}

TEST(ModelWear, RefusesItselfANonModelAndACycle){
    WearScene s;
    EXPECT_NE(wearSourceError(&s.scene, s.coat.root, s.coat.root).find("own skeleton"), std::string::npos);
    EXPECT_NE(wearSourceError(&s.scene, s.coat.root, s.hero.bones[0]).find("no Model"), std::string::npos);
    s.scene.getComponent<ModelComponent>(s.hero.root).rootBoneSource = s.coat.root;
    EXPECT_NE(wearSourceError(&s.scene, s.coat.root, s.hero.root).find("wears"), std::string::npos);
    EXPECT_EQ(wearSourceError(&s.scene, s.coat.root, NULL_ENTITY), "");
}

TEST(ModelWear, RemapsJointsAndRestoresOnClear){
    WearScene s;
    const std::vector<Entity> own = s.coatModel().skinBindings[0].joints;
    const uint64_t revision = rigInputsRevision();
    s.coatModel().rootBoneSource = s.hero.root;
    s.meshes().updateWear();
    const ModelSkinBinding& worn = s.coatModel().skinBindings[0];
    EXPECT_EQ(worn.joints, (std::vector<Entity>{s.hero.bones[0], s.hero.bones[1], s.hero.bones[3], own[3]}));
    EXPECT_EQ(worn.ownJoints, own);
    EXPECT_EQ(s.coatModel().wornMatched, 3);
    EXPECT_EQ(s.coatModel().wornUnmatched, (std::vector<std::string>{"Tail"}));
    EXPECT_FALSE(s.scene.isEntityActive(own[0])) << "the coat's matched bones are deactivated";
    EXPECT_FALSE(s.scene.isEntityActive(own[1]));
    EXPECT_TRUE(s.scene.isEntityActive(own[3])) << "an unmatched one keeps its flag";
    EXPECT_TRUE(s.scene.isEntityActive(s.coat.mesh)) << "the mesh stays";
    EXPECT_GT(rigInputsRevision(), revision) << "the Animators bind again";

    // nothing changes: nothing is applied again
    const uint64_t applied = rigInputsRevision();
    s.meshes().updateWear();
    EXPECT_EQ(rigInputsRevision(), applied);

    s.coatModel().rootBoneSource = NULL_ENTITY;
    s.meshes().updateWear();
    EXPECT_EQ(s.coatModel().skinBindings[0].joints, own) << "cleared: its own skeleton again";
    EXPECT_TRUE(s.coatModel().skinBindings[0].ownJoints.empty());
    for (Entity bone : own) EXPECT_TRUE(s.scene.isEntityActive(bone));
    EXPECT_EQ(s.coatModel().wornSource, NULL_ENTITY);
}

TEST(ModelWear, OutfitFollowsTheSource){
    WearScene s;
    s.coatModel().rootBoneSource = s.hero.root;
    s.meshes().updateWear();
    // the hero leans its spine; the coat's palette entry for the spine is the hero's
    s.scene.getComponent<Transform>(s.hero.bones[1]).rotation = aboutX(35.0f);
    s.scene.getComponent<Transform>(s.hero.bones[1]).needUpdate = true;
    cpuskin::updateTransforms(&s.scene);
    std::vector<Matrix4> hero, coat;
    std::string error;
    ASSERT_TRUE(cpuskin::computeSkinMatrices(&s.scene, s.hero.mesh, hero, &error)) << error;
    ASSERT_TRUE(cpuskin::computeSkinMatrices(&s.scene, s.coat.mesh, coat, &error)) << error;
    EXPECT_LT(matrixDistance(coat[1], hero[1]), 1e-5f) << "the same bone, the same bind: the same matrix";
    EXPECT_LT(matrixDistance(coat[2], hero[3]), 1e-5f) << "the arm under the leaning spine";
    EXPECT_GT(matrixDistance(coat[1], Matrix4()), 0.1f) << "and it moved";

    // without the wear the coat stays at its bind pose (the red control of the same check)
    s.coatModel().rootBoneSource = NULL_ENTITY;
    s.meshes().updateWear();
    cpuskin::updateTransforms(&s.scene);
    ASSERT_TRUE(cpuskin::computeSkinMatrices(&s.scene, s.coat.mesh, coat, &error)) << error;
    EXPECT_GT(matrixDistance(coat[1], hero[1]), 0.1f);
}

TEST(ModelWear, ReportsBindPoseMismatch){
    WearScene s;
    // the coat's spine was bound 5 cm forward of the hero's
    ModelSkinBinding& binding = s.coatModel().skinBindings[0];
    binding.inverseBindMatrices[1] = (Matrix4::translateMatrix(Vector3(0, 0, 0.05f)) * binding.inverseBindMatrices[1].inverse()).inverse();
    const WearMatch match = matchWear(&s.scene, s.coat.root, s.hero.root);
    EXPECT_NEAR(match.bindDistance, 0.05f, 1e-4f);
    EXPECT_EQ(match.worstBone, "mixamorig:Spine");
    EXPECT_TRUE(match.bindMismatch);
    ASSERT_FALSE(match.warnings.empty());
    EXPECT_NE(match.warnings[0].find("rest pose"), std::string::npos);
}

TEST(ModelWear, CloneRemapsTheSource){
    WearScene s;
    s.coatModel().rootBoneSource = s.hero.root;
    s.meshes().updateWear();
    // the hero with the coat under it, cloned together: the copy wears the copied hero
    s.scene.addEntityChild(s.hero.root, s.coat.root, false);
    const std::vector<Entity> copies = EntityCloner::clone(&s.scene, EntityCloner::collectHierarchy(&s.scene, s.hero.root), &s.scene);
    ASSERT_FALSE(copies.empty());
    const Entity copy = copies[0];
    Entity copiedCoat = NULL_ENTITY;
    for (Entity child : anim::getChildren(&s.scene, copy)) if (s.scene.getEntityName(child) == "Coat") copiedCoat = child;
    ASSERT_NE(copiedCoat, NULL_ENTITY);
    const ModelComponent& model = s.scene.getComponent<ModelComponent>(copiedCoat);
    EXPECT_EQ(model.rootBoneSource, copy);
    const Entity copiedHips = s.scene.getComponent<ModelComponent>(copy).bonesNameMapping.at("Hips");
    EXPECT_EQ(model.skinBindings[0].joints[0], copiedHips) << "its skin uses the copied hero's bones";
}

// R6: an Animator in Write Bones Exposed writes the joints an outfit outside its GameObject wears
TEST(ModelWear, AnimatorWritesTheJointsAnOutfitWears){
    struct Fixture : AnimatorFixture {} f;
    // the fixture's Hero > Hips > Spine > Head, Leg > Foot; a Spine clip
    ClipData data;
    data.wrap = ClipWrapMode::Loop;
    // the head: a leaf, so Write Bones Exposed leaves it to the Animator's own skins
    data.tracks = {track("Hips/Spine/Head", ClipChannel::Rotation, {key(0, {0, 0, 0, 1}), key(1, {0.3826834f, 0, 0, 0.9238795f})})};
    const std::string clip = f.clip("lean", data);
    AnimatorComponent& animator = f.animator(f.controllerFile("lean", controller({}, {state("Lean", clip)})));
    animator.writeBones = AnimatorWriteBones::Exposed;
    // the hero's model (its skin on the fixture's bones) and a coat at the scene root wearing it
    ModelComponent heroModel;
    heroModel.needUpdateModel = false;
    heroModel.bonesNameMapping = {{"Hips", f.hips}, {"Spine", f.spine}, {"Head", f.head}};
    heroModel.nodesIdMapping = {{0, f.hips}, {1, f.spine}, {2, f.head}};
    f.scene.addComponent<ModelComponent>(f.root, heroModel);
    WearModel coat = wearModel(f.scene, NULL_ENTITY, "Coat", {{"Hips", -1}, {"Spine", 0}, {"Head", 1}},
                               {Vector3(0, 1, 0), Vector3(0, 0.3f, 0), Vector3(0, 0.4f, 0)});
    f.step(0.0);
    f.step(0.5);
    EXPECT_EQ(f.rotation(f.head), Quaternion()) << "Exposed: the head is not written (nothing wears it yet)";

    f.scene.getComponent<ModelComponent>(coat.root).rootBoneSource = f.root;
    f.scene.getSystem<MeshSystem>()->updateWear();
    f.step(0.25);
    EXPECT_GT(angleBetweenRotations(f.rotation(f.head), Quaternion()), 1.0f) << "worn: the Animator writes the head for the coat";
}

// R15: Lua's rootBoneSource (a GameObject's id or nil; a refused one changes nothing) and getUnmatchedBones
TEST(ModelWear, LuaFieldAndUnmatchedBones){
    WearScene s;
    lua_State* L = LuaBinding::getLuaState();
    ASSERT_TRUE(L != nullptr);
    luabridge::setGlobal(L, Model(&s.scene, s.coat.root), "wearCoat");
    luabridge::setGlobal(L, (lua_Integer)s.hero.root, "wearHeroId");
    luabridge::setGlobal(L, (lua_Integer)s.coat.root, "wearCoatId");
    ASSERT_EQ(luaL_dostring(L,
        "local coat = wearCoat\n"
        "local before = tostring(coat.rootBoneSource)\n"
        "coat.rootBoneSource = wearHeroId\n"
        "local set = coat.rootBoneSource == wearHeroId\n"
        "local missing = table.concat(coat:getUnmatchedBones(), ',')\n"
        "coat.rootBoneSource = wearCoatId\n"
        "local kept = coat.rootBoneSource == wearHeroId\n"
        "coat.rootBoneSource = nil\n"
        "wearResult = before .. '|' .. tostring(set) .. '|' .. missing .. '|' .. tostring(kept) .. '|' .. tostring(coat.rootBoneSource)"), LUA_OK)
        << lua_tostring(L, -1);
    lua_getglobal(L, "wearResult");
    const std::string result = lua_tostring(L, -1) ? lua_tostring(L, -1) : "";
    lua_pop(L, 1);
    EXPECT_EQ(result, "nil|true|Tail|true|nil") << "nil before, set, the unmatched joint, itself refused, cleared";
}

} // namespace ModelWearTest_cpp
