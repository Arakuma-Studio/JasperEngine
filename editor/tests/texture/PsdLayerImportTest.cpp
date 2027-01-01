// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Layered PSD import (docs/specs/S94-rendering-anim-gaps.md F48, AC45): a document written by the
// Title Art PSD writer (three pixel layers, two of them in a group, and a hidden one) gives three
// sprites named after the layers and keyed by their layer ids, packed trimmed into a page, and a
// prefab with the group as a parent, each Sprite at its layer's place (within 0.5 px) and the
// stack order as Order in Layer. A reimport of the edited document (a layer renamed, one added on
// top) keeps each layer's key and prefab GameObject id. A cached import whose sheet.json does
// not read (empty, cut short, zeros, garbage) is imported again, not given up on. A sheet's pages are
// at most 4096 px a side (what phones and browsers load) unless a layer is larger itself; a project
// whose sheet importer 1 made one larger page keeps every reference to its sprites.

#include <gtest/gtest.h>

#include "texture/PsdLayerImport.h"
#include "titleart/interchange/psd/PsdWriter.h"

#include "Catalog.h"
#include "Project.h"
#include "Scene.h"
#include "component/MeshComponent.h"
#include "component/SpriteComponent.h"
#include "pixelart/PixelImage.h"
#include "sprite/SpriteSheetIO.h"
#include "sprite/SpriteSheetPool.h"
#include "subsystem/MeshSystem.h"
#include "support/EditorTestSupport.h"
#include "support/TestTempDir.h"

#include <filesystem>
#include <fstream>
#include <iterator>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <optional>

namespace PsdLayerImportTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    constexpr int kDocW = 64, kDocH = 48;

    psd::PsdWriteLayer solidLayer(const std::string& name, int x, int y, int w, int h, uint8_t r, uint8_t g, uint8_t b) {
        psd::PsdWriteLayer layer;
        layer.name = name;
        layer.x = x;
        layer.y = y;
        layer.width = w;
        layer.height = h;
        layer.rgba.resize(static_cast<size_t>(w) * h * 4);
        for (size_t i = 0; i < layer.rgba.size(); i += 4) {
            layer.rgba[i] = r;
            layer.rgba[i + 1] = g;
            layer.rgba[i + 2] = b;
            layer.rgba[i + 3] = 255;
        }
        return layer;
    }

    // bottom first: Body, then the group Head (Face, Hat), then a hidden layer
    psd::PsdWriteDocument character(const std::string& hatName, bool extraOnTop, bool psb = false) {
        psd::PsdWriteDocument doc;
        doc.psb = psb;
        doc.width = kDocW;
        doc.height = kDocH;
        doc.layers.push_back(solidLayer("Body", 20, 20, 24, 24, 200, 40, 40));
        psd::PsdWriteLayer head;
        head.name = "Head";
        head.group = true;
        head.blendKey = "pass";
        head.children.push_back(solidLayer("Face", 24, 4, 16, 16, 240, 200, 150));
        head.children.push_back(solidLayer(hatName, 22, 0, 20, 6, 30, 30, 200));
        doc.layers.push_back(head);
        psd::PsdWriteLayer hidden = solidLayer("Ghost", 0, 0, 8, 8, 0, 255, 0);
        hidden.visible = false;
        doc.layers.push_back(hidden);
        if (extraOnTop) doc.layers.push_back(solidLayer("Sword", 50, 30, 6, 16, 180, 180, 190));
        doc.merged.assign(static_cast<size_t>(kDocW) * kDocH * 4, 0);
        return doc;
    }

    std::vector<uint8_t> bytesOf(const psd::PsdWriteDocument& doc) {
        std::vector<uint8_t> bytes;
        std::string error;
        EXPECT_TRUE(psd::writePsd(doc, bytes, error)) << error;
        return bytes;
    }

    // every GameObject of the prefab by name: its entity id, parent name and components
    struct PrefabObject {
        Entity entity = 0;
        std::string parent;
        YAML::Node components;
    };
    void collect(const YAML::Node& node, const std::string& parent, std::map<std::string, PrefabObject>& out) {
        PrefabObject object;
        object.entity = node["entity"].as<Entity>();
        object.parent = parent;
        object.components = node["components"];
        const std::string name = node["name"].as<std::string>();
        out[name] = object;
        if (node["children"]) {
            for (const YAML::Node& child : node["children"]) collect(child, name, out);
        }
    }

    const PsdLayerNode* findNode(const std::vector<PsdLayerNode>& nodes, const std::string& name) {
        for (const PsdLayerNode& node : nodes) {
            if (node.name == name) return &node;
            if (const PsdLayerNode* found = findNode(node.children, name)) return found;
        }
        return nullptr;
    }

    psd::PsdWriteDocument plainDocument(int w, int h, std::vector<psd::PsdWriteLayer> layers) {
        psd::PsdWriteDocument doc;
        doc.width = w;
        doc.height = h;
        doc.layers = std::move(layers);
        doc.merged.assign(static_cast<size_t>(w) * h * 4, 0);
        return doc;
    }

    // the document of fixtures/psd-layers-importer-1/project/assets/art/poster.psd (it is made here:
    // the file is over a megabyte): two layers that do not fit one 4096 px page together, two that do
    psd::PsdWriteDocument poster() {
        return plainDocument(3200, 3200, {solidLayer("Sky", 0, 0, 3000, 3000, 200, 40, 40), solidLayer("Hill", 200, 200, 3000, 3000, 40, 200, 40),
                                          solidLayer("Tree", 500, 1000, 200, 300, 40, 40, 200), solidLayer("Rock", 1500, 2000, 120, 80, 200, 200, 40)});
    }
    const std::map<std::string, std::array<uint8_t, 3>> kPosterColours = {
        {"Sky", {200, 40, 40}}, {"Hill", {40, 200, 40}}, {"Tree", {40, 40, 200}}, {"Rock", {200, 200, 40}}};

    // the colour in the middle of a frame on its page
    std::array<uint8_t, 3> frameColour(const editor::pixelart::PixelImage& page, const SpriteFrame& frame) {
        Rect rect = frame.rect;
        const editor::pixelart::PixelRgba pixel = page.at(static_cast<int>(rect.getX() + rect.getWidth() / 2), static_cast<int>(rect.getY() + rect.getHeight() / 2));
        return {pixel[0], pixel[1], pixel[2]};
    }

    void writeBytes(const std::filesystem::path& path, const std::vector<uint8_t>& bytes) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }

}

TEST(PsdLayerImportTest, LayersBecomeSprites) {
    const PsdLayerImportResult result = importPsdLayers(bytesOf(character("Hat", false)), "art/hero.psd", 1, {});
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_EQ(result.width, kDocW);
    EXPECT_EQ(result.height, kDocH);
    ASSERT_EQ(result.sheet.frames.size(), 3u) << "three visible pixel layers; the hidden one and the group are no sprites";
    ASSERT_EQ(result.pages.size(), result.sheet.pages.size());
    std::map<std::string, const SpriteFrame*> frames;
    for (const SpriteFrame& frame : result.sheet.frames) frames[frame.name] = &frame;
    ASSERT_TRUE(frames.count("Body") && frames.count("Face") && frames.count("Hat"));
    EXPECT_EQ(frames["Body"]->sourceSize.x, 24.0f);
    EXPECT_EQ(frames["Hat"]->sourceSize.y, 6.0f);
    for (const SpriteFrame& frame : result.sheet.frames) {
        EXPECT_EQ(frame.key.rfind("layer:", 0), 0u) << frame.key;
        // the page holds the layer's colour where the frame is
        const editor::pixelart::PixelImage& page = result.pages[frame.page];
        const editor::pixelart::PixelRgba pixel = page.at(static_cast<int>(frame.rect.getX()) + 1, static_cast<int>(frame.rect.getY()) + 1);
        EXPECT_EQ(pixel[3], 255) << frame.name;
    }
    EXPECT_EQ(result.pages[frames["Body"]->page].at(static_cast<int>(frames["Body"]->rect.getX()) + 2, static_cast<int>(frames["Body"]->rect.getY()) + 2)[0], 200);

    // the tree: Hat above Face in the group, the group above Body; layer centres from the document's
    const PsdLayerNode* body = findNode(result.roots, "Body");
    const PsdLayerNode* hat = findNode(result.roots, "Hat");
    ASSERT_TRUE(body && hat);
    EXPECT_NEAR(body->x, (32.0f - kDocW / 2.0f), 0.5f);
    EXPECT_NEAR(body->y, (kDocH / 2.0f - 32.0f), 0.5f);
    EXPECT_NEAR(hat->x, (32.0f - kDocW / 2.0f), 0.5f);
    EXPECT_NEAR(hat->y, (kDocH / 2.0f - 3.0f), 0.5f);
    EXPECT_LT(body->order, hat->order) << "stack order is Order in Layer";

    const YAML::Node prefab = psdLayerPrefab(result, "art/hero.psd", Guid(), Guid::derive(Guid(), "hero"), false);
    EXPECT_EQ(prefab["type"].as<std::string>(), "Prefab");
    std::map<std::string, PrefabObject> objects;
    collect(prefab["members"][0], "", objects);
    ASSERT_TRUE(objects.count("Head") && objects.count("Face") && objects.count("Hat") && objects.count("Body"));
    EXPECT_FALSE(objects.count("Ghost"));
    EXPECT_EQ(objects["Face"].parent, "Head");
    EXPECT_EQ(objects["Hat"].parent, "Head");
    EXPECT_EQ(objects["Body"].parent, "hero");
    const std::string spriteKey = Catalog::getComponentName(ComponentType::SpriteComponent, true);
    const std::string meshKey = Catalog::getComponentName(ComponentType::MeshComponent, true);
    const std::string transformKey = Catalog::getComponentName(ComponentType::Transform, true);
    const YAML::Node hatSprite = objects["Hat"].components[spriteKey];
    ASSERT_TRUE(hatSprite) << YAML::Dump(objects["Hat"].components);
    EXPECT_NE(YAML::Dump(hatSprite).find("art/hero.psd"), std::string::npos);
    EXPECT_EQ(hatSprite["frameName"].as<std::string>(), "Hat");
    const YAML::Node hatPosition = objects["Hat"].components[transformKey]["position"];
    EXPECT_NEAR(hatPosition[0].as<float>(), hat->x, 0.5f);
    EXPECT_NEAR(hatPosition[1].as<float>(), hat->y, 0.5f);
    // new Sprites, unlit (#364); a prefab an older editor wrote, without the key, keeps its lit ones
    ASSERT_TRUE(objects["Hat"].components[meshKey]["receiveLights"]) << YAML::Dump(objects["Hat"].components[meshKey]);
    EXPECT_FALSE(objects["Hat"].components[meshKey]["receiveLights"].as<bool>());
    EXPECT_FALSE(psdLayerPrefabSpritesLit(prefab));
    const YAML::Node litPrefab = psdLayerPrefab(result, "art/hero.psd", Guid(), Guid::derive(Guid(), "hero"), false, true);
    EXPECT_EQ(YAML::Dump(litPrefab).find("receiveLights"), std::string::npos) << "the lit one writes what older editors wrote";
    EXPECT_TRUE(psdLayerPrefabSpritesLit(litPrefab));
    EXPECT_TRUE(psdLayerPrefabSpritesLit(YAML::Load(YAML::Dump(litPrefab)))) << "read back from its file";
    EXPECT_FALSE(psdLayerPrefabSpritesLit(YAML::Load(YAML::Dump(prefab))));
    const int bodyOrder = objects["Body"].components[meshKey]["sortingOrder"] ? objects["Body"].components[meshKey]["sortingOrder"].as<int>() : 0;
    ASSERT_TRUE(objects["Hat"].components[meshKey]["sortingOrder"]) << YAML::Dump(objects["Hat"].components[meshKey]);
    EXPECT_GT(objects["Hat"].components[meshKey]["sortingOrder"].as<int>(), bodyOrder);

    // a reimport: Hat renamed Cap, a Sword added on top
    const PsdLayerImportResult again = importPsdLayers(bytesOf(character("Cap", true)), "art/hero.psd", 1, {});
    ASSERT_TRUE(again.ok) << again.error;
    ASSERT_EQ(again.sheet.frames.size(), 4u);
    std::map<std::string, std::string> keys, keysAgain;
    for (const SpriteFrame& frame : result.sheet.frames) keys[frame.name] = frame.key;
    for (const SpriteFrame& frame : again.sheet.frames) keysAgain[frame.name] = frame.key;
    EXPECT_EQ(keysAgain["Body"], keys["Body"]);
    EXPECT_EQ(keysAgain["Face"], keys["Face"]);
    EXPECT_EQ(keysAgain["Cap"], keys["Hat"]) << "a renamed layer keeps its sprite's key";
    std::map<std::string, PrefabObject> objectsAgain;
    collect(psdLayerPrefab(again, "art/hero.psd", Guid(), Guid::derive(Guid(), "hero"), false)["members"][0], "", objectsAgain);
    EXPECT_EQ(objectsAgain["Cap"].entity, objects["Hat"].entity) << "the renamed layer keeps its GameObject id";
    EXPECT_EQ(objectsAgain["Body"].entity, objects["Body"].entity);
}

TEST(PsdLayerImportTest, PsbLayersBecomeTheSameSprites) {
    // a Large Document (version 2) of the same layers imports as the PSD does
    const PsdLayerImportResult psdResult = importPsdLayers(bytesOf(character("Hat", false)), "art/hero.psb", 1, {});
    const std::vector<uint8_t> bytes = bytesOf(character("Hat", false, true));
    ASSERT_GE(bytes.size(), 6u);
    EXPECT_EQ(bytes[5], 2) << "the writer made a PSB";
    const PsdLayerImportResult psbResult = importPsdLayers(bytes, "art/hero.psb", 1, {});
    ASSERT_TRUE(psbResult.ok) << psbResult.error;
    ASSERT_EQ(psbResult.sheet.frames.size(), psdResult.sheet.frames.size());
    for (size_t i = 0; i < psbResult.sheet.frames.size(); i++) {
        EXPECT_EQ(psbResult.sheet.frames[i].name, psdResult.sheet.frames[i].name);
        EXPECT_EQ(psbResult.sheet.frames[i].key, psdResult.sheet.frames[i].key);
        EXPECT_EQ(psbResult.sheet.frames[i].sourceSize.x, psdResult.sheet.frames[i].sourceSize.x);
    }
    ASSERT_EQ(psbResult.pages.size(), psdResult.pages.size());
    EXPECT_TRUE(psbResult.pages[0] == psdResult.pages[0]) << "the same pixels";
}

TEST(PsdLayerImportTest, CharacterRigBindsLayersToBones) {
    // the Hat bound at 100% to one bone, the Body to another: the prefab's skeleton, each Sprite Skin bound
    sprite::SpriteSkinSet skins;
    auto quad = [](float w, float h, const std::string& bone, Vector2 head, Vector2 tail) {
        auto skin = std::make_shared<SpriteSkinGeometry>();
        skin->bones.push_back({bone, -1, head, tail});
        skin->vertices = {Vector2(0, 0), Vector2(w, 0), Vector2(w, h), Vector2(0, h)};
        skin->indices = {0, 1, 2, 0, 2, 3};
        SpriteVertexWeights rigid;
        rigid.weights[0] = 1.0f;
        skin->weights.assign(4, rigid);
        return skin;
    };
    skins.sprites["Hat"] = quad(20, 6, "hat", Vector2(10, 6), Vector2(10, 0));
    skins.sprites["Body"] = quad(24, 24, "spine", Vector2(12, 24), Vector2(12, 0));
    const PsdLayerImportResult result = importPsdLayers(bytesOf(character("Hat", false)), "art/hero.psd", 1, skins);
    ASSERT_TRUE(result.ok) << result.error;
    std::map<std::string, PrefabObject> objects;
    collect(psdLayerPrefab(result, "art/hero.psd", Guid(), Guid::derive(Guid(), "hero"), true)["members"][0], "", objects);
    ASSERT_TRUE(objects.count("hat") && objects.count("spine")) << "the bones are GameObjects of the prefab";
    const std::string skinKey = Catalog::getComponentName(ComponentType::SpriteSkinComponent, true);
    const YAML::Node hatSkin = objects["Hat"].components[skinKey];
    ASSERT_TRUE(hatSkin) << YAML::Dump(objects["Hat"].components);
    ASSERT_TRUE(hatSkin["bones"]);
    EXPECT_EQ(hatSkin["bones"][0].as<Entity>(), objects["hat"].entity);
    EXPECT_FALSE(objects["Face"].components[skinKey]) << "a layer without a skin has no Sprite Skin";
    // the hat bone's head at the hat layer's bottom centre, in units from the document's centre
    const YAML::Node position = objects["hat"].components[Catalog::getComponentName(ComponentType::Transform, true)]["position"];
    EXPECT_NEAR(position[0].as<float>(), 32.0f - kDocW / 2.0f, 0.5f);
    EXPECT_NEAR(position[1].as<float>(), kDocH / 2.0f - 6.0f, 0.5f);
}

// a damaged cache record of a layered PSD (what a power cut can leave) is imported again
TEST(PsdLayerImportTest, ADamagedCachedSheetIsImportedAgain) {
    editor::test::ensureEngine();
    jasperengine::test::TestTempDir dir("psd-damaged-sheet");
    Project project;
    project.setSkipProjectLock(true);
    const std::filesystem::path root = dir.path() / "Game";
    std::filesystem::create_directories(root / "assets");
    std::ofstream(root / "project.yaml") << "name: Game\nassetsDir: assets\n";
    ASSERT_TRUE(project.loadProject(root, false));
    const std::filesystem::path psd = project.getAssetsPath() / "art" / "hero.psd";
    std::filesystem::create_directories(psd.parent_path());
    const std::vector<uint8_t> bytes = bytesOf(character("Hat", false));
    {
        std::ofstream out(psd, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        std::ofstream meta(psd.string() + ".meta");
        meta << "import:\n  textureImporter:\n    version: 1\n    importMode: layers\n";
    }
    PsdLayerImporter& importer = PsdLayerImporter::get();
    importer.attach(&project);
    const std::string asset = "art/hero.psd";
    std::string file;
    ASSERT_TRUE(importer.resolve(asset, "sheet", file));
    auto readSheet = [](const std::string& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    const std::string good = readSheet(file);
    ASSERT_TRUE(parseSheet(good).ok());
    const std::vector<std::pair<std::string, std::string>> damage = {
        {"empty", std::string()}, {"cut short", good.substr(0, good.size() / 2)},
        {"zeros", std::string(good.size(), '\0')}, {"garbage", std::string(good.size(), 'x')}};
    for (const auto& [name, text] : damage) {
        SCOPED_TRACE(name);
        {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out << text;
        }
        // (the memo goes, as with an edit of the file; the source's bytes and the key stay)
        importer.invalidate(asset);
        std::string again;
        ASSERT_TRUE(importer.resolve(asset, "sheet", again));
        EXPECT_EQ(again, file);
        SpriteSheetParseResult parsed = parseSheet(readSheet(again));
        ASSERT_TRUE(parsed.ok()) << parsed.error;
        EXPECT_EQ(parsed.sheet->frames.size(), 3u);
    }
    importer.attach(nullptr);
    editor::test::closeProject(project);
}

// a build ships the pages as they are, and a phone or browser whose limit is 4096 px loads none larger
TEST(PsdLayerImportTest, SheetPagesAreAtMost4096UnlessALayerIsLarger) {
    // small layers beside ones at the limit, just under it with the border, and over it
    const PsdLayerImportResult result = importPsdLayers(
        bytesOf(plainDocument(5000, 60, {solidLayer("Limit", 0, 0, 4096, 8, 1, 0, 0), solidLayer("Border", 0, 10, 4094, 8, 2, 0, 0),
                                         solidLayer("Fits", 0, 20, 4092, 8, 3, 0, 0), solidLayer("Over", 0, 30, 5000, 8, 4, 0, 0),
                                         solidLayer("Small", 0, 40, 20, 8, 5, 0, 0)})), "art/strips.psd", 1, {});
    ASSERT_TRUE(result.ok) << result.error;
    ASSERT_EQ(result.sheet.frames.size(), 5u);
    ASSERT_EQ(result.pages.size(), result.sheet.pages.size());
    const std::vector<std::string> names = {"Limit", "Border", "Fits", "Over", "Small"};
    for (size_t i = 0; i < names.size(); i++) {
        const SpriteFrame& frame = result.sheet.frames[i];
        EXPECT_EQ(frame.name, names[i]) << "the frames stay in the layers' order, whatever page they are on";
        ASSERT_LT(frame.page, result.pages.size());
        const editor::pixelart::PixelImage& page = result.pages[frame.page];
        EXPECT_EQ(page.width(), result.sheet.pages[frame.page].width);
        EXPECT_EQ(frameColour(page, frame)[0], i + 1) << frame.name;
        if (frame.name == "Over") EXPECT_GE(page.width(), 5000);
        else EXPECT_LE(std::max(page.width(), page.height()), 4096) << frame.name;
    }
    // over the longest side a layer may have: refused, as before
    const PsdLayerImportResult huge = importPsdLayers(bytesOf(plainDocument(9000, 8, {solidLayer("Huge", 0, 0, 9000, 8, 1, 2, 3)})), "art/huge.psd", 1, {});
    EXPECT_FALSE(huge.ok);
    EXPECT_NE(huge.error.find("Huge"), std::string::npos) << huge.error;
}

// fixtures/psd-layers-importer-1/README.md: sheets as importer 1 wrote them
TEST(PsdLayerImportTest, ASheetOfUpTo4096KeepsItsLayout) {
    const PsdLayerImportResult result = importPsdLayers(bytesOf(character("Hat", false)), "art/hero.psd", 1, {});
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_EQ(writeSheet(result.sheet), editor::test::readText(editor::test::fixture("psd-layers-importer-1/hero-sheet.json")));
}

// A project whose layered PSD importer 1 packed into one page over 4096 px, its import cache with it:
// opening it imports the document again, into pages of at most 4096, and every reference (a scene's
// Sprites, the layers' prefab and its instance, a frame name of a script, a frame index of a clip)
// still shows its layer, also the one now on another page.
TEST(PsdLayerImportTest, AProjectOfImporter1KeepsItsSprites) {
    namespace fs = std::filesystem;
    editor::test::ensureEngine();
    jasperengine::test::TestTempDir dir("psd-importer-1");
    const fs::path root = dir.path() / "Game";
    const fs::path fixture = editor::test::fixture("psd-layers-importer-1");
    fs::copy(fixture / "project", root, fs::copy_options::recursive);
    writeBytes(root / "assets/art/poster.psd", bytesOf(poster()));
    fs::create_directories(root / ".jasperengine/cache/imported/v1");
    fs::copy(fixture / "cache/psd", root / ".jasperengine/cache/imported/v1/psd", fs::copy_options::recursive);
    fs::path oldFile;
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(fixture / "cache/psd")) {
        if (entry.path().filename() == "sheet.json") oldFile = entry.path();
    }
    const SpriteSheetParseResult old = parseSheet(editor::test::readText(oldFile));
    ASSERT_TRUE(old.ok()) << old.error;
    ASSERT_EQ(old.sheet->pages.size(), 1u);
    ASSERT_GT(std::max(old.sheet->pages[0].width, old.sheet->pages[0].height), 4096) << "importer 1's page";
    const std::string prefabFile = "assets/art/poster.psd.prefab";
    const std::string oldPrefab = editor::test::readText(root / prefabFile);

    static std::unique_ptr<Project> project;
    project = std::make_unique<Project>();
    project->setSkipProjectLock(true);
    editor::test::useProjectPaths(project.get());
    ASSERT_TRUE(project->loadProject(root, false));
    const uint32_t sceneId = project->findSceneByPath("scenes/Main.scene");
    SceneProject* sceneProject = project->getScene(sceneId);
    ASSERT_TRUE(sceneProject && sceneProject->scene) << "the project opens its start scene";
    for (const LoadIssue& issue : sceneProject->loadReport.issues) {
        // (the scene stays in the format it was written in, which each later format notes)
        if (issue.kind != LoadIssueKind::Migrated) ADD_FAILURE() << issue.message;
    }

    const std::shared_ptr<const SpriteSheetData> sheet = SpriteSheetPool::get("art/poster.psd");
    ASSERT_TRUE(sheet);
    std::vector<editor::pixelart::PixelImage> pages(sheet->pages.size());
    std::map<std::string, size_t> pageOf;
    for (size_t p = 0; p < pages.size(); p++) {
        EXPECT_LE(std::max(sheet->pages[p].width, sheet->pages[p].height), 4096) << "page " << p;
        std::string error;
        std::optional<editor::pixelart::PixelImage> page = editor::pixelart::PixelImage::loadPng(project->resolveAssetPath(sheet->pages[p].texture), &error);
        ASSERT_TRUE(page) << error;
        pages[p] = std::move(*page);
        pageOf[sheet->pages[p].texture] = p;
    }

    // the sprites themselves: each index, name and key means the same layer (a clip keys the index)
    ASSERT_EQ(sheet->frames.size(), old.sheet->frames.size());
    for (size_t i = 0; i < sheet->frames.size(); i++) {
        const SpriteFrame& was = old.sheet->frames[i];
        const SpriteFrame& now = sheet->frames[i];
        EXPECT_EQ(now.name, was.name);
        EXPECT_EQ(now.key, was.key);
        EXPECT_TRUE(now.sourceSize == was.sourceSize && now.offset == was.offset && now.pivot == was.pivot) << was.name;
        ASSERT_LT(now.page, pages.size());
        EXPECT_EQ(frameColour(pages[now.page], now), kPosterColours.at(was.name)) << was.name;
    }
    EXPECT_NE(sheet->frames[0].page, sheet->frames[1].page) << "Sky and Hill are on two pages now";

    // what the scene draws: its own Sprites and the prefab instance's, each named after its layer
    sceneProject->scene->getSystem<MeshSystem>()->update(0);
    std::map<std::string, int> drawn;
    for (Entity entity : sceneProject->entities) {
        const SpriteComponent* sprite = sceneProject->scene->findComponent<SpriteComponent>(entity);
        MeshComponent* mesh = sceneProject->scene->findComponent<MeshComponent>(entity);
        if (!sprite || !mesh) continue;
        const std::string name = sceneProject->scene->getEntityName(entity);
        SCOPED_TRACE(name);
        const std::string layer = name.substr(name.find(' ') == std::string::npos ? 0 : name.find(' ') + 1);
        ASSERT_TRUE(kPosterColours.count(layer));
        EXPECT_FALSE(sprite->frameUnresolved);
        EXPECT_EQ(sprite->frameName, layer);
        const auto page = pageOf.find(mesh->submeshes[0].material.baseColorTexture.getPath());
        ASSERT_NE(page, pageOf.end()) << mesh->submeshes[0].material.baseColorTexture.getPath();
        const SpriteFrame& frame = sheet->frames[static_cast<size_t>(sprite->builtFrame)];
        EXPECT_EQ(frame.page, page->second) << "the texture bound is the frame's page";
        EXPECT_EQ(frameColour(pages[page->second], frame), kPosterColours.at(layer));
        drawn[layer]++;
    }
    for (const auto& [layer, colour] : kPosterColours) EXPECT_EQ(drawn[layer], 2) << layer << ": a Sprite of the scene and one of the prefab instance";

    // the prefab file is the one importer 1 wrote, and writing it again changes nothing
    std::string error;
    ASSERT_TRUE(PsdLayerImporter::get().writePrefab("art/poster.psd", error)) << error;
    EXPECT_EQ(editor::test::readText(root / prefabFile), oldPrefab);
    editor::test::closeProject(*project);
    SpriteSheetPool::invalidate("art/poster.psd");
}

}  // namespace PsdLayerImportTest_cpp
