// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The lists and custom values set_properties takes (McpValues::appendChangeCommands, on a headless Project
// copied from tools/fixtures/prefab-runtime): a texture in one is given as a single texture field's is, a
// value its decode would drop is an error that names the field and its form, and what get_entity returns,
// in either detail, can be set again and changes nothing.

#include "Catalog.h"
#include "Project.h"
#include "command/UndoFakeCommand.h"
#include "command/type/MultiPropertyCmd.h"
#include "mcp/McpValues.h"
#include "reflect/Reflect.h"
#include "support/EditorTestSupport.h"
#include "support/TestTempDir.h"
#include "util/EntityClipboard.h"
#include "util/ProjectUtils.h"

#include <gtest/gtest.h>

#include <cctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace McpGivenValuesTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::test;
using jasperengine::editor::mcp::Json;
using jasperengine::editor::mcp::McpValues;
namespace fs = std::filesystem;

class McpGivenValuesTest : public ::testing::Test {
protected:
    UndoStatics statics;
    jasperengine::test::TestTempDir dir{"mcp_given_values"};
    std::unique_ptr<Project> project;
    SceneProject* scene = nullptr;

    void SetUp() override {
        fs::copy(fs::path(JASPER_TEST_REPO_DIR) / "tools/fixtures/prefab-runtime", dir.path(),
                 fs::copy_options::recursive | fs::copy_options::overwrite_existing);
        project = std::make_unique<Project>();
        project->setSkipProjectLock(true);
        ASSERT_TRUE(project->loadProject(dir.path(), false));
        for (SceneProject& candidate : project->getScenes()) {
            if (!candidate.filepath.empty() && !candidate.scene) project->loadScene(candidate.filepath, false, false, true);
        }
        for (SceneProject& candidate : project->getScenes()) {
            if (candidate.scene && candidate.name == "Main Scene") scene = &candidate;
        }
        ASSERT_NE(scene, nullptr);
        project->setSelectedSceneId(scene->id);
        for (const char* name : {"old.png", "new.png"}) {
            const fs::path file = project->resolveAssetPath(std::string("textures/") + name);
            fs::create_directories(file.parent_path());
            std::ofstream(file, std::ios::binary) << name;
        }
    }

    void TearDown() override {
        if (project) closeProject(*project);
        project.reset();
    }

    Entity make(ComponentType type) {
        const Entity entity = scene->scene->createEntity();
        scene->entities.push_back(entity);
        ProjectUtils::addEntityComponent(scene->scene, entity, type, scene->entities);
        return entity;
    }

    YAML::Node encoded(Entity entity, ComponentType type) { return EntityClipboard::encodeComponent(scene->scene, entity, type); }
    std::string text(Entity entity, ComponentType type) { return YAML::Dump(encoded(entity, type)); }

    // one set_properties change: "" when it is taken, else its error
    std::string change(Entity entity, ComponentType type, const Json& change, std::unique_ptr<MultiPropertyCmd>* done = nullptr) {
        Json full = change;
        full["component"] = reflect::find(type)->key;
        std::vector<McpValues::Change> changes;
        std::string error;
        auto multi = std::make_unique<MultiPropertyCmd>();
        if (!McpValues::parseChanges(Json::array({full}), changes, error) ||
            !McpValues::appendChangeCommands(project.get(), scene, {entity}, changes, *multi, error) || !multi->execute()) {
            return error.empty() ? "refused" : error;
        }
        if (done) *done = std::move(multi);
        return "";
    }
    std::string set(Entity entity, ComponentType type, const std::string& property, const Json& value, std::unique_ptr<MultiPropertyCmd>* done = nullptr) {
        return change(entity, type, Json{{"property", property}, {"value", value}}, done);
    }
};

TEST_F(McpGivenValuesTest, ATextureInAListTakesTheFormsOfATextureField) {
    struct Row {
        ComponentType type;
        const char* property;
        const char* value;      // TEXTURE: the texture
        const char* texture;    // where it is, as the error names it
    };
    const Row rows[] = {
        {ComponentType::LightComponent, "spotMask", "TEXTURE", "spotMask"},   // a field of its own: the forms themselves
        {ComponentType::TerrainComponent, "blendMaps", "[TEXTURE]", "blendMaps[0]"},
        {ComponentType::TerrainComponent, "surfaceLayers", R"([{"uvScale": [2, 2]}, {"colorTexture": TEXTURE}])", "surfaceLayers[1].colorTexture"},
        {ComponentType::TerrainComponent, "foliageLayers", R"([{"densityMap": TEXTURE}])", "foliageLayers[0].densityMap"},
        {ComponentType::VoxelVolumeComponent, "materialSlots", R"([{"layer": {"normalTexture": TEXTURE}}])", "materialSlots[0].layer.normalTexture"},
        {ComponentType::MeshComponent, "submeshes", R"([{"material": {"baseColorTexture": TEXTURE}}])", "submeshes[0].material.baseColorTexture"},
        {ComponentType::MeshComponent, "submeshes", R"([{"material": {"shaderTextures": {"u_detail": TEXTURE}}}])", "submeshes[0].material.shaderTextures.u_detail"},
    };
    for (const Row& row : rows) {
        SCOPED_TRACE(row.texture);
        const Entity entity = make(row.type);
        // an empty list of Material Slots is not in the encoding, and set_properties does not know it then
        if (row.type == ComponentType::VoxelVolumeComponent) {
            const reflect::ComponentDesc* desc = reflect::find(row.type);
            const reflect::FieldDesc* slots = reflect::findField(*desc, row.property);
            slots->arrayOps->resize(slots->ref(desc->find(scene->scene, entity)), 1);
        }
        const auto given = [&row](const Json& texture) {
            std::string value = row.value;
            value.replace(value.find("TEXTURE"), 7, texture.dump());
            return Json::parse(value);
        };
        const auto path = [&] {
            const YAML::Node node = McpValues::findYamlPath(encoded(entity, row.type), std::string(row.texture) + ".path");
            return node && node.IsScalar() ? node.Scalar() : std::string("none");
        };
        for (const Json& texture : {Json("textures/new.png"), Json{{"path", "textures/new.png"}}, Json{{"path", "textures/new.png"}, {"wrap_u", "repeat"}}}) {
            SCOPED_TRACE(texture.dump());
            ASSERT_EQ(set(entity, row.type, row.property, given("textures/old.png")), "");
            ASSERT_EQ(path(), "textures/old.png");
            EXPECT_EQ(set(entity, row.type, row.property, given(texture)), "");
            EXPECT_EQ(path(), "textures/new.png");
        }
        // the one it has, in the short form
        EXPECT_EQ(set(entity, row.type, row.property, given(Json{{"path", "textures/new.png"}})), "");
        EXPECT_EQ(path(), "textures/new.png");
        ASSERT_EQ(set(entity, row.type, row.property, given("textures/old.png")), "");
        const std::string before = text(entity, row.type);
        for (const Json& texture : {Json("assets/textures/gone.png"), Json(5), Json::array({1, 2}), Json{{"file", "textures/new.png"}}}) {
            SCOPED_TRACE(texture.dump());
            const std::string error = set(entity, row.type, row.property, given(texture));
            EXPECT_NE(error.find(row.texture), std::string::npos) << error;
            EXPECT_NE(error.find(texture.is_string() ? "does not exist" : "path"), std::string::npos) << error;
            EXPECT_EQ(text(entity, row.type), before);
        }
        EXPECT_EQ(set(entity, row.type, row.property, given(nullptr)), "");
        EXPECT_EQ(path(), "none");
    }
    // an inserted one
    const Entity terrain = make(ComponentType::TerrainComponent);
    ASSERT_EQ(set(terrain, ComponentType::TerrainComponent, "blendMaps", Json::array({"textures/old.png"})), "");
    EXPECT_EQ(change(terrain, ComponentType::TerrainComponent, Json{{"property", "blendMaps"}, {"insert", "textures/new.png"}}), "");
    EXPECT_EQ(McpValues::findYamlPath(encoded(terrain, ComponentType::TerrainComponent), "blendMaps[1].path").Scalar(), "textures/new.png");
    const std::string error = change(terrain, ComponentType::TerrainComponent, Json{{"property", "blendMaps"}, {"insert", 5}, {"index", 0}});
    EXPECT_NE(error.find("blendMaps[0]"), std::string::npos) << error;
}

TEST_F(McpGivenValuesTest, AValueTheDecodeWouldDropIsAnError) {
    struct Row {
        ComponentType type;
        const char* property;
        const char* value;
        const char* field;   // the error names it
        const char* form;    // and what it takes
    };
    const Row rows[] = {
        {ComponentType::TerrainComponent, "surfaceLayers", R"([{"colourTexture": "textures/new.png"}])", "surfaceLayers[0].colourTexture", "colorTexture"},
        {ComponentType::TerrainComponent, "surfaceLayers", R"([{"colorFactor": [1, 0, 0]}])", "surfaceLayers[0].colorFactor", "4 numbers"},
        {ComponentType::TerrainComponent, "surfaceLayers", R"([{"colorFactor": "#ff0000"}])", "surfaceLayers[0].colorFactor", "4 numbers"},
        {ComponentType::TerrainComponent, "surfaceLayers", R"([{}, {"roughnessFactor": "rough"}])", "surfaceLayers[1].roughnessFactor", "a number"},
        {ComponentType::TerrainComponent, "surfaceLayers", R"([{"cliffProjection": "sideways"}])", "surfaceLayers[0].cliffProjection", "one of"},
        {ComponentType::TerrainComponent, "surfaceLayers", R"({"colorTexture": "textures/new.png"})", "surfaceLayers", "a list"},
        {ComponentType::TerrainComponent, "surfaceLayers", R"(["textures/new.png"])", "surfaceLayers[0]", "an object"},
        {ComponentType::MeshComponent, "submeshes", R"([{"material": "materials/Rock.material"}])", "submeshes[0].material", ".material file"},
        {ComponentType::LevelWorldComponent, "focus", R"(["Player"])", "focus[0]", "id"},
        {ComponentType::LevelWorldComponent, "focus", R"([987654])", "focus[0]", "no GameObject"},
    };
    for (const Row& row : rows) {
        SCOPED_TRACE(std::string(row.property) + " " + row.value);
        const Entity entity = make(row.type);
        const std::string before = text(entity, row.type);
        const std::string error = set(entity, row.type, row.property, Json::parse(row.value));
        EXPECT_NE(error.find(row.field), std::string::npos) << error;
        EXPECT_NE(error.find(row.form), std::string::npos) << error;
        EXPECT_EQ(text(entity, row.type), before);
    }
}

// What does not come back as it was read, and why. Each is an error or more than the value, never a loss
struct NotAsRead {
    const char* property;   // "component.name", every index as []
    const char* what;       // in what the test reports
};
const NotAsRead NOT_AS_READ[] = {
    // by intent the value brings what it needs along
    {"linerenderer.positions", "to \"mode: polyline\""},
    {"recttransform.anchorPointLeft", "to \"usingAnchors: true\""},
    {"recttransform.anchorPointTop", "to \"usingAnchors: true\""},
    {"recttransform.anchorPointRight", "to \"usingAnchors: true\""},
    {"recttransform.anchorPointBottom", "to \"usingAnchors: true\""},
    {"recttransform.anchorOffsetLeft", "to \"usingAnchors: true\""},
    {"recttransform.anchorOffsetTop", "to \"usingAnchors: true\""},
    {"recttransform.anchorOffsetRight", "to \"usingAnchors: true\""},
    {"recttransform.anchorOffsetBottom", "to \"usingAnchors: true\""},
    // another tool sets it, and the error names the tool
    {"lattice.resolutionX", "edit_lattice"},
    {"lattice.resolutionY", "edit_lattice"},
    {"lattice.resolutionZ", "edit_lattice"},
    // read, and refused when it is set
    {"camera.type", "is not one of"},
    {"script.scripts", "Unknown property"},
    {"texteffect.layers[].gradient", "Unknown property"},
    {"voxelvolume.materialSlots", "Unknown property"},   // only while it is empty
    {"model.removedParts", "is a list"},                 // only while it is empty
    // an empty one reads as null, and the scene keeps the key with it
    {"tilemaplayer.bakedTiles", "to \"bakedTiles: ~\""},
    {"tilemaplayer.chunks", "to \"chunks: ~\""},
    {"tilemaplayer.valueTable", "to \"valueTable: ~\""},
};

// What get_entity returns is taken back: every property of every component, its lists filled, by the
// component's encoding (detail "yaml") and as its custom properties read (detail "values")
TEST_F(McpGivenValuesTest, WhatIsReadCanBeSetAgain) {
    const Entity other = make(ComponentType::Transform);
    // the lists get what their checks ask for: a name of its own for each element, a GameObject that is
    // there, an effect's type, and maps clamped and kept in memory as the terrain sets them
    int names = 0;
    void* root = nullptr;
    const auto image = [] {
        Texture texture("textures/old.png");
        texture.setWrapU(TextureWrap::CLAMP_TO_EDGE);
        texture.setWrapV(TextureWrap::CLAMP_TO_EDGE);
        texture.setReleaseDataAfterLoad(false);
        return texture;
    };
    const std::function<void(const reflect::StructDesc&, void*)> fill = [&](const reflect::StructDesc& desc, void* owner) {
        for (const reflect::FieldDesc& field : desc.fields) {
            if (!reflect::isSaved(field) || (field.flags & reflect::Derived)) continue;
            void* value = field.ref(owner);
            if (field.kind == reflect::Kind::Texture) *static_cast<Texture*>(value) = image();
            if (field.kind == reflect::Kind::Entity && owner != root) *static_cast<Entity*>(value) = other;
            if (field.kind == reflect::Kind::String && owner != root) {
                std::string& text = *static_cast<std::string*>(value);
                if (std::string(field.name) == "name") text = "part " + std::to_string(++names);
                if (std::string(field.name) == "type") text = "lowpass";
            }
            if (field.kind == reflect::Kind::Struct && field.structDesc) fill(*field.structDesc, value);
            if (field.kind != reflect::Kind::Array || !field.arrayOps || !field.elementOps) continue;
            if (field.arrayOps->size(value) < 2) field.arrayOps->resize(value, 2);
            std::string count = std::string("num") + field.name;
            count[3] = static_cast<char>(std::toupper(static_cast<unsigned char>(count[3])));
            const reflect::FieldDesc* counter = reflect::findSegment(desc, count);
            if (counter && counter->kind == reflect::Kind::UInt) *static_cast<unsigned int*>(counter->ref(owner)) = 2;
            for (size_t i = 0; i < 2 && i < field.arrayOps->size(value); i++) {
                void* element = field.arrayOps->at(value, i);
                if (field.elementOps->kind == reflect::Kind::Entity) *static_cast<Entity*>(element) = other;
                if (field.elementOps->kind == reflect::Kind::Texture) *static_cast<Texture*>(element) = image();
                if (field.elementOps->kind == reflect::Kind::String) *static_cast<std::string*>(element) = "part " + std::to_string(++names);
                if (field.elementOps->kind == reflect::Kind::Struct && field.structDesc) fill(*field.structDesc, element);
            }
        }
    };
    const auto firstChange = [](const std::string& before, const std::string& after) {
        std::istringstream was(before), is(after);
        std::string old, now;
        do {
            old.clear();
            now.clear();
            std::getline(was, old);
            std::getline(is, now);
        } while (old == now && (was || is));
        return "changed \"" + old + "\" to \"" + now + "\"";
    };
    const auto withoutIndices = [](std::string name) {
        for (size_t open = name.find('['); open != std::string::npos; open = name.find('[', open + 1)) name.erase(open + 1, name.find(']', open) - open - 1);
        return name;
    };
    size_t taken = 0, lists = 0;
    std::set<std::string> met, nothingToRead;
    std::vector<std::string> odd;
    for (const reflect::ComponentDesc* desc : reflect::all()) {
        for (const bool filled : {false, true}) {
            SCOPED_TRACE(std::string(desc->key) + (filled ? ", filled" : ""));
            const Entity entity = make(desc->type);
            if (!desc->find(scene->scene, entity)) {
                odd.push_back(std::string(desc->key) + ": was not added");
                continue;
            }
            if (filled) {
                root = desc->find(scene->scene, entity);
                fill(desc->body, root);
            }
            std::vector<std::pair<std::string, Json>> properties;
            for (const auto& item : encoded(entity, desc->type)) properties.emplace_back(item.first.Scalar(), McpValues::yamlToJson(item.second));
            McpValues::ReadContext context;
            context.project = project.get();
            context.scene = scene;
            context.entity = entity;
            context.component = desc->type;
            for (const auto& [name, property] : Catalog::findEntityProperties(scene->scene, entity, desc->type)) {
                if (property.type == PropertyType::Custom) properties.emplace_back(name, McpValues::readProperty(context, name, property));
            }
            if (properties.empty()) nothingToRead.insert(desc->key);
            for (const auto& [name, value] : properties) {
                const std::string before = text(entity, desc->type);
                std::unique_ptr<MultiPropertyCmd> done;
                std::string error;
                try {
                    error = set(entity, desc->type, name, value, &done);
                } catch (const std::exception& e) {
                    error = std::string("threw: ") + e.what();
                }
                const std::string after = text(entity, desc->type);
                if (error.empty() && after == before) {
                    taken++;
                    lists += filled && value.is_array() && !value.empty();
                    continue;
                }
const std::string why = error.empty() ? firstChange(before, after) : error;
                const NotAsRead* known = nullptr;
                for (const NotAsRead& entry : NOT_AS_READ) {
                    if (entry.property == withoutIndices(std::string(desc->key) + "." + name) && why.find(entry.what) != std::string::npos) known = &entry;
                }
                if (known) met.insert(known->property);
                else odd.push_back(std::string(desc->key) + "." + name + (filled ? " (filled)" : "") + ": " + why.substr(0, 200));
                if (done) done->undo();
            }
        }
    }
    // by intent a camera given a target looks at it, also when it is the target it had
    const Entity camera = make(ComponentType::CameraComponent);
    ASSERT_EQ(set(camera, ComponentType::CameraComponent, "useTarget", false), "");
    YAML::Node looking = encoded(camera, ComponentType::CameraComponent);
    ASSERT_EQ(set(camera, ComponentType::CameraComponent, "target", McpValues::yamlToJson(looking["target"])), "");
    looking["useTarget"] = true;
    EXPECT_EQ(text(camera, ComponentType::CameraComponent), YAML::Dump(looking));
    std::string all;
    for (const std::string& line : odd) all += "\n  " + line;
    EXPECT_EQ(all, "");
    for (const NotAsRead& entry : NOT_AS_READ) EXPECT_TRUE(met.count(entry.property)) << entry.property << " comes back now: take it off the table";
    // these write nothing at their defaults
    EXPECT_EQ(nothingToRead, (std::set<std::string>{"audiosnapshot", "safearea", "terrainworld", "vertexcolors"}));
    // (2362 and 273 when this was written)
    EXPECT_GE(taken, 2300u);
    EXPECT_GE(lists, 260u);
    std::cout << "set again: " << taken << ", filled lists: " << lists << ", odd: " << odd.size() << std::endl;
}

}  // namespace McpGivenValuesTest_cpp
