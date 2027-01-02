// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Asset identity in the editor (docs/specs/S04-asset-identity.md §7): the meta format, the
// content hash, model sub-assets, the AssetDatabase on scratch projects (upgrade, external
// moves, copies, sub-asset matching, resolution), the dependency index and the reference
// field table.

#include <gtest/gtest.h>

#include "LinkedEntryLimit.h"
#include "asset/AssetFileWrite.h"
#include "asset/AssetIndex.h"
#include "asset/AssetMeta.h"
#include "asset/AssetRefSchema.h"
#include "asset/AssetTypes.h"
#include "asset/ContentHash.h"
#include "asset/ModelSubAssets.h"
#include "asset/PathOnlyGuids.h"
#include "asset/TextReferences.h"
#include "util/AssetDatabase.h"
#include "util/SafeWrite.h"
#include "Out.h"
#include "io/AtomicFile.h"
#include "io/watch/FileWatchService.h"

#include "Catalog.h"
#include "reflect/Reflect.h"
#include "component/AudioSourceComponent.h"
#include "component/ButtonComponent.h"
#include "component/LightComponent.h"
#include "component/LineRendererComponent.h"
#include "component/MeshComponent.h"
#include "component/ModelComponent.h"
#include "component/PoseAnimatorComponent.h"
#include "component/AnimationPlayerComponent.h"
#include "component/NavGridComponent.h"
#include "component/NavMeshSurfaceComponent.h"
#include "component/PointsComponent.h"
#include "component/PrefabComponent.h"
#include "component/ReflectionProbeComponent.h"
#include "component/ScriptComponent.h"
#include "component/SkyboxComponent.h"
#include "component/TerrainComponent.h"
#include "component/TextComponent.h"
#include "component/UIComponent.h"
#include "component/UIDocumentComponent.h"
#include "registry/EntityRegistry.h"

#ifndef _WIN32
#include <unistd.h>
#endif

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <thread>

namespace asset_AssetIdentityTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    // A scratch project directory, removed afterwards
    class AssetTestDir {
    public:
        AssetTestDir() {
            std::random_device device;
            path = fs::temp_directory_path() / ("je-asset-test-" + std::to_string(device()) + std::to_string(device()));
            fs::create_directories(path);
        }
        ~AssetTestDir() {
            std::error_code ec;
            fs::remove_all(path, ec);
        }
        fs::path path;
    };

    std::string assetIdentityRead(const fs::path& file) {
        std::ifstream in(file, std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        return text.str();
    }

    void assetIdentityWrite(const fs::path& file, const std::string& text) {
        fs::create_directories(file.parent_path());
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << text;
    }

    // mtimes have coarse granularity on some filesystems: a rewrite must look changed
    void touchLater(const fs::path& file) {
        fs::last_write_time(file, fs::last_write_time(file) + std::chrono::seconds(2));
    }

    fs::path repoFixture(const std::string& name) {
        return fs::path(JASPER_TEST_REPO_DIR) / "tools" / "fixtures" / name;
    }

    fs::path assetIdentityCopyFixture(const std::string& name, const fs::path& into) {
        fs::copy(repoFixture(name), into, fs::copy_options::recursive);
        return into;
    }

    std::string assetIdentityGltf(const std::vector<std::string>& meshNames, const std::string& padding = std::string()) {
        std::string meshes;
        for (size_t i = 0; i < meshNames.size(); i++) {
            meshes += std::string(i ? ", " : "") + (meshNames[i].empty() ? "{\"primitives\": []}" : "{\"name\": \"" + meshNames[i] + "\", \"primitives\": []}");
        }
        return "{\"asset\": {\"version\": \"2.0\"}, \"meshes\": [" + meshes + "], \"materials\": [{\"name\": \"Paint\"}]}" + padding + "\n";
    }

    std::map<std::string, Guid> subAssetGuids(const AssetDatabase& database, const std::string& path) {
        AssetDatabase::AssetInfo info;
        std::map<std::string, Guid> byKey;
        if (database.getInfo(fs::path(path), info)) {
            for (const AssetDatabase::SubAsset& sub : info.subAssets) byKey[sub.key] = sub.guid;
        }
        return byKey;
    }

}

// ==================================================================== AssetMeta

TEST(AssetMeta, NewMetaIsCanonical) {
    AssetMeta meta;
    meta.guid = Guid::parse("4b1e9c0d2a7f4e31b6c58d0f9e2a7c13");
    meta.addFormerGuid(Guid::parse("9c1d0f3e5b7a42c8a1e06d2f4b8c7a19"));
    meta.addFormerGuid(Guid::parse("0c1d0f3e5b7a42c8a1e06d2f4b8c7a19"));
    meta.setSubAssets({{"mesh:Body", Guid::parse("7f2c0f3e5b7a42c8a1e06d2f4b8c7a19"), "Body"},
                       {"animation#3", Guid::parse("21d00f3e5b7a42c8a1e06d2f4b8c7a19"), ""}});
    EXPECT_EQ(meta.serialize(),
        "metaVersion: 1\n"
        "guid: 4b1e9c0d2a7f4e31b6c58d0f9e2a7c13\n"
        "formerGuids: [0c1d0f3e5b7a42c8a1e06d2f4b8c7a19, 9c1d0f3e5b7a42c8a1e06d2f4b8c7a19]\n"
        "subAssets:\n"
        "  - {key: \"animation#3\", guid: 21d00f3e5b7a42c8a1e06d2f4b8c7a19, name: \"\"}\n"
        "  - {key: \"mesh:Body\", guid: 7f2c0f3e5b7a42c8a1e06d2f4b8c7a19, name: Body}\n");
    AssetMeta parsed;
    ASSERT_TRUE(AssetMeta::parse(meta.serialize(), parsed));
    EXPECT_EQ(parsed.guid, meta.guid);
    EXPECT_EQ(parsed.formerGuids, meta.formerGuids);
    ASSERT_EQ(parsed.subAssets.size(), 2u);
    EXPECT_EQ(parsed.subAssets[1].name, "Body");
}

// AC15: sections this editor does not own survive edits byte for byte
TEST(AssetMeta, PreservesUnknownSections) {
    const std::string text =
        "metaVersion: 1\n"
        "guid: 4b1e9c0d2a7f4e31b6c58d0f9e2a7c13\n"
        "import:\n"
        "  textureImporter: {version: 1, compression: astc}   # S14\n"
        "  maxSize: 2048\n"
        "labels: [hero, ui]\n"
        "futureKey:\n"
        "  - {a: 1}\n"
        "  - b\n";
    AssetMeta meta;
    ASSERT_TRUE(AssetMeta::parse(text, meta));
    // unchanged: identical bytes
    EXPECT_EQ(meta.serialize(), text);
    // a former GUID added: one line in its place, the rest as it was
    meta.addFormerGuid(Guid::parse("9c1d0f3e5b7a42c8a1e06d2f4b8c7a19"));
    const std::string edited = meta.serialize();
    EXPECT_EQ(edited,
        "metaVersion: 1\n"
        "guid: 4b1e9c0d2a7f4e31b6c58d0f9e2a7c13\n"
        "formerGuids: [9c1d0f3e5b7a42c8a1e06d2f4b8c7a19]\n"
        "import:\n"
        "  textureImporter: {version: 1, compression: astc}   # S14\n"
        "  maxSize: 2048\n"
        "labels: [hero, ui]\n"
        "futureKey:\n"
        "  - {a: 1}\n"
        "  - b\n");
    EXPECT_EQ(meta.getSection("labels"), "[hero, ui]\n");
    // and removed again: the original
    ASSERT_TRUE(AssetMeta::parse(edited, meta));
    meta.removeFormerGuid(Guid::parse("9c1d0f3e5b7a42c8a1e06d2f4b8c7a19"));
    EXPECT_EQ(meta.serialize(), text);
}

TEST(AssetMeta, ReadsCrlfAndRejectsMetasWithoutGuid) {
    AssetMeta meta;
    ASSERT_TRUE(AssetMeta::parse("metaVersion: 1\r\nguid: 4b1e9c0d2a7f4e31b6c58d0f9e2a7c13\r\n", meta));
    EXPECT_EQ(meta.guid.str(), "4b1e9c0d2a7f4e31b6c58d0f9e2a7c13");
    EXPECT_EQ(meta.serialize().find('\r'), std::string::npos);
    EXPECT_FALSE(AssetMeta::parse("metaVersion: 1\nguid: nope\n", meta));
    EXPECT_FALSE(AssetMeta::parse("- just a list\n", meta));
}

// ==================================================================== content hash, models, text

TEST(ContentHash, MatchesXxh64Vectors) {
    EXPECT_EQ(ContentHash::of(""), 0xEF46DB3751D8E999ULL);
    EXPECT_EQ(ContentHash::of("a"), 0xD24EC4F1A98C6E5BULL);
    EXPECT_EQ(ContentHash::of("abc"), 0x44BC2CF5AD770999ULL);
    EXPECT_EQ(ContentHash::of("Nobody inspects the spammish repetition"), 0xFBCEA83C8A378BF1ULL);
    // streamed in pieces: the same digest
    const std::string text = "Nobody inspects the spammish repetition";
    ContentHash hash;
    for (char c : text) hash.update(&c, 1);
    EXPECT_EQ(hash.digest(), 0xFBCEA83C8A378BF1ULL);
}

TEST(ModelSubAssets, GltfGlbAndObj) {
    ModelContents contents;
    ASSERT_TRUE(scanModelBytes(".gltf", "{\"meshes\": [{\"name\": \"Hull\"}, {}, {\"name\": \"Hull\"}], \"animations\": [{\"name\": \"Idle\"}],"
                                        " \"images\": [{\"uri\": \"albedo.png\"}, {\"uri\": \"data:image/png;base64,AAAA\"}],"
                                        " \"buffers\": [{\"uri\": \"ship.bin\"}]}", contents));
    std::vector<std::string> keys;
    for (const ModelSubAsset& sub : contents.subAssets) keys.push_back(sub.key);
    EXPECT_EQ(keys, (std::vector<std::string>{"mesh#0", "mesh#1", "mesh#2", "animation:Idle", "image#0", "image#1"}));
    EXPECT_EQ(contents.uris, (std::vector<std::string>{"ship.bin", "albedo.png"}));

    const std::string json = "{\"meshes\": [{\"name\": \"Body\"}]}";
    std::string glb = "glTF";
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) glb.push_back(static_cast<char>((v >> (i * 8)) & 0xFF)); };
    u32(2);
    u32(static_cast<uint32_t>(20 + json.size()));
    u32(static_cast<uint32_t>(json.size()));
    glb += "JSON" + json;
    ASSERT_TRUE(scanModelBytes(".GLB", glb, contents));
    ASSERT_EQ(contents.subAssets.size(), 1u);
    EXPECT_EQ(contents.subAssets[0].key, "mesh:Body");

    ASSERT_TRUE(scanModelBytes(".obj", "mtllib ship.mtl\no Hull\nusemtl Paint\nf 1 2 3\no Mast\nusemtl Paint\nusemtl Wood\nf 1 2 3\n", contents));
    keys.clear();
    for (const ModelSubAsset& sub : contents.subAssets) keys.push_back(sub.key);
    EXPECT_EQ(keys, (std::vector<std::string>{"mesh:Hull", "mesh:Mast", "material:Paint", "material:Wood"}));
    EXPECT_EQ(contents.uris, (std::vector<std::string>{"ship.mtl"}));
}

TEST(TextReferences, HtmlCssLuaShader) {
    const std::vector<TextReference> html = TextReferences::scanHtml(
        "<html>\n<link rel=\"stylesheet\" href=\"hud.css\">\n<!-- <img src=\"no.png\"> -->\n<img src='a.png?v=2'>\n"
        "<a href=\"https://example.com\">x</a>\n<style>\n.x { background: url(b.png) }\n</style>\n</html>\n");
    ASSERT_EQ(html.size(), 3u);
    EXPECT_EQ(html[0].target, "hud.css");
    EXPECT_EQ(html[0].kind, DepEdgeKind::UIStylesheet);
    EXPECT_EQ(html[0].line, 2u);
    EXPECT_EQ(html[1].target, "a.png");
    EXPECT_EQ(html[1].line, 4u);
    EXPECT_EQ(html[2].target, "b.png");
    EXPECT_EQ(html[2].line, 7u);

    // a video's source and its poster image (S14: the export ships what the HTML UI reads itself)
    const std::vector<TextReference> video = TextReferences::scanHtml(
        "<body>\n<video id=\"v\" src=\"video/clip.webm\" poster=\"video/poster.png\" autoplay></video>\n</body>\n");
    ASSERT_EQ(video.size(), 2u);
    EXPECT_EQ(video[0].target, "video/clip.webm");
    EXPECT_EQ(video[1].target, "video/poster.png");
    EXPECT_EQ(video[1].kind, DepEdgeKind::UIImage);
    EXPECT_EQ(video[1].line, 2u);

    const std::vector<TextReference> css = TextReferences::scanCss("@import url(\"base.css\");\n/* url(x.png) */\nbody{background:url( 'img/bg.png' )}\n");
    ASSERT_EQ(css.size(), 2u);
    EXPECT_EQ(css[0].kind, DepEdgeKind::UIStylesheet);
    EXPECT_EQ(css[1].target, "img/bg.png");
    EXPECT_EQ(css[1].line, 3u);

    const std::vector<TextReference> lua = TextReferences::scanLua("-- require(\"commented\")\nlocal a = require(\"util.helpers\")\nlocal b = require 'game'\nlocal s = \"require('no')\"\n");
    ASSERT_EQ(lua.size(), 2u);
    EXPECT_EQ(lua[0].target, "util.helpers");
    EXPECT_EQ(lua[0].line, 2u);
    EXPECT_EQ(TextReferences::luaModulePath(lua[0].target), "util/helpers.lua");
    EXPECT_EQ(lua[1].target, "game");

    const std::vector<TextReference> shader = TextReferences::scanShader("#version 450\n  #  include \"common.glsl\"\n#include <lib/noise.glsl>\n");
    ASSERT_EQ(shader.size(), 2u);
    EXPECT_EQ(shader[0].target, "common.glsl");
    EXPECT_EQ(shader[1].line, 3u);
}

// #1494: every way a document of the HTML UI names a file
TEST(TextReferences, HtmlAttributesOfEveryForm) {
    const auto targets = [](const std::vector<TextReference>& references) {
        std::vector<std::string> out;
        for (const TextReference& reference : references) out.push_back(reference.target + ":" + std::to_string(reference.line));
        return out;
    };
    using List = std::vector<std::string>;
    EXPECT_EQ(targets(TextReferences::scanHtml("<img src=a.png>\n<img SRC = b.png/>\n<img class=x src=c.png?v=1 alt=\"\">\n")), (List{"a.png:1", "b.png:2", "c.png:3"}));
    EXPECT_EQ(targets(TextReferences::scanHtml("<img alt=\"a > b\" src=\"a.png\">\n<p title='<img src=\"no.png\">'>\n<div data-if=\"n > 2\" style=\"background: url(b.png)\">\n")),
              (List{"a.png:1", "b.png:3"}));
    EXPECT_EQ(targets(TextReferences::scanHtml("<img srcset=\"a.png, b.png 1.5x,\n c.png 2x\" src=\"d.png\">\n<source srcset='wide.png 800w'>\n")),
              (List{"a.png:1", "b.png:1", "c.png:1", "d.png:2", "wide.png:3"}));
    // the strings of an expression, but not the parts of a path it joins
    EXPECT_EQ(targets(TextReferences::scanHtml("<img data-attr-src=\"on ? 'on.png' : 'off.png'\">\n<img data-attr-src=\"'icons/' + name + '.png'\">\n"
                                               "<img data-attr-src=\"item.icon\">\n<img data-attr-src='on ? &quot;c.png&quot; : \"none\"'>\n")),
              (List{"on.png:1", "off.png:1", "c.png:4"}));
    EXPECT_EQ(targets(TextReferences::scanCss(".a { background: image-set(\"a.png\" 1x, url( 'b.png' ) 2x,\n \"c.webp\" type(\"image/webp\") 3x); }\n.b { content: \"d.png\"; background: url(e.png) }\n")),
              (List{"a.png:1", "b.png:1", "c.webp:2", "e.png:3"}));
    // markup a script's string holds, and what looks like a tag in its code
    EXPECT_EQ(targets(TextReferences::scanHtml("<script type=\"text/lua\">\nif i <n then b.innerHTML = '<img src=\"a.png\">' end\nb.innerHTML = \"<img src=\\\"b.png\\\">\"\n</script>\n<img src=\"c.png\">\n")),
              (List{"a.png:2", "b.png:3", "c.png:5"}));
    // a quote nothing closes
    EXPECT_EQ(targets(TextReferences::scanHtml("<img alt=\"x src=a.png>\n<img src=b.png>\n")), (List{"b.png:2"}));
}

TEST(TextReferences, InlineLuaKeepsItsLines) {
    EXPECT_EQ(TextReferences::inlineLua("<p>'a.png'</p>\n<script>\nlet a = 'b.png'\n</script>\n<script type=\"text/lua\" src=\"x.lua\"></script>\n"), "");
    const std::string lua = TextReferences::inlineLua("<p>'a.png'</p>\n<!-- <script type=\"text/lua\">local n = 'no.png'</script> -->\n<script type=\"Text/Lua\">\nlocal t = 'c.png'\n</script>\n");
    EXPECT_EQ(TextReferences::scanStringLiterals(lua, true), (std::vector<std::string>{"c.png"}));
    EXPECT_EQ(std::count(lua.begin(), lua.begin() + static_cast<std::ptrdiff_t>(lua.find("local")), '\n'), 3);
}

// #261: the HTML UI reads "/x" and "asset://x" from the assets directory; "//host" is a URL
TEST(TextReferences, PathsFromTheAssetsRoot) {
    const std::vector<TextReference> html = TextReferences::scanHtml(
        "<link rel=\"stylesheet\" href=\"/ui/theme.css\">\n<img src=\"/Textures/logo.png?v=1\">\n<img src=\"//cdn.example/x.png\">\n"
        "<img src=\"asset://Textures/coin.png\">\n");
    ASSERT_EQ(html.size(), 3u);
    EXPECT_EQ(html[0].target, "/ui/theme.css");
    EXPECT_EQ(html[0].kind, DepEdgeKind::UIStylesheet);
    EXPECT_EQ(html[1].target, "/Textures/logo.png");
    EXPECT_EQ(html[1].kind, DepEdgeKind::UIImage);
    EXPECT_EQ(html[2].target, "asset://Textures/coin.png");
    const std::vector<TextReference> css = TextReferences::scanCss("@import \"/ui/base.css\";\n.a{background:url('/Textures/x.png')}\n.b{background:url(//h/y.png)}\n");
    ASSERT_EQ(css.size(), 2u);
    EXPECT_EQ(css[1].target, "/Textures/x.png");
    EXPECT_TRUE(TextReferences::scanCss(".a{background:url(/)}").empty());
    // a model's URI stays what it was: an absolute path is not the project's
    EXPECT_FALSE(TextReferences::isLocalTarget("/Textures/x.png"));
}

TEST(AssetTypes, TableDecidesTracking) {
    EXPECT_EQ(AssetTypes::find("assets/a.PNG", "assets")->type, AssetType::Texture);
    EXPECT_EQ(AssetTypes::find("Main.scene", "assets")->identity, AssetIdentity::InFile);
    EXPECT_EQ(AssetTypes::find("shaders/x.vert", "assets")->base, AssetPathBase::Project);
    EXPECT_EQ(AssetTypes::find("assets/levels/a.json", "assets")->type, AssetType::Data);
    EXPECT_EQ(AssetTypes::find("tools/a.json", "assets"), nullptr);      // data: in the assets dir only
    EXPECT_EQ(AssetTypes::find("CMakeLists.txt", ""), nullptr);
    EXPECT_EQ(AssetTypes::find("project.yaml", ""), nullptr);
    EXPECT_EQ(AssetTypes::find("assets/a.png.meta", "assets"), nullptr);
    EXPECT_EQ(AssetTypes::find("assets/.a.png.123-0.je-tmp", "assets"), nullptr);
    EXPECT_EQ(AssetTypes::metaPathFor("a/hero.png"), fs::path("a/hero.png.meta"));
    EXPECT_EQ(AssetTypes::assetPathForMeta("a/hero.png.meta"), fs::path("a/hero.png"));
}

// S106 R10, R143: Tile Rules and the maps the tile import reads have a .meta (the GUID a linked
// import follows); the maps' companion files stay untracked dependencies; a .tilerules names its
// tilesets, so the index knows them
TEST(AssetTypes, TileRulesAndMapSourcesHaveSidecars) {
    const AssetTypeInfo* rules = AssetTypes::find("assets/cave.tilerules", "assets");
    ASSERT_NE(rules, nullptr);
    EXPECT_EQ(rules->type, AssetType::TileRules);
    EXPECT_EQ(rules->identity, AssetIdentity::Sidecar);
    EXPECT_EQ(rules->base, AssetPathBase::Assets);
    EXPECT_TRUE(AssetIndex::isReferrerType(AssetType::TileRules, "assets/cave.tilerules"));
    for (const char* path : {"assets/maps/world.ldtk", "assets/maps/level.tmj", "assets/maps/LEVEL.TMX"}) {
        const AssetTypeInfo* map = AssetTypes::find(path, "assets");
        ASSERT_NE(map, nullptr) << path;
        EXPECT_EQ(map->type, AssetType::MapSource) << path;
        EXPECT_EQ(map->identity, AssetIdentity::Sidecar) << path;
    }
    for (const char* path : {"assets/maps/world_0001.ldtkl", "assets/maps/tiles.tsj", "assets/maps/tiles.tsx"})
        EXPECT_EQ(AssetTypes::find(path, "assets"), nullptr) << path;
    EXPECT_EQ(AssetTypes::extensions(AssetType::MapSource), (std::vector<std::string>{".ldtk", ".tmj", ".tmx"}));
}

// BF23 F24: every file the texture cook takes has an identity
TEST(AssetTypes, ExrIsATexture) {
    const AssetTypeInfo* exr = AssetTypes::find("assets/env.exr", "assets");
    ASSERT_NE(exr, nullptr);
    EXPECT_EQ(exr->type, AssetType::Texture);
    EXPECT_EQ(exr->identity, AssetIdentity::Sidecar);
    EXPECT_NE(AssetTypes::find("assets/env.EXR", "assets"), nullptr);
}

// S94 F50: TIFF and PSB are texture sources (the cook decodes them in the editor)
TEST(AssetTypes, TiffAndPsbAreTextures) {
    for (const char* path : {"assets/photo.tif", "assets/photo.TIFF", "assets/art.psb"}) {
        const AssetTypeInfo* info = AssetTypes::find(path, "assets");
        ASSERT_NE(info, nullptr) << path;
        EXPECT_EQ(info->type, AssetType::Texture) << path;
        EXPECT_EQ(info->identity, AssetIdentity::Sidecar) << path;
    }
}

// ==================================================================== AssetDatabase

// BF23 F24: an .exr of an existing project, one its database did not track, gains its sidecar on
// the next scan and answers to the path old references hold
TEST(AssetDatabase, ExistingExrGainsASidecar) {
    AssetTestDir dir;
    assetIdentityWrite(dir.path / "assets/a.png", "png content");
    {
        AssetDatabase database;
        database.open(dir.path, "assets");
        database.waitForBackgroundWork();
    }
    assetIdentityWrite(dir.path / "assets/env.exr", "exr content");
    AssetDatabase database;
    database.open(dir.path, "assets");
    database.waitForBackgroundWork();
    const Guid guid = database.getAssetGuid("assets/env.exr");
    EXPECT_FALSE(guid.isNull());
    EXPECT_TRUE(fs::exists(dir.path / "assets/env.exr.meta"));
    const AssetDatabase::Resolution reference = database.lookupPath("assets/env.exr");
    EXPECT_TRUE(reference.found()) << "a reference by path resolves";
    EXPECT_EQ(reference.guid, guid);
}

// AC1: two machines upgrading the same commit write the same identities
TEST(AssetIdentity, UpgradeIsDeterministic) {
    AssetTestDir first, second;
    const fs::path a = assetIdentityCopyFixture("legacy_paths_project", first.path / "project");
    const fs::path b = assetIdentityCopyFixture("legacy_paths_project", second.path / "project");
    AssetDatabase dbA, dbB;
    dbA.open(a, "assets");
    dbB.open(b, "assets");

    size_t tracked = 0;
    std::set<Guid> guids;
    for (const auto& entry : fs::recursive_directory_iterator(repoFixture("legacy_paths_project"))) {
        if (!entry.is_regular_file()) continue;
        const std::string relative = entry.path().lexically_relative(repoFixture("legacy_paths_project")).generic_string();
        const AssetTypeInfo* info = AssetTypes::find(relative, "assets");
        if (!info) continue;
        tracked++;
        const Guid guid = dbA.getAssetGuid(relative);
        ASSERT_FALSE(guid.isNull()) << relative;
        EXPECT_TRUE(guids.insert(guid).second) << relative << " shares its GUID";
        EXPECT_EQ(guid.str(), AssetDatabase::legacyGuid(relative)) << relative;
        if (info->identity == AssetIdentity::Sidecar) {
            const std::string metaA = assetIdentityRead(a / AssetTypes::metaPathFor(relative));
            EXPECT_FALSE(metaA.empty()) << relative;
            EXPECT_EQ(metaA, assetIdentityRead(b / AssetTypes::metaPathFor(relative))) << relative;
            EXPECT_EQ(metaA.find('\r'), std::string::npos);
        } else {
            // the file is the original with its guid line inserted, nothing else
            std::string upgraded = assetIdentityRead(a / relative);
            const std::string line = "guid: " + guid.str() + "\n";
            const size_t at = upgraded.find(line);
            ASSERT_NE(at, std::string::npos) << relative;
            upgraded.erase(at, line.size());
            EXPECT_EQ(upgraded, assetIdentityRead(repoFixture("legacy_paths_project") / relative)) << relative;
        }
    }
    EXPECT_EQ(dbA.assetCount(), tracked);
    // the model's sub-assets: derived from its GUID and their keys
    const std::map<std::string, Guid> subs = subAssetGuids(dbA, "assets/models/ship.gltf");
    ASSERT_EQ(subs.count("mesh:Hull"), 1u);
    EXPECT_EQ(subs.at("mesh:Hull"), Guid::derive(dbA.getAssetGuid("assets/models/ship.gltf"), "mesh:Hull"));
    EXPECT_EQ(subs.count("mesh#2"), 1u);
}

TEST(AssetDatabase, OpeningAgainChangesNothing) {
    AssetTestDir dir;
    const fs::path project = assetIdentityCopyFixture("legacy_paths_project", dir.path / "project");
    {
        AssetDatabase database;
        database.open(project, "assets");
    }
    const fs::file_time_type metaTime = fs::last_write_time(project / "assets/textures/brick.png.meta");
    const fs::file_time_type sceneTime = fs::last_write_time(project / "Main.scene");
    AssetDatabase database;
    database.open(project, "assets");
    EXPECT_TRUE(database.refresh().empty());
    // compared as clock ticks: gtest prints a time point with C++20 chrono formatting, which
    // libc++ makes unavailable below macOS 13.3, the editor's deployment target being 12.0
    EXPECT_EQ(fs::last_write_time(project / "assets/textures/brick.png.meta").time_since_epoch().count(), metaTime.time_since_epoch().count());
    EXPECT_EQ(fs::last_write_time(project / "Main.scene").time_since_epoch().count(), sceneTime.time_since_epoch().count());
}

// AC3: a file moved without its meta adopts it
TEST(AssetDatabase, ExternalMoveWithoutMeta) {
    AssetTestDir dir;
    assetIdentityWrite(dir.path / "assets/a.png", "png a content");
    assetIdentityWrite(dir.path / "assets/other.png", "other");
    AssetDatabase database;
    database.open(dir.path, "assets");
    database.waitForBackgroundWork();
    const Guid guid = database.getAssetGuid("assets/a.png");
    ASSERT_FALSE(guid.isNull());

    fs::create_directories(dir.path / "assets/moved");
    fs::rename(dir.path / "assets/a.png", dir.path / "assets/moved/renamed.png");   // the meta stays behind
    const std::vector<AssetDatabase::Change> changes = database.refresh();
    ASSERT_EQ(changes.size(), 1u);
    EXPECT_EQ(changes[0].type, AssetDatabase::Change::Type::Moved);
    EXPECT_EQ(changes[0].path.generic_string(), "assets/moved/renamed.png");
    EXPECT_EQ(database.getAssetGuid("assets/moved/renamed.png"), guid);
    EXPECT_TRUE(fs::exists(dir.path / "assets/moved/renamed.png.meta"));
    EXPECT_FALSE(fs::exists(dir.path / "assets/a.png.meta"));
    EXPECT_TRUE(database.getOrphanMetas().empty());
}

// AC3 variant: no hash, two candidates with the orphan's name and size: the orphan stays
TEST(AssetDatabase, ExternalMoveWithoutMetaAmbiguousKeepsOrphan) {
    AssetTestDir dir;
    assetIdentityWrite(dir.path / "assets/a.png", "same size");
    AssetDatabase database;
    database.setBackgroundHashing(false);
    database.open(dir.path, "assets");
    const Guid guid = database.getAssetGuid("assets/a.png");

    fs::create_directories(dir.path / "assets/x");
    fs::create_directories(dir.path / "assets/y");
    fs::rename(dir.path / "assets/a.png", dir.path / "assets/x/a.png");
    assetIdentityWrite(dir.path / "assets/y/a.png", "same size");
    database.refresh();
    const std::vector<AssetDatabase::OrphanMeta> orphans = database.getOrphanMetas();
    ASSERT_EQ(orphans.size(), 1u);
    EXPECT_EQ(orphans[0].metaPath, "assets/a.png.meta");
    EXPECT_EQ(orphans[0].guid, guid);
    EXPECT_NE(database.getAssetGuid("assets/x/a.png"), guid);
    EXPECT_NE(database.getAssetGuid("assets/y/a.png"), guid);

    // one candidate by name and size: adopted without a hash
    AssetTestDir single;
    assetIdentityWrite(single.path / "assets/b.png", "bbb");
    AssetDatabase other;
    other.setBackgroundHashing(false);
    other.open(single.path, "assets");
    const Guid b = other.getAssetGuid("assets/b.png");
    fs::create_directories(single.path / "assets/z");
    fs::rename(single.path / "assets/b.png", single.path / "assets/z/b.png");
    other.refresh();
    EXPECT_EQ(other.getAssetGuid("assets/z/b.png"), b);
}

// AC4: a directory moved outside the editor with its metas
TEST(AssetDatabase, ExternalDirectoryMove) {
    AssetTestDir dir;
    for (int i = 0; i < 50; i++) {
        assetIdentityWrite(dir.path / "assets/pack" / ("tex" + std::to_string(i) + ".png"), "texture " + std::to_string(i));
    }
    AssetDatabase database;
    database.open(dir.path, "assets");
    std::map<std::string, Guid> before;
    for (int i = 0; i < 50; i++) {
        before["tex" + std::to_string(i) + ".png"] = database.getAssetGuid("assets/pack/tex" + std::to_string(i) + ".png");
    }
    // the content hashes read the files in the background: Windows refuses to rename a folder
    // holding an open file ("Access is denied")
    database.waitForBackgroundWork();
    fs::create_directories(dir.path / "assets/moved");
    fs::rename(dir.path / "assets/pack", dir.path / "assets/moved/pack");
    const std::vector<AssetDatabase::Change> changes = database.refresh();
    ASSERT_EQ(changes.size(), 50u);
    for (const AssetDatabase::Change& change : changes) {
        EXPECT_EQ(change.type, AssetDatabase::Change::Type::Moved);
        EXPECT_EQ(Guid::parse(change.guid), before.at(change.path.filename().string()));
    }
}

// #704: an identity write never replaces a meta another program wrote at the same moment. The
// other program's write is put between the database's read and its publish (the atomic write's
// pre-publish hook): no sleeps
namespace {

    const char* const kOutsideGuid = "5d3c2b1a09f84e7d8c6b5a4f3e2d1c0b";

    std::string outsideMeta(const char* guid) {
        return std::string("metaVersion: 1\nguid: ") + guid +
               "\nimport:\n  textureImporter: {version: 1, compression: astc}\n  maxSize: 512\nlabels: [hand-made]\n";
    }

    // writes `text` at `meta` once, right before the database publishes it
    struct OutsideWriteAtPublish {
        OutsideWriteAtPublish(fs::path meta, std::string text) {
            auto done = std::make_shared<bool>(false);
            io::setPrePublishListener([meta = std::move(meta), text = std::move(text), done](const fs::path& target) {
                if (*done || target.filename() != meta.filename()) return;
                *done = true;
                assetIdentityWrite(meta, text);
            });
        }
        ~OutsideWriteAtPublish() { io::setPrePublishListener(nullptr); }
    };

}

// Route 1: a new file with no meta yet; the other program's meta lands while the database
// creates one. Its GUID and settings win, and the database takes its GUID
TEST(AssetDatabase, AMetaWrittenWhileOneIsCreatedWins) {
    AssetTestDir dir;
    fs::create_directories(dir.path / "assets");
    AssetDatabase database;
    database.setBackgroundHashing(false);
    database.open(dir.path, "assets");
    assetIdentityWrite(dir.path / "assets/sound.png", "png bytes");
    const fs::path meta = dir.path / "assets/sound.png.meta";
    {
        OutsideWriteAtPublish outside(meta, outsideMeta(kOutsideGuid));
        database.refresh();
    }
    EXPECT_EQ(assetIdentityRead(meta), outsideMeta(kOutsideGuid)) << "the other program's meta, byte for byte";
    EXPECT_EQ(database.getAssetGuid("assets/sound.png").str(), kOutsideGuid);
    // and it stays so
    database.refresh();
    EXPECT_EQ(database.getAssetGuid("assets/sound.png").str(), kOutsideGuid);
    EXPECT_EQ(assetIdentityRead(meta), outsideMeta(kOutsideGuid));
}

// Route 1 with a GUID another asset has: the duplicate rule (the copy gets a new GUID), the other
// program's settings kept
TEST(AssetDatabase, AMetaWrittenWhileOneIsCreatedWithAUsedGuidIsACopy) {
    AssetTestDir dir;
    assetIdentityWrite(dir.path / "assets/first.png", "first");
    AssetDatabase database;
    database.setBackgroundHashing(false);
    database.open(dir.path, "assets");
    const Guid first = database.getAssetGuid("assets/first.png");
    ASSERT_FALSE(first.isNull());
    assetIdentityWrite(dir.path / "assets/second.png", "second");
    const fs::path meta = dir.path / "assets/second.png.meta";
    {
        OutsideWriteAtPublish outside(meta, outsideMeta(first.str().c_str()));
        database.refresh();
    }
    const Guid second = database.getAssetGuid("assets/second.png");
    EXPECT_FALSE(second.isNull());
    EXPECT_NE(second, first);
    EXPECT_EQ(database.getAssetGuid("assets/first.png"), first);
    AssetMeta written;
    ASSERT_TRUE(AssetMeta::parse(assetIdentityRead(meta), written));
    EXPECT_EQ(written.guid, second);
    EXPECT_EQ(written.getSection("labels"), "[hand-made]\n") << "its settings kept";
}

// Route 2: an existing meta changed by another program while the database rewrites it (a former
// GUID added): the database reads it again and puts its identity into it, the settings kept
TEST(AssetDatabase, AMetaChangedWhileItIsRewrittenKeepsItsSettings) {
    AssetTestDir dir;
    assetIdentityWrite(dir.path / "assets/tile.png", "tile");
    AssetDatabase database;
    database.setBackgroundHashing(false);
    database.open(dir.path, "assets");
    const Guid guid = database.getAssetGuid("assets/tile.png");
    const fs::path meta = dir.path / "assets/tile.png.meta";
    // the same asset, settings set by hand meanwhile
    OutsideWriteAtPublish outside(meta, outsideMeta(guid.str().c_str()));
    ASSERT_TRUE(database.addFormerGuid("assets/tile.png", Guid::parse("9c1d0f3e5b7a42c8a1e06d2f4b8c7a19")));
    AssetMeta written;
    ASSERT_TRUE(AssetMeta::parse(assetIdentityRead(meta), written));
    EXPECT_EQ(written.guid, guid);
    EXPECT_EQ(written.formerGuids.size(), 1u) << "the database's change";
    EXPECT_EQ(written.getSection("labels"), "[hand-made]\n") << "and the other program's";
    EXPECT_NE(written.getSection("import").find("maxSize: 512"), std::string::npos);
}

// Route 2: a meta caught mid-write (a non-atomic writer truncated it, then writes it) is not given
// a new identity: the walk after the writer has finished reads it whole
TEST(AssetDatabase, AMetaBeingWrittenIsReadWhenItIsWhole) {
    AssetTestDir dir;
    assetIdentityWrite(dir.path / "assets/tile.png", "tile");
    AssetDatabase database;
    database.setBackgroundHashing(false);
    database.open(dir.path, "assets");
    const Guid guid = database.getAssetGuid("assets/tile.png");
    const fs::path meta = dir.path / "assets/tile.png.meta";
    const std::string whole = outsideMeta(guid.str().c_str());
    // half of it, just written
    assetIdentityWrite(meta, whole.substr(0, 20));
    database.refresh();
    EXPECT_EQ(assetIdentityRead(meta), whole.substr(0, 20)) << "not replaced while being written";
    // the writer finishes
    assetIdentityWrite(meta, whole);
    touchLater(meta);
    database.refresh();
    EXPECT_EQ(database.getAssetGuid("assets/tile.png"), guid);
    EXPECT_EQ(assetIdentityRead(meta), whole);
}

// ---- a meta that is there and can't be read: left as it is

namespace {

    const char* const kHeroGuid = "0123456789abcdef0123456789abcdef";

    // as git leaves a file both sides changed
    std::string conflict(const std::string& before, const std::string& ours, const std::string& theirs) {
        return before + "<<<<<<< HEAD\n" + ours + "=======\n" + theirs + ">>>>>>> theirs\n";
    }
    std::string heroMeta(const std::string& size) {
        return std::string("metaVersion: 1\nguid: ") + kHeroGuid + "\nimport:\n  textureImporter: {version: 1, maxSize: " + size + "}\nlabels: [hero]\n";
    }
    const std::string& conflictedImport() {
        static const std::string text = conflict(std::string("metaVersion: 1\nguid: ") + kHeroGuid + "\nimport:\n",
                                                 "  textureImporter: {version: 1, maxSize: 64}\n", "  textureImporter: {version: 1, maxSize: 512}\n");
        return text;
    }

    // written long ago: no program is in the middle of it
    void writeOldMeta(const fs::path& meta, const std::string& text, int secondsAgo = 30) {
        assetIdentityWrite(meta, text);
        fs::last_write_time(meta, fs::file_time_type::clock::now() - std::chrono::seconds(secondsAgo));
    }

    std::vector<std::string> metaErrors(uint64_t since) {
        std::vector<std::string> lines;
        for (const jasperengine::editor::LogEntry& entry : Out::getLogsSince(since)) {
            if (entry.message.find(".meta") != std::string::npos && entry.message.find("can't be read") != std::string::npos) lines.push_back(entry.message);
        }
        return lines;
    }
    size_t logsWith(uint64_t since, const std::string& text) {
        size_t count = 0;
        for (const jasperengine::editor::LogEntry& entry : Out::getLogsSince(since)) count += entry.message.find(text) != std::string::npos;
        return count;
    }
    uint64_t lastLog() {
        const std::vector<jasperengine::editor::LogEntry> entries = Out::getLogsSince(0);
        return entries.empty() ? 0 : entries.back().id;
    }

    class UnreadableMeta : public ::testing::Test {
    protected:
        AssetTestDir dir;
        AssetDatabase database;
        const std::string hero = "assets/hero.png";
        fs::path meta;
        uint64_t since = 0;

        void SetUp() override {
            if (!Out::memorySinkId()) Out::startLogging();   // what metaErrors reads: no test before this one may have
            database.setBackgroundHashing(false);
            meta = dir.path / (hero + ".meta");
            assetIdentityWrite(dir.path / hero, "hero");
            since = lastLog();
        }
        void open() { database.open(dir.path, "assets"); }
        Guid guid(const std::string& path) { return database.getAssetGuid(path); }
    };

}

TEST(AssetMeta, DamageTellsWhatIsLeftAlone) {
    EXPECT_EQ(AssetMeta::damageOf(heroMeta("64")), "");
    EXPECT_EQ(AssetMeta::damageOf("import:\n  spriteSheet: {mode: multiple}\n"), "") << "settings written before the GUID";
    for (const char* blank : {"", " \n\t\r\n", "\xEF\xBB\xBF"}) EXPECT_EQ(AssetMeta::damageOf(blank), "") << "nothing to lose";
    EXPECT_EQ(AssetMeta::damageOf("\xEF\xBB\xBF \n\t\nlabels: [hero]\n"), "") << "blank lines before the first key";
    EXPECT_EQ(AssetMeta::damageOf(conflictedImport()), "an unresolved merge conflict");
    EXPECT_NE(AssetMeta::damageOf("metaVersion: 1\nguid: nope\n"), "");
    const std::string parts = std::string("subAssets:\n  - {key: \"mesh:Hull\", guid: ") + kOutsideGuid + ", name: Hull}\n";
    EXPECT_EQ(AssetMeta::damageOf(parts), "") << "its sub-assets' GUIDs are not its own";
    EXPECT_NE(AssetMeta::damageOf("guid: nope\n" + parts), "");
    EXPECT_NE(AssetMeta::damageOf("import: [1, 2\n"), "");
    EXPECT_EQ(AssetMeta::guidsNamedIn(conflictedImport()), std::vector<Guid>{Guid::parse(kHeroGuid)});
    EXPECT_EQ(AssetMeta::guidsNamedIn(conflict("", std::string("guid: ") + kHeroGuid + "\n", std::string("guid: ") + kOutsideGuid + "\n")).size(), 2u);
    EXPECT_TRUE(AssetMeta::guidsNamedIn("  guid: 0123456789abcdef0123456789abcdef\nguid: nope\n").empty());
}

// A merge conflict in the settings: the GUID beside it is the asset's. Nothing is written, in this session, at its
// end and in the next, and one Console line names the file
TEST_F(UnreadableMeta, AConflictInTheSettingsKeepsTheGuidAndTheFile) {
    writeOldMeta(meta, conflictedImport());
    open();
    EXPECT_EQ(guid(hero).str(), kHeroGuid);
    EXPECT_EQ(database.resolve(Guid::parse(kHeroGuid), "", AssetType::Texture, false).path, hero);
    database.refresh();
    touchLater(dir.path / hero);
    database.refresh();
    std::string error;
    EXPECT_FALSE(database.addFormerGuid(hero, Guid::parse(kOutsideGuid), &error));
    EXPECT_NE(error.find("merge conflict"), std::string::npos) << error;
    database.close();
    open();
    EXPECT_EQ(guid(hero).str(), kHeroGuid);
    EXPECT_EQ(assetIdentityRead(meta), conflictedImport()) << "written over";
    ASSERT_EQ(database.getUnreadableMetas().size(), 1u);
    EXPECT_TRUE(database.getUnreadableMetas()[0].identified);
    const std::vector<std::string> lines = metaErrors(since);
    ASSERT_EQ(lines.size(), 2u) << "once per session";
    EXPECT_NE(lines[0].find(hero + ".meta can't be read (an unresolved merge conflict)"), std::string::npos) << lines[0];

    writeOldMeta(meta, heroMeta("512"), 20);
    database.refresh();
    EXPECT_TRUE(database.getUnreadableMetas().empty());
    EXPECT_EQ(guid(hero).str(), kHeroGuid);
    EXPECT_EQ(assetIdentityRead(meta), heroMeta("512"));
}

// Nothing tells the GUID (a first open): no asset until the meta reads, never one with a GUID made up meanwhile
TEST_F(UnreadableMeta, WithoutAGuidItIsNoAssetUntilItReads) {
    const std::string bad = "metaVersion: 1\nguid: [cut\n";
    writeOldMeta(meta, bad);
    open();
    EXPECT_TRUE(guid(hero).isNull());
    EXPECT_FALSE(database.lookupPath(hero).found());
    EXPECT_TRUE(database.refresh().empty());
    EXPECT_TRUE(database.importAssets(dir.path / hero).empty());
    database.registerAsset(hero, kOutsideGuid);
    EXPECT_TRUE(guid(hero).isNull()) << "a GUID no file holds";
    EXPECT_EQ(assetIdentityRead(meta), bad);
    EXPECT_EQ(metaErrors(since).size(), 1u);

    writeOldMeta(meta, heroMeta("64"), 20);
    const std::vector<AssetDatabase::Change> changes = database.refresh();
    ASSERT_EQ(changes.size(), 1u);
    EXPECT_EQ(changes[0].type, AssetDatabase::Change::Type::Added);
    EXPECT_EQ(guid(hero).str(), kHeroGuid);
    EXPECT_TRUE(database.getUnreadableMetas().empty());
}

TEST_F(UnreadableMeta, DeletingItStartsFresh) {
    writeOldMeta(meta, "guid: [cut\n");
    open();
    ASSERT_TRUE(guid(hero).isNull());
    fs::remove(meta);
    database.refresh();
    EXPECT_FALSE(guid(hero).isNull());
    AssetMeta written;
    ASSERT_TRUE(AssetMeta::parse(assetIdentityRead(meta), written));
    EXPECT_EQ(written.guid, guid(hero));
    EXPECT_TRUE(database.getUnreadableMetas().empty());
}

// What the session, or the cache of the last one, knows of the asset stays: its GUID, former GUIDs and the sub-asset
// GUIDs its keys do not give
TEST_F(UnreadableMeta, TheKnownIdentityStays) {
    const std::string ship = "assets/ship.gltf", shipMeta = ship + ".meta", hull = "fedcba9876543210fedcba9876543210";
    assetIdentityWrite(dir.path / ship, assetIdentityGltf({"Hull"}));
    writeOldMeta(dir.path / shipMeta, std::string("metaVersion: 1\nguid: ") + kHeroGuid + "\nformerGuids: [" + kOutsideGuid +
                 "]\nsubAssets:\n  - {key: \"material:Paint\", guid: aaaa0000000011112222333344445555, name: Paint}\n  - {key: \"mesh:Hull\", guid: " + hull + ", name: Hull}\n");
    open();
    const auto subAssets = subAssetGuids(database, ship);
    ASSERT_EQ(subAssets.at("mesh:Hull").str(), hull);
    const std::string bad = "metaVersion: 1\nsubAssets: [cut\n";
    writeOldMeta(dir.path / shipMeta, bad, 20);
    for (const bool nextSession : {false, true}) {
        if (nextSession) {
            database.close();
            open();
        } else {
            database.refresh();
        }
        EXPECT_EQ(guid(ship).str(), kHeroGuid) << nextSession;
        EXPECT_EQ(database.resolve(Guid::parse(kOutsideGuid), "", AssetType::Model, false).path, ship) << nextSession;
        EXPECT_EQ(subAssetGuids(database, ship), subAssets) << nextSession;
        EXPECT_EQ(assetIdentityRead(dir.path / shipMeta), bad) << nextSession;
    }
}

// Two GUIDs on the line itself: the one this project used, if it is one of them
TEST_F(UnreadableMeta, AConflictOnTheGuidKeepsTheOneInUse) {
    writeOldMeta(meta, heroMeta("64"));
    open();
    const std::string both = conflict("metaVersion: 1\n", std::string("guid: ") + kOutsideGuid + "\n", std::string("guid: ") + kHeroGuid + "\n");
    writeOldMeta(meta, both, 20);
    database.refresh();
    EXPECT_EQ(guid(hero).str(), kHeroGuid);
    EXPECT_EQ(assetIdentityRead(meta), both);
    writeOldMeta(meta, conflict("metaVersion: 1\n", std::string("guid: ") + kOutsideGuid + "\n", "guid: aaaa0000000011112222333344445555\n"), 10);
    database.refresh();
    EXPECT_TRUE(guid(hero).isNull());
}

// A copy comes with its original's GUID, and its own can't be written into that meta
TEST_F(UnreadableMeta, ACopyHasNoGuidAndTheOriginalKeepsItsOwn) {
    writeOldMeta(meta, conflictedImport());
    open();
    const std::string copy = "assets/copy.png", other = "assets/other.png";
    assetIdentityWrite(dir.path / copy, "hero");
    writeOldMeta(dir.path / (copy + ".meta"), conflictedImport());
    database.refresh();
    assetIdentityWrite(dir.path / other, "hero");
    writeOldMeta(dir.path / (other + ".meta"), conflictedImport());
    database.importAssets(dir.path / other, true);
    for (const std::string& path : {copy, other}) {
        EXPECT_TRUE(guid(path).isNull()) << path;
        EXPECT_EQ(assetIdentityRead(dir.path / (path + ".meta")), conflictedImport()) << path;
    }
    EXPECT_EQ(guid(hero).str(), kHeroGuid);
}

// Empty (a crash, a full disk), or settings that lost their guid line: what the session or the cache of the last one
// knows goes back into the file, also when the asset itself changed since, and the Console says it once
TEST_F(UnreadableMeta, OneWithoutAGuidGetsTheKnownOneBack) {
    const std::string ship = "assets/ship.gltf", shipMeta = ship + ".meta", hull = "fedcba9876543210fedcba9876543210";
    const std::string identity = std::string("guid: ") + kHeroGuid + "\nformerGuids: [" + kOutsideGuid + "]\n";
    const std::string rest = "subAssets:\n  - {key: \"mesh:Hull\", guid: " + hull + ", name: Hull}\n";
    struct Case { std::string text; const char* said; };
    for (const Case& lost : {Case{"", "was empty"}, Case{" \n\t\r\n", "was empty"}, Case{"metaVersion: 1\nlabels: [hero]\n", "had lost its guid line"},
                             Case{"metaVersion: 1\n" + rest + "labels: [hero]\n", "had lost its guid line"}}) {
        for (const bool nextSession : {false, true}) {
            SCOPED_TRACE(std::string(lost.said) + (nextSession ? ", next session" : ", this session"));
            assetIdentityWrite(dir.path / ship, assetIdentityGltf({"Hull"}));
            writeOldMeta(dir.path / shipMeta, "metaVersion: 1\n" + identity + rest);
            open();
            const auto subAssets = subAssetGuids(database, ship);
            ASSERT_EQ(subAssets.at("mesh:Hull").str(), hull);
            if (nextSession) database.close();
            const uint64_t before = lastLog();
            assetIdentityWrite(dir.path / ship, assetIdentityGltf({"Hull"}) + "\n");
            touchLater(dir.path / ship);
            writeOldMeta(dir.path / shipMeta, lost.text, 20);
            if (nextSession) open();
            database.refresh();
            database.refresh();
            EXPECT_EQ(guid(ship).str(), kHeroGuid);
            EXPECT_EQ(database.resolve(Guid::parse(kOutsideGuid), "", AssetType::Model, false).path, ship);
            EXPECT_EQ(subAssetGuids(database, ship), subAssets);
            AssetMeta written;
            ASSERT_TRUE(AssetMeta::parse(assetIdentityRead(dir.path / shipMeta), written));
            EXPECT_EQ(written.guid.str(), kHeroGuid);
            EXPECT_EQ(written.formerGuids, std::vector<Guid>{Guid::parse(kOutsideGuid)});
            EXPECT_EQ(written.subAssets.size(), subAssets.size());
            EXPECT_EQ(assetIdentityRead(dir.path / shipMeta).find("labels: [hero]") != std::string::npos, lost.text.find("labels") != std::string::npos);
            EXPECT_EQ(logsWith(before, shipMeta + " " + lost.said), 1u);
            database.close();
        }
    }
}

// With nothing known, sub-assets tell that it had a GUID: a new one would break every reference to them for good
TEST_F(UnreadableMeta, OneWithSubAssetsThatLostItsGuidGetsNoNewOne) {
    const std::string ship = "assets/ship.gltf", shipMeta = ship + ".meta";
    const std::string text = std::string("metaVersion: 1\nsubAssets:\n  - {key: \"mesh:Hull\", guid: ") + kOutsideGuid + ", name: Hull}\n";
    assetIdentityWrite(dir.path / ship, assetIdentityGltf({"Hull"}));
    writeOldMeta(dir.path / shipMeta, text);
    open();
    database.refresh();
    EXPECT_TRUE(guid(ship).isNull());
    EXPECT_EQ(assetIdentityRead(dir.path / shipMeta), text);
    const std::vector<std::string> lines = metaErrors(since);
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_NE(lines[0].find("lost its guid line"), std::string::npos) << lines[0];
}

// With nothing known it gets a new one, and that is said too; a file that says the GUID goes before one only the cache
// gives it to
TEST_F(UnreadableMeta, AnEmptyOneTakesNoGuidAnotherFileHolds) {
    writeOldMeta(meta, "");
    open();
    const Guid made = guid(hero);
    EXPECT_FALSE(made.isNull());
    EXPECT_EQ(logsWith(since, "nothing tells the GUID its asset had"), 1u);
    // moved with its meta while the editor was closed, another file put in its place
    const std::string tree = "assets/tree.png";
    assetIdentityWrite(dir.path / tree, "tree");
    writeOldMeta(dir.path / (tree + ".meta"), heroMeta("64"));
    database.refresh();
    ASSERT_EQ(guid(tree).str(), kHeroGuid);
    database.close();
    const auto replaceWith = [&](const std::string& file, const std::string& moved, const std::string& left) {
        fs::rename(dir.path / file, dir.path / moved);
        fs::rename(dir.path / (file + ".meta"), dir.path / (moved + ".meta"));
        assetIdentityWrite(dir.path / file, "another");
        writeOldMeta(dir.path / (file + ".meta"), left);
    };
    replaceWith(hero, "assets/moved hero.png", "");
    replaceWith(tree, "assets/moved tree.png", "metaVersion: 1\nlabels: [cut\n");
    open();
    EXPECT_EQ(guid("assets/moved hero.png"), made);
    EXPECT_EQ(guid("assets/moved tree.png").str(), kHeroGuid);
    EXPECT_FALSE(guid(hero).isNull());
    EXPECT_NE(guid(hero), made);
    EXPECT_TRUE(guid(tree).isNull());
}

// A whole folder (its permissions, a bad merge): one line with the count and the first names, and an open that takes no
// longer than it would
TEST_F(UnreadableMeta, ManyAreNamedOnOneLine) {
    constexpr int TILES = 500;
    const auto tile = [](int i) { return "assets/tile" + std::to_string(100 + i) + ".png"; };
    const auto timedOpen = [&]() {
        fs::remove_all(dir.path / ".jasperengine");
        const auto start = std::chrono::steady_clock::now();
        open();
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    };
    for (int i = 0; i < TILES; i++) {
        assetIdentityWrite(dir.path / tile(i), "tile" + std::to_string(i));
        writeOldMeta(dir.path / (tile(i) + ".meta"), "metaVersion: 1\nguid: " + Guid::derive(Guid::parse(kHeroGuid), tile(i)).str() + "\n");
    }
    const double readable = timedOpen();
    database.close();
    for (int i = 0; i < TILES; i++) writeOldMeta(dir.path / (tile(i) + ".meta"), "guid: [cut\n");
    const double damaged = timedOpen();
    std::cout << "open with " << TILES << " assets: " << readable << " ms, with every .meta damaged: " << damaged << " ms\n";
    RecordProperty("open_readable_ms", std::to_string(readable));
    RecordProperty("open_damaged_ms", std::to_string(damaged));
    database.refresh();
    const std::vector<std::string> lines = metaErrors(since);
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_NE(lines[0].find("500 .meta files"), std::string::npos) << lines[0];
    EXPECT_NE(lines[0].find("assets/tile100.png.meta, assets/tile101.png.meta, assets/tile102.png.meta and 497 more"), std::string::npos) << lines[0];
}

#if !defined(_WIN32)
// The permission given back changes neither its time nor its size
TEST_F(UnreadableMeta, OneThatCannotBeOpenedIsTakenWhenItOpens) {
    if (::geteuid() == 0) GTEST_SKIP() << "root reads every file";
    writeOldMeta(meta, heroMeta("64"));
    fs::permissions(meta, fs::perms::none);
    open();
    EXPECT_TRUE(guid(hero).isNull());
    EXPECT_EQ(metaErrors(since).size(), 1u);
    fs::permissions(meta, fs::perms::owner_read | fs::perms::owner_write);
    database.refresh();
    EXPECT_EQ(guid(hero).str(), kHeroGuid);
    // and taken away again, in the session and before the next: the identity known stays, and it is said
    fs::permissions(meta, fs::perms::none);
    database.refresh();
    EXPECT_EQ(guid(hero).str(), kHeroGuid);
    EXPECT_EQ(database.getUnreadableMetas().size(), 1u);
    database.close();
    open();
    EXPECT_EQ(guid(hero).str(), kHeroGuid);
    EXPECT_EQ(metaErrors(since).size(), 3u);
    fs::permissions(meta, fs::perms::owner_read | fs::perms::owner_write);
    EXPECT_EQ(assetIdentityRead(meta), heroMeta("64"));
}
#endif

// A scene file caught mid-write (a non-atomic writer, as git checkout or a script's write_bytes,
// truncated it and writes it next) is not given its GUID back now: that write would be published
// over the rest of the writer's, leaving a file of one GUID line (test_save_completeness on CI)
TEST(AssetDatabase, AnInFileAssetBeingWrittenIsReadWhenItIsWhole) {
    AssetTestDir dir;
    assetIdentityWrite(dir.path / "level.scene", "id: 1\nname: Level\nentities: []\n");
    AssetDatabase database;
    database.setBackgroundHashing(false);
    database.open(dir.path, "assets");
    const Guid guid = database.getAssetGuid("level.scene");
    ASSERT_FALSE(guid.isNull());
    const fs::path scene = dir.path / "level.scene";
    const std::string whole = assetIdentityRead(scene);
    ASSERT_NE(whole.find("guid: " + guid.str()), std::string::npos);
    // truncated, just now
    assetIdentityWrite(scene, "");
    touchLater(scene);
    database.refresh();
    EXPECT_EQ(assetIdentityRead(scene), "") << "not written while being written";
    EXPECT_EQ(database.getAssetGuid("level.scene"), guid) << "still the same asset";
    // the writer finishes
    assetIdentityWrite(scene, whole);
    touchLater(scene);
    database.refresh();
    EXPECT_EQ(database.getAssetGuid("level.scene"), guid);
    EXPECT_EQ(assetIdentityRead(scene), whole);
}

// The same writer's whole write: truncated, then the rest arrives. The file ends byte-identical to
// what the writer wrote (the GUID line it carries, nothing published over it in between)
TEST(AssetDatabase, AnInFileAssetTruncatedThenRewrittenKeepsTheWritersBytes) {
    AssetTestDir dir;
    assetIdentityWrite(dir.path / "level.scene", "id: 1\nname: Level\nentities: []\n");
    AssetDatabase database;
    database.setBackgroundHashing(false);
    database.open(dir.path, "assets");
    const Guid guid = database.getAssetGuid("level.scene");
    ASSERT_FALSE(guid.isNull());
    const fs::path scene = dir.path / "level.scene";
    const std::string written = "guid: " + guid.str() + "\nid: 1\nname: Level\nentities:\n  - id: 7\n    name: Kid\n";
    assetIdentityWrite(scene, "");
    touchLater(scene);
    database.refresh();
    assetIdentityWrite(scene, written);
    touchLater(scene);
    database.refresh();
    database.refresh();
    EXPECT_EQ(assetIdentityRead(scene), written) << "byte for byte what the writer wrote";
    EXPECT_EQ(database.getAssetGuid("level.scene"), guid);
}

// Another program's file is looked at while it is being written: the clock is the test's
class AssetSettling : public ::testing::Test {
protected:
    AssetTestDir dir;
    AssetDatabase database;
    std::chrono::steady_clock::time_point now{std::chrono::hours(1)};
    const Guid own = Guid::parse("0123456789abcdef0123456789abcdef");

    void SetUp() override {
        AssetDatabase::setSettling(AssetDatabase::SETTLE_TIME, [this]() { return now; });
        fs::create_directories(dir.path / "assets");
        fs::create_directories(dir.path / "prefabs");
        database.setBackgroundHashing(false);
        database.open(dir.path, "assets");
    }
    void TearDown() override { AssetDatabase::setSettling(std::chrono::milliseconds(0)); }

    void later(int ms) { now += std::chrono::milliseconds(ms); }
    std::string read(const std::string& file) { return assetIdentityRead(dir.path / file); }
    void write(const std::string& file, const std::string& text) { assetIdentityWrite(dir.path / file, text); }
    // what is written next has another stamp, however coarse the file system's times are
    void writeLater(const std::string& file, const std::string& text) {
        const auto before = fs::last_write_time(dir.path / file);
        write(file, text);
        fs::last_write_time(dir.path / file, before + std::chrono::milliseconds(20));
    }
    static std::string withGuid(const Guid& guid, const std::string& text) { return "guid: " + guid.str() + "\n" + text; }
};

// Seen empty, or cut at the end of a line, where what is there so far reads as a whole document. The
// writer's file is open all along: a replacement would take what it writes next
TEST_F(AssetSettling, ANewFileSeenWhileItIsWrittenKeepsTheWritersBytesAndItsGuid) {
    struct Kind { const char* name; const char* head; const char* rest; };
    for (const Kind& kind : {Kind{"assets/%s.material", "name: Gold\n", "roughnessFactor: 0.5\n"},
                             Kind{"prefabs/%s.prefab", "name: Box\n", "entities: []\n"},
                             Kind{"%s.scene", "id: 1\nname: Level\n", "entities: []\n"}}) {
        for (const bool cut : {false, true}) {
            std::string file = kind.name;
            file.replace(file.find("%s"), 2, cut ? "cut" : "empty");
            SCOPED_TRACE(file);
            const Guid guid = Guid::derive(own, file);
            const std::string head = cut ? kind.head : "";
            const std::string whole = std::string(kind.head) + "guid: " + guid.str() + "\n" + kind.rest;
            {
                std::ofstream out(dir.path / file, std::ios::binary);
                out << head << std::flush;
                database.refresh();
                EXPECT_FALSE(database.getAssetGuid(file).isNull()) << "an asset already";
                later(1500);
                database.refresh();
                EXPECT_EQ(read(file), head) << "written over";
                out << whole.substr(head.size());
            }
            EXPECT_EQ(read(file), whole) << "the writer's bytes";
            touchLater(dir.path / file);
            database.refresh();
            EXPECT_EQ(database.getAssetGuid(file), guid) << "the GUID the file shows";
            later(5000);
            EXPECT_FALSE(database.identitiesDue());
            database.refresh();
            EXPECT_EQ(read(file), whole);
            EXPECT_EQ(database.getAssetGuid(file), guid);
        }
    }
}

TEST_F(AssetSettling, ANewFileGetsItsGuidOnceItKeepsStill) {
    const std::string file = "assets/gold.material";
    const std::string text = "name: Gold\n";
    write(file, text);
    std::vector<AssetDatabase::Change> changes = database.refresh();
    ASSERT_EQ(changes.size(), 1u);
    EXPECT_EQ(changes[0].type, AssetDatabase::Change::Type::Added);
    const Guid guid = database.getAssetGuid(file);
    EXPECT_EQ(guid.str(), AssetDatabase::legacyGuid(file)) << "answers with its GUID meanwhile";
    EXPECT_EQ(database.waitingIdentities(), std::vector<std::string>{file});
    // written again: the time starts over
    later(1900);
    writeLater(file, text + "roughnessFactor: 0.5\n");
    database.refresh();
    later(1900);
    EXPECT_FALSE(database.identitiesDue());
    database.refresh();
    EXPECT_EQ(read(file), text + "roughnessFactor: 0.5\n");
    later(100);
    // nobody touches the file: the database asks for the walk that ends the wait
    EXPECT_TRUE(database.identitiesDue());
    changes = database.refresh();
    EXPECT_TRUE(changes.empty()) << "the asset has not changed";
    EXPECT_EQ(read(file), withGuid(guid, text + "roughnessFactor: 0.5\n"));
    EXPECT_EQ(database.getAssetGuid(file), guid);
    EXPECT_FALSE(database.identitiesDue());
    EXPECT_TRUE(database.waitingIdentities().empty());
}

// The time of the file is compared with itself, not with the clock: one set in the future (another
// machine's clock, an archive) must not keep the GUID out for ever
TEST_F(AssetSettling, AFileFromTheFutureGetsItsGuidToo) {
    const std::string file = "assets/gold.material";
    write(file, "name: Gold\n");
    fs::last_write_time(dir.path / file, fs::file_time_type::clock::now() + std::chrono::hours(48));
    database.refresh();
    later(2000);
    database.refresh();
    EXPECT_EQ(read(file), withGuid(database.getAssetGuid(file), "name: Gold\n"));

    // found by open() too
    database.close();
    write("assets/late.material", "name: Late\n");
    fs::last_write_time(dir.path / "assets/late.material", fs::file_time_type::clock::now() + std::chrono::hours(48));
    database.open(dir.path, "assets");
    EXPECT_EQ(read("assets/late.material"), "name: Late\n");
    later(2000);
    ASSERT_TRUE(database.identitiesDue());
    database.refresh();
    EXPECT_EQ(read("assets/late.material"), withGuid(database.getAssetGuid("assets/late.material"), "name: Late\n"));
}

// A project opened: what was written long ago gets its GUID at once, as always; what arrived just
// now (a clone, a checkout that still runs) waits like any new file
TEST_F(AssetSettling, OpenWaitsOnlyForWhatWasWrittenJustNow) {
    database.close();
    write("assets/old.material", "name: Old\n");
    fs::last_write_time(dir.path / "assets/old.material", fs::file_time_type::clock::now() - std::chrono::seconds(30));
    write("assets/new.material", "name: New\n");
    fs::last_write_time(dir.path / "assets/new.material", fs::file_time_type::clock::now());
    database.open(dir.path, "assets");
    EXPECT_EQ(read("assets/old.material"), withGuid(database.getAssetGuid("assets/old.material"), "name: Old\n"));
    EXPECT_EQ(read("assets/new.material"), "name: New\n");
    EXPECT_EQ(database.waitingIdentities(), std::vector<std::string>{"assets/new.material"});
    later(2000);
    database.refresh();
    EXPECT_EQ(read("assets/new.material"), withGuid(database.getAssetGuid("assets/new.material"), "name: New\n"));
}

// A copy made by another program shows its original's GUID, in its first line, before the rest of it
// arrives: it is another asset from the first look on, and gets its own GUID once it is whole
TEST_F(AssetSettling, ACopySeenHalfwayKeepsItsBytes) {
    const std::string original = withGuid(own, "name: Gold\nroughnessFactor: 0.5\n");
    write("assets/a.material", original);
    database.refresh();
    ASSERT_EQ(database.getAssetGuid("assets/a.material"), own);
    Guid copy;
    {
        std::ofstream out(dir.path / "assets/b.material", std::ios::binary);
        const size_t half = original.find("roughness");
        out << original.substr(0, half) << std::flush;
        database.refresh();
        copy = database.getAssetGuid("assets/b.material");
        EXPECT_FALSE(copy.isNull());
        EXPECT_NE(copy, own);
        out << original.substr(half);
    }
    touchLater(dir.path / "assets/b.material");
    database.refresh();
    EXPECT_EQ(read("assets/b.material"), original) << "still as its writer left it";
    EXPECT_EQ(database.getAssetGuid("assets/b.material"), copy);
    later(2000);
    ASSERT_TRUE(database.identitiesDue());
    database.refresh();
    EXPECT_EQ(read("assets/b.material"), withGuid(copy, "name: Gold\nroughnessFactor: 0.5\n"));
    EXPECT_EQ(database.getAssetGuid("assets/b.material"), copy);
    EXPECT_EQ(read("assets/a.material"), original);
    EXPECT_EQ(database.getAssetGuid("assets/a.material"), own);
    // moved before its own GUID is in it, it is still the same copy
    write("assets/c.material", original);
    database.refresh();
    const Guid second = database.getAssetGuid("assets/c.material");
    fs::rename(dir.path / "assets/c.material", dir.path / "assets/d.material");
    database.moveAssets("assets/c.material", "assets/d.material");
    EXPECT_EQ(database.getAssetGuid("assets/d.material"), second);
}

// A folder without GUIDs dropped into the project: the editor made the copy, so the step that made it ends
// with the GUIDs in its files (an undo compares them with what it left)
TEST_F(AssetSettling, TheFilesOfACopiedFolderDoNotWait) {
    write("assets/copy/a.material", "name: A\n");
    write("assets/copy/sub/b.material", "name: B\n");
    database.importAssets("assets/copy", true);
    for (const auto& [file, text] : {std::pair("assets/copy/a.material", "name: A\n"), std::pair("assets/copy/sub/b.material", "name: B\n")}) {
        EXPECT_EQ(read(file), withGuid(database.getAssetGuid(file), text));
    }
    EXPECT_TRUE(database.waitingIdentities().empty());
}

TEST_F(AssetSettling, TheEditorsOwnFileDoesNotWait) {
    FileWatchService::get();   // it learns of every write the editor publishes
    std::string error;
    ASSERT_TRUE(assetio::writeFile(dir.path / "assets/gold.material", "name: Gold\n", assetio::Durability::Document, &error)) << error;
    database.refresh();
    EXPECT_EQ(read("assets/gold.material"), withGuid(database.getAssetGuid("assets/gold.material"), "name: Gold\n"));
    EXPECT_TRUE(database.waitingIdentities().empty());
}

// #1714: a meta cut at the end of a line parses and has its GUID. The sub-assets the database has for it wait
// until its writer is done with the rest, and give way to the ones the rest names
TEST_F(AssetSettling, AMetaStillBeingWrittenKeepsItsRest) {
    const std::string file = "assets/ship.gltf", meta = file + ".meta";
    const std::string head = "metaVersion: 1\nguid: " + own.str() + "\n", labels = "labels: [hero]\n";
    // (a mesh renamed once keeps the GUID it had, which its key does not give)
    const Guid hull = Guid::parse("fedcba9876543210fedcba9876543210");
    const std::string hullLine = "  - {key: \"mesh:Hull\", guid: " + hull.str() + ", name: Hull}\n", rest = "subAssets:\n" + hullLine;
    write(file, assetIdentityGltf({"Hull", "Mast"}));
    {
        std::ofstream out(dir.path / meta, std::ios::binary);
        out << head << std::flush;
        database.refresh();
        EXPECT_EQ(database.getAssetGuid(file), own);
        EXPECT_EQ(subAssetGuids(database, file).size(), 3u) << "it answers with them meanwhile";
        EXPECT_EQ(read(meta), head) << "written over";
        EXPECT_EQ(database.waitingIdentities(), std::vector<std::string>{meta});
        out << labels << std::flush;
        touchLater(dir.path / meta);
        later(500);
        database.refresh();
        EXPECT_EQ(subAssetGuids(database, file).size(), 3u) << "it answers with them meanwhile";
        out << rest;
    }
    touchLater(dir.path / meta);
    touchLater(dir.path / meta);
    EXPECT_EQ(read(meta), head + labels + rest) << "the writer's bytes";
    later(2000);
    ASSERT_TRUE(database.identitiesDue());
    database.refresh();   // it changed since: the time starts over
    EXPECT_EQ(read(meta), head + labels + rest);
    EXPECT_EQ(subAssetGuids(database, file).at("mesh:Hull"), hull);
    EXPECT_FALSE(database.identitiesDue());
    later(2000);
    ASSERT_TRUE(database.identitiesDue());
    database.refresh();
    AssetMeta written;
    ASSERT_TRUE(AssetMeta::parse(read(meta), written));
    EXPECT_EQ(written.guid, own);
    EXPECT_EQ(written.subAssets.size(), 3u);
    EXPECT_NE(read(meta).find(hullLine), std::string::npos) << read(meta);
    EXPECT_NE(read(meta).find("labels: [hero]"), std::string::npos) << read(meta);
    EXPECT_EQ(subAssetGuids(database, file).at("mesh:Hull"), hull);
    EXPECT_FALSE(database.identitiesDue());
    EXPECT_TRUE(database.waitingIdentities().empty());
}

// Closed before that, the next session writes them
TEST_F(AssetSettling, AMetaStillWaitingAtTheEndOfTheSessionIsReadAgain) {
    const std::string file = "assets/ship.gltf", meta = file + ".meta";
    write(file, assetIdentityGltf({"Hull"}));
    write(meta, "metaVersion: 1\nguid: " + own.str() + "\n");
    database.refresh();
    database.close();
    fs::last_write_time(dir.path / meta, fs::file_time_type::clock::now() - std::chrono::seconds(30));
    database.open(dir.path, "assets");
    EXPECT_NE(read(meta).find("mesh:Hull"), std::string::npos) << read(meta);
}

TEST_F(AssetSettling, AWaitingFileThatMovesOrOutlivesTheSessionStillGetsItsGuid) {
    write("assets/gold.material", "name: Gold\n");
    write("assets/kept.material", "name: Kept\n");
    database.refresh();
    const Guid guid = database.getAssetGuid("assets/gold.material");
    const Guid kept = database.getAssetGuid("assets/kept.material");
    // imported again as it was (a tool that names the file): the same asset
    database.importAssets("assets/gold.material");
    EXPECT_EQ(database.getAssetGuid("assets/gold.material"), guid);
    fs::rename(dir.path / "assets/gold.material", dir.path / "assets/silver.material");
    database.moveAssets("assets/gold.material", "assets/silver.material");
    EXPECT_EQ(database.getAssetGuid("assets/silver.material"), guid);
    EXPECT_EQ(database.waitingIdentities(), (std::vector<std::string>{"assets/kept.material", "assets/silver.material"}));
    later(2000);
    fs::remove(dir.path / "assets/kept.material");
    write("assets/kept.material", "name: Kept\n");   // seen again before the next walk
    database.refresh();
    EXPECT_EQ(read("assets/silver.material"), withGuid(guid, "name: Gold\n"));

    // the cache does not say that a file holds what is only in memory
    write("assets/last.material", "name: Last\n");
    database.refresh();
    const Guid last = database.getAssetGuid("assets/last.material");
    database.close();
    EXPECT_EQ(read("assets/last.material"), "name: Last\n");
    for (const char* file : {"assets/last.material", "assets/kept.material"}) {
        fs::last_write_time(dir.path / file, fs::file_time_type::clock::now() - std::chrono::seconds(30));
    }
    database.open(dir.path, "assets");
    EXPECT_EQ(read("assets/last.material"), withGuid(last, "name: Last\n"));
    EXPECT_EQ(read("assets/kept.material"), withGuid(kept, "name: Kept\n"));
}

// Another program renames or deletes the file before its GUID is in it
TEST_F(AssetSettling, AWaitingFileRenamedOrDeletedByAnotherProgram) {
    write("assets/gold.material", "name: Gold\n");
    write("assets/gone.material", "name: Deleted\n");   // (of another size: the times can be equal)
    database.refresh();
    const Guid guid = database.getAssetGuid("assets/gold.material");
    fs::rename(dir.path / "assets/gold.material", dir.path / "assets/silver.material");
    fs::remove(dir.path / "assets/gone.material");
    const auto changes = database.refresh();
    EXPECT_EQ(database.getAssetGuid("assets/silver.material"), guid);
    EXPECT_TRUE(std::any_of(changes.begin(), changes.end(), [&](const auto& change) {
        return change.type == AssetDatabase::Change::Type::Moved && change.guid == guid.str();
    }));
    EXPECT_EQ(database.waitingIdentities(), std::vector<std::string>{"assets/silver.material"});
    later(2000);
    database.refresh();
    EXPECT_EQ(read("assets/silver.material"), withGuid(guid, "name: Gold\n"));
    EXPECT_FALSE(fs::exists(dir.path / "assets/gone.material"));
    EXPECT_FALSE(database.identitiesDue());
    EXPECT_TRUE(database.waitingIdentities().empty());

    // two that waited, alike in size and time: no telling which this one was
    write("assets/one.material", "name: One\n");
    write("assets/two.material", "name: Two\n");
    fs::last_write_time(dir.path / "assets/two.material", fs::last_write_time(dir.path / "assets/one.material"));
    database.refresh();
    const Guid one = database.getAssetGuid("assets/one.material"), two = database.getAssetGuid("assets/two.material");
    fs::rename(dir.path / "assets/one.material", dir.path / "assets/three.material");
    fs::remove(dir.path / "assets/two.material");
    database.refresh();
    const Guid three = database.getAssetGuid("assets/three.material");
    EXPECT_FALSE(three.isNull() || three == one || three == two);

    // deleted with nothing in its place, by the editor too
    write("assets/last.material", "name: Last\n");
    database.refresh();
    fs::remove(dir.path / "assets/last.material");
    database.removeAssets("assets/last.material");
    later(2000);
    database.refresh();
    EXPECT_FALSE(fs::exists(dir.path / "assets/last.material"));
    EXPECT_TRUE(database.waitingIdentities().empty());
}

// A file that never becomes a document is looked at once more, then left until it changes
TEST_F(AssetSettling, AFileThatDoesNotParseDoesNotKeepTheEditorBusy) {
    write("assets/gold.material", "name: [");
    database.refresh();
    later(2000);
    EXPECT_TRUE(database.identitiesDue());
    database.refresh();
    later(10000);
    EXPECT_FALSE(database.identitiesDue());
    EXPECT_TRUE(database.waitingIdentities().empty());
    EXPECT_EQ(read("assets/gold.material"), "name: [");
    // completed at last
    writeLater("assets/gold.material", "name: [Gold]\n");
    database.refresh();
    later(2000);
    database.refresh();
    EXPECT_EQ(read("assets/gold.material"), withGuid(database.getAssetGuid("assets/gold.material"), "name: [Gold]\n"));
}

// A reference made while the file was being written holds the GUID the database had for it
TEST_F(AssetSettling, AReferenceToAGuidThatWasDroppedFindsTheAsset) {
    const std::string file = "assets/gold.material";
    write(file, "name: Gold\n");
    database.refresh();
    const Guid made = database.getAssetGuid(file);
    EXPECT_TRUE(database.replacementOf(made).isNull());
    writeLater(file, withGuid(own, "name: Gold\n"));
    EXPECT_TRUE(database.changedWhileWaiting(file));
    database.refresh();
    ASSERT_EQ(database.getAssetGuid(file), own);
    EXPECT_EQ(database.replacementOf(made), own);
    const AssetDatabase::Resolution found = database.resolve(made, file, AssetType::Material, true);
    EXPECT_EQ(found.guid, own);
    EXPECT_EQ(found.by, AssetDatabase::ResolvedBy::PathFallback);
}

// A new file's meta that does not parse may still be being written: the file has a GUID in memory meanwhile, as before.
// Kept still, it goes; a reference made in between finds the asset by the GUID its meta tells once it is fixed
TEST_F(AssetSettling, AMetaThatStaysUnreadableGivesUpTheGuidInMemory) {
    const std::string file = "assets/new.png", meta = file + ".meta", cut = "metaVersion: 1\nguid: 0123";
    write(file, "new");
    write(meta, cut);
    database.refresh();
    const Guid made = database.getAssetGuid(file);
    ASSERT_FALSE(made.isNull());
    EXPECT_TRUE(database.getUnreadableMetas().empty()) << "not said of a file being written";
    later(2000);
    ASSERT_TRUE(database.identitiesDue());
    database.refresh();
    EXPECT_TRUE(database.getAssetGuid(file).isNull());
    ASSERT_EQ(database.getUnreadableMetas().size(), 1u);
    EXPECT_FALSE(database.identitiesDue());
    EXPECT_EQ(read(meta), cut);
    writeLater(meta, "metaVersion: 1\nguid: " + own.str() + "\n");
    database.refresh();
    EXPECT_EQ(database.getAssetGuid(file), own);
    EXPECT_EQ(database.replacementOf(made), own);
}

// A conflict on the guid line of a known asset, resolved to the other side's GUID while the project is open: the one
// this project's references hold becomes a former GUID, in the file too once that keeps still
TEST_F(AssetSettling, AConflictResolvedToTheOtherGuidKeepsTheFormerOne) {
    const std::string file = "assets/hero.png", meta = file + ".meta";
    const Guid theirs = Guid::parse("fedcba9876543210fedcba9876543210");
    const auto metaOf = [](const Guid& guid) { return "metaVersion: 1\nguid: " + guid.str() + "\n"; };
    write(file, "hero");
    write(meta, metaOf(own));
    database.refresh();
    ASSERT_EQ(database.getAssetGuid(file), own);
    const std::string both = conflict("metaVersion: 1\n", "guid: " + own.str() + "\n", "guid: " + theirs.str() + "\n");
    writeLater(meta, both);
    database.refresh();
    later(2000);
    database.refresh();
    ASSERT_EQ(database.getUnreadableMetas().size(), 1u);
    EXPECT_EQ(database.getAssetGuid(file), own);
    EXPECT_EQ(read(meta), both);

    writeLater(meta, metaOf(theirs) + "labels: [hero]\n");
    database.refresh();
    EXPECT_TRUE(database.getUnreadableMetas().empty());
    EXPECT_EQ(database.getAssetGuid(file), theirs);
    EXPECT_EQ(database.resolve(own, "", AssetType::Texture, false).path, file) << "at once";
    EXPECT_EQ(read(meta), metaOf(theirs) + "labels: [hero]\n") << "being written, maybe";
    later(2000);
    ASSERT_TRUE(database.identitiesDue());
    database.refresh();
    AssetMeta written;
    ASSERT_TRUE(AssetMeta::parse(read(meta), written));
    EXPECT_EQ(written.guid, theirs);
    EXPECT_EQ(written.formerGuids, std::vector<Guid>{own});
    EXPECT_NE(read(meta).find("labels: [hero]"), std::string::npos) << read(meta);
    EXPECT_EQ(database.resolve(own, "", AssetType::Texture, false).path, file);
    EXPECT_FALSE(database.identitiesDue());
}

// Another program's change with the same size and time as what was read is still another change
TEST(AssetFileWrite, ARewriteComparesTheContentToo) {
    AssetTestDir dir;
    const fs::path file = dir.path / "a.material";
    assetIdentityWrite(file, "name: Gold\n");
    const assetio::ReadStamp read = assetio::stampOf(file);
    const std::string before = assetIdentityRead(file);
    assetIdentityWrite(file, "name: Rust\n");
    fs::last_write_time(file, read.modified);
    ASSERT_EQ(assetio::stampOf(file), read);
    bool superseded = false;
    EXPECT_FALSE(assetio::rewriteFile(file, "guid: x\n" + before, assetio::Durability::Document, read, &superseded, nullptr, &before));
    EXPECT_TRUE(superseded);
    EXPECT_EQ(assetIdentityRead(file), "name: Rust\n");
}

// AC6: a copy made outside the editor gets a new GUID, its sub-assets derived from it
TEST(AssetDatabase, DuplicateMetaResolution) {
    AssetTestDir dir;
    assetIdentityWrite(dir.path / "assets/a.png", "aaa");
    assetIdentityWrite(dir.path / "assets/ship.gltf", assetIdentityGltf({"Hull", "", "Mast"}));
    AssetDatabase database;
    database.open(dir.path, "assets");
    const Guid a = database.getAssetGuid("assets/a.png");
    const Guid ship = database.getAssetGuid("assets/ship.gltf");

    fs::copy_file(dir.path / "assets/a.png", dir.path / "assets/b.png");
    fs::copy_file(dir.path / "assets/a.png.meta", dir.path / "assets/b.png.meta");
    fs::copy_file(dir.path / "assets/ship.gltf", dir.path / "assets/copy.gltf");
    fs::copy_file(dir.path / "assets/ship.gltf.meta", dir.path / "assets/copy.gltf.meta");
    database.refresh();
    EXPECT_EQ(database.getAssetGuid("assets/a.png"), a);
    const Guid b = database.getAssetGuid("assets/b.png");
    EXPECT_FALSE(b.isNull());
    EXPECT_NE(b, a);
    EXPECT_EQ(database.getAssetGuid("assets/ship.gltf"), ship);
    const Guid copy = database.getAssetGuid("assets/copy.gltf");
    ASSERT_NE(copy, ship);
    for (const auto& [key, guid] : subAssetGuids(database, "assets/copy.gltf")) {
        EXPECT_EQ(guid, Guid::derive(copy, key)) << key;
    }
    // the copy's meta holds its new identity
    AssetMeta meta;
    ASSERT_TRUE(AssetMeta::parse(assetIdentityRead(dir.path / "assets/b.png.meta"), meta));
    EXPECT_EQ(meta.guid, b);
}

// AC7: sub-asset GUIDs survive a reorder (by key) and a rename of an unnamed mesh (by index)
TEST(SubAssets, StableKeys) {
    AssetTestDir dir;
    assetIdentityWrite(dir.path / "assets/ship.gltf", assetIdentityGltf({"Hull", "Mast", ""}));
    AssetDatabase database;
    database.open(dir.path, "assets");
    const std::map<std::string, Guid> before = subAssetGuids(database, "assets/ship.gltf");
    ASSERT_EQ(before.size(), 4u); // three meshes, one material

    assetIdentityWrite(dir.path / "assets/ship.gltf", assetIdentityGltf({"Mast", "Hull", ""}, " "));
    touchLater(dir.path / "assets/ship.gltf");
    database.refresh();
    std::map<std::string, Guid> after = subAssetGuids(database, "assets/ship.gltf");
    EXPECT_EQ(after.at("mesh:Hull"), before.at("mesh:Hull"));
    EXPECT_EQ(after.at("mesh:Mast"), before.at("mesh:Mast"));
    EXPECT_EQ(after.at("mesh#2"), before.at("mesh#2"));

    assetIdentityWrite(dir.path / "assets/ship.gltf", assetIdentityGltf({"Mast", "Hull", "Keel"}, "  "));
    touchLater(dir.path / "assets/ship.gltf");
    database.refresh();
    after = subAssetGuids(database, "assets/ship.gltf");
    EXPECT_EQ(after.count("mesh#2"), 0u);
    EXPECT_EQ(after.at("mesh:Keel"), before.at("mesh#2"));
}

// A pull brings a model and its meta together: the meta says the GUIDs. A mesh it does not name (the program
// that renamed it writes no metas) is still found by its index
TEST(SubAssets, AMetaPulledWithItsModelSaysTheGuids) {
    AssetTestDir dir;
    const fs::path model = dir.path / "assets/ship.gltf", meta = dir.path / "assets/ship.gltf.meta";
    assetIdentityWrite(model, assetIdentityGltf({"Hull", "Mast"}));
    AssetDatabase database;
    database.setBackgroundHashing(false);
    database.open(dir.path, "assets");
    const std::map<std::string, Guid> before = subAssetGuids(database, "assets/ship.gltf");
    ASSERT_EQ(before.size(), 3u);

    const Guid keel = Guid::parse("fedcba9876543210fedcba9876543210");
    std::string pulled = assetIdentityRead(meta);
    const std::string hullLine = "{key: \"mesh:Hull\", guid: " + before.at("mesh:Hull").str() + ", name: Hull}";
    ASSERT_NE(pulled.find(hullLine), std::string::npos) << pulled;
    pulled.replace(pulled.find(hullLine), hullLine.size(), "{key: \"mesh:Keel\", guid: " + keel.str() + ", name: Keel}");
    assetIdentityWrite(model, assetIdentityGltf({"Keel", "Mast"}, " "));
    assetIdentityWrite(meta, pulled);
    touchLater(model);
    touchLater(meta);
    database.refresh();
    EXPECT_EQ(subAssetGuids(database, "assets/ship.gltf").at("mesh:Keel"), keel);
    EXPECT_EQ(assetIdentityRead(meta), pulled) << "the pulled meta was written over";

    assetIdentityWrite(model, assetIdentityGltf({"Stern", "Mast"}, "  "));
    assetIdentityWrite(meta, pulled + "labels: [hero]\n");
    touchLater(model);
    touchLater(meta);
    database.refresh();
    const std::map<std::string, Guid> after = subAssetGuids(database, "assets/ship.gltf");
    EXPECT_EQ(after.count("mesh:Keel"), 0u);
    EXPECT_EQ(after.at("mesh:Stern"), keel);
    EXPECT_EQ(after.at("mesh:Mast"), before.at("mesh:Mast"));
}

// A model's meta deleted alone and the editor gone without close() (a crash) before anything wrote it
// again: the next open gives it the identity the session cache kept, its GUID and every sub-asset
// GUID, a carried one (not derived from the key) included, so references to its meshes still resolve
TEST(SubAssets, CrashAfterAMetaDeletedAloneKeepsEverySubAssetGuid) {
    AssetTestDir dir;
    assetIdentityWrite(dir.path / "assets/ship.gltf", assetIdentityGltf({"Hull", "Mast", ""}));
    AssetDatabase database;
    database.setBackgroundHashing(false);
    database.open(dir.path, "assets");
    // the unnamed mesh named: mesh:Keel carries mesh#2's GUID (by index), not one derived from its key
    assetIdentityWrite(dir.path / "assets/ship.gltf", assetIdentityGltf({"Hull", "Mast", "Keel"}, " "));
    touchLater(dir.path / "assets/ship.gltf");
    database.refresh();
    const Guid ship = database.getAssetGuid("assets/ship.gltf");
    const std::map<std::string, Guid> before = subAssetGuids(database, "assets/ship.gltf");
    ASSERT_EQ(before.size(), 4u);
    ASSERT_NE(before.at("mesh:Keel"), Guid::derive(ship, "mesh:Keel"));

    fs::remove(dir.path / "assets/ship.gltf.meta");
    database.refresh();
    ASSERT_FALSE(fs::exists(dir.path / "assets/ship.gltf.meta"));

    AssetDatabase afterCrash;
    afterCrash.setBackgroundHashing(false);
    afterCrash.open(dir.path, "assets");
    EXPECT_EQ(afterCrash.getAssetGuid("assets/ship.gltf"), ship);
    EXPECT_EQ(subAssetGuids(afterCrash, "assets/ship.gltf"), before);
    EXPECT_TRUE(fs::exists(dir.path / "assets/ship.gltf.meta"));
}

// AC9: path fallback for non-prefab types only (PREFABS.md §3)
TEST(AssetResolve, PathFallbackNonPrefab) {
    AssetTestDir dir;
    assetIdentityWrite(dir.path / "assets/a.png", "aaa");
    assetIdentityWrite(dir.path / "enemy.prefab", "type: Prefab\nversion: 3\nnextEntity: 1\nroot: 0\nmembers: []\n");
    AssetDatabase database;
    database.open(dir.path, "assets");
    const Guid unknown = Guid::parse("0123456789abcdef0123456789abcdef");
    const AssetDatabase::Resolution texture = database.resolve(unknown, "assets/a.png", AssetType::Texture, true);
    EXPECT_EQ(texture.by, AssetDatabase::ResolvedBy::PathFallback);
    EXPECT_EQ(texture.guid, database.getAssetGuid("assets/a.png"));
    // the wrong type at the hint does not bind
    EXPECT_FALSE(database.resolve(unknown, "assets/a.png", AssetType::Model, true).found());
    EXPECT_FALSE(database.resolve(unknown, "enemy.prefab", AssetType::Prefab, false).found());

    // a former GUID resolves to its asset, one hop
    ASSERT_TRUE(database.addFormerGuid("assets/a.png", unknown));
    const AssetDatabase::Resolution former = database.resolve(unknown, std::string(), AssetType::Texture, false);
    EXPECT_EQ(former.by, AssetDatabase::ResolvedBy::Former);
    EXPECT_EQ(former.path, "assets/a.png");
    AssetMeta meta;
    ASSERT_TRUE(AssetMeta::parse(assetIdentityRead(dir.path / "assets/a.png.meta"), meta));
    EXPECT_EQ(meta.formerGuids, std::vector<Guid>{unknown});

    // without a GUID: the legacy GUID of the hint, else the file at the hint
    const AssetDatabase::Resolution legacy = database.resolve(Guid(), "assets/a.png", AssetType::Texture, false);
    EXPECT_EQ(legacy.by, AssetDatabase::ResolvedBy::LegacyPath);
}

TEST(AssetDatabase, InFileFormerGuids) {
    AssetTestDir dir;
    assetIdentityWrite(dir.path / "level.scene", "id: 1\nname: Level\nentities: []\n");
    AssetDatabase database;
    database.open(dir.path, "assets");
    const Guid former = Guid::parse("0123456789abcdef0123456789abcdef");
    ASSERT_TRUE(database.addFormerGuid("level.scene", former));
    Guid guid;
    std::vector<Guid> formerGuids;
    ASSERT_TRUE(AssetDatabase::readInFileIdentity(dir.path / "level.scene", guid, formerGuids));
    EXPECT_EQ(guid, database.getAssetGuid("level.scene"));
    EXPECT_EQ(formerGuids, std::vector<Guid>{former});
    EXPECT_EQ(assetIdentityRead(dir.path / "level.scene"),
              "guid: " + guid.str() + "\nformerGuids: [" + former.str() + "]\nid: 1\nname: Level\nentities: []\n");
}

// ==================================================================== AssetIndex

// AC5: deleting the cache changes no answer
TEST(AssetIndex, CacheIsDisposable) {
    AssetTestDir dir;
    const fs::path project = assetIdentityCopyFixture("legacy_paths_project", dir.path / "project");
    const AssetIndex::Roots roots{"assets", "scripts"};

    auto answers = [&]() {
        AssetDatabase database;
        database.open(project, "assets");
        AssetIndex index;
        index.open(&database, project, roots);
        index.waitUntilReady();
        std::vector<std::string> lines;
        database.forEachAsset([&](const AssetDatabase::AssetInfo& info) {
            const AssetDatabase::Resolution found = database.resolve(info.guid, info.path, info.type, false);
            lines.push_back(info.path + " " + info.guid.str() + " " + found.path);
            std::vector<std::string> references;
            for (const DepEdge& edge : index.referencesTo(info.guid, info.path, false, 1000)) {
                references.push_back(index.referrerPath(edge.referrer) + " " + edge.field + " " + std::to_string(edge.ordinal));
            }
            std::sort(references.begin(), references.end());
            for (const std::string& reference : references) lines.push_back("  " + reference);
        });
        index.close();
        return lines;
    };

    const std::vector<std::string> first = answers();
    ASSERT_TRUE(fs::exists(project / ".jasperengine/assetdb/index.json"));
    fs::remove_all(project / ".jasperengine/assetdb");
    EXPECT_EQ(answers(), first);
    // and a warm start from the cache answers the same
    EXPECT_EQ(answers(), first);
}

TEST(AssetIndex, EdgesOfClosedFiles) {
    AssetTestDir dir;
    const fs::path project = assetIdentityCopyFixture("legacy_paths_project", dir.path / "project");
    AssetDatabase database;
    database.open(project, "assets");
    AssetIndex index;
    index.open(&database, project, {"assets", "scripts"});
    index.waitUntilReady();

    auto referrers = [&](const std::string& path) {
        std::set<std::string> owners;
        for (const DepEdge& edge : index.referencesTo(database.getAssetGuid(path), path, false, 1000)) {
            owners.insert(index.referrerPath(edge.referrer) + "|" + edge.field);
        }
        return owners;
    };
    EXPECT_EQ(referrers("assets/textures/mask.png"),
              (std::set<std::string>{"Closed.scene|entity:1001/LightComponent.spotMask", "prefabs/Lamp.prefab|entity:1001/LightComponent.spotMask",
                                     "materials/Brick.material|material/baseColorTexture"}));
    EXPECT_EQ(referrers("assets/models/ship.gltf"),
              (std::set<std::string>{"Main.scene|entity:1001/ModelComponent.filename", "Closed.scene|entity:1004/ModelComponent.filename"}));
    EXPECT_EQ(referrers("assets/textures/brick.png"),
              (std::set<std::string>{"Closed.scene|entity:1003/LightComponent.spotMask", "assets/ui/hud.html|text:7"}));
    EXPECT_EQ(referrers("assets/ui/hud.css"), (std::set<std::string>{"assets/ui/hud.html|text:4"}));
    EXPECT_EQ(referrers("scripts/util/helpers.lua"), (std::set<std::string>{"scripts/Spinner.lua|text:2"}));
    EXPECT_EQ(referrers("shaders/common.glsl"), (std::set<std::string>{"shaders/tint.frag|text:2"}));
    EXPECT_EQ(referrers("Main.scene"), (std::set<std::string>{"project.yaml|project/scenes[0].filepath"}));

    // transitive: the scene that uses the prefab that uses the texture
    std::set<std::string> owners;
    for (const DepEdge& edge : index.referencesTo(database.getAssetGuid("assets/textures/mask.png"), "assets/textures/mask.png", true, 1000)) {
        owners.insert(index.referrerPath(edge.referrer));
    }
    EXPECT_TRUE(owners.count("Main.scene"));
    index.close();
}

// #261: a document's, a stylesheet's and a script's HTML UI images named from the assets root are
// ui_image edges to the texture, so the export ships the source the HTML UI reads
TEST(AssetIndex, HtmlUiPathsFromTheAssetsRoot) {
    AssetTestDir dir;
    const fs::path project = dir.path / "project";
    assetIdentityWrite(project / "project.yaml", "name: rootpaths\nassetsDir: assets\n");
    for (const char* texture : {"logo.png", "coin.png", "bg.png", "lua_src.png", "lua_css.png", "unnamed.png"}) {
        assetIdentityWrite(project / "assets/Textures" / texture, "png");
    }
    assetIdentityWrite(project / "assets/ui/menus/shop.html",
                       "<html><head><link rel=\"stylesheet\" href=\"/ui/theme.css\"></head>\n<body><img src=\"/Textures/logo.png\">\n"
                       "<img src=\"asset://Textures/coin.png\"></body></html>\n");
    assetIdentityWrite(project / "assets/ui/theme.css", ".a { background-image: url('/Textures/bg.png'); }\n");
    assetIdentityWrite(project / "scripts/Hud.lua",
                       "local img = doc:getElementById('i')\nimg:setAttribute(\"src\", \"/Textures/lua_src.png\")\n"
                       "el.style = \"background-image: url('/Textures/lua_css.png')\"\nlocal dir = \"/Textures/\"\nlocal s = \"/not/a/file.png\"\n");
    AssetDatabase database;
    database.open(project, "assets");
    AssetIndex index;
    index.open(&database, project, {"assets", "scripts"});
    index.waitUntilReady();

    auto referrers = [&](const std::string& path) {
        std::set<std::string> owners;
        for (const DepEdge& edge : index.referencesTo(database.getAssetGuid(path), path, false, 1000)) {
            owners.insert(index.referrerPath(edge.referrer) + "|" + edge.field + "|" + depEdgeKindName(edge.kind));
        }
        return owners;
    };
    EXPECT_EQ(referrers("assets/Textures/logo.png"), (std::set<std::string>{"assets/ui/menus/shop.html|text:2|ui_image"}));
    EXPECT_EQ(referrers("assets/Textures/coin.png"), (std::set<std::string>{"assets/ui/menus/shop.html|text:3|ui_image"}));
    EXPECT_EQ(referrers("assets/ui/theme.css"), (std::set<std::string>{"assets/ui/menus/shop.html|text:1|ui_stylesheet"}));
    EXPECT_EQ(referrers("assets/Textures/bg.png"), (std::set<std::string>{"assets/ui/theme.css|text:1|ui_image"}));
    EXPECT_EQ(referrers("assets/Textures/lua_src.png"), (std::set<std::string>{"scripts/Hud.lua|text:2|ui_image"}));
    EXPECT_EQ(referrers("assets/Textures/lua_css.png"), (std::set<std::string>{"scripts/Hud.lua|text:3|ui_image"}));
    EXPECT_TRUE(referrers("assets/Textures/unnamed.png").empty());
    // a script's string that names no texture is no reference (a folder prefix, a missing file)
    for (const DepEdge& edge : index.dependenciesOf(database.getAssetGuid("scripts/Hud.lua"), 1)) {
        EXPECT_EQ(edge.kind, DepEdgeKind::UIImage) << edge.targetPath;
        EXPECT_NE(edge.targetPath, "assets/not/a/file.png");
        EXPECT_NE(edge.targetPath, "assets/Textures");
    }
    index.close();
}

// #261 reopened: an image named only in a style="" attribute is a reference, read through the same
// CSS scan and path resolution as a stylesheet's (the port's two documents, then the other forms)
TEST(AssetIndex, HtmlUiInlineStylePaths) {
    AssetTestDir dir;
    const fs::path project = dir.path / "project";
    assetIdentityWrite(project / "project.yaml", "name: inlinestyles\nassetsDir: assets\n");
    for (const char* texture : {"Textures/white_root.png", "Textures/img_root.png", "Textures/b_style_blk.png", "Textures/a_inl_unq.png",
                                "ui/t/d_inl_rel.png", "ui/img/up.png", "ui/t/my pic.png", "ui/t/deco.png", "Textures/deco_root.png",
                                "ui/t/sheet.png", "Textures/cursor.png", "ui/t/css_deco.png"}) {
        assetIdentityWrite(project / "assets" / texture, "png");
    }
    assetIdentityWrite(project / "assets/ui/t/rootref.html",
                       "<!DOCTYPE html>\n<html lang=\"en\">\n<head><meta charset=\"utf-8\"><title>U127</title></head>\n<body>\n"
                       "  <div style=\"width:100px;height:100px;background-image:url('/Textures/white_root.png')\"></div>\n"
                       "  <img src=\"/Textures/img_root.png\" style=\"width:50px;height:50px\">\n</body>\n</html>\n");
    assetIdentityWrite(project / "assets/ui/t/rootref2.html",
                       "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>U127b</title>\n"
                       "<style> .x { background-image: url(\"/Textures/b_style_blk.png\"); } </style></head>\n<body>\n"
                       "<div style=\"background-image:url(/Textures/a_inl_unq.png)\"></div>\n<div class=\"x\"></div>\n"
                       "<div style=\"background-image:url(d_inl_rel.png)\"></div>\n</body></html>\n");
    assetIdentityWrite(project / "assets/ui/t/forms.html",
                       "<body>\n<div style='background: url(\"../img/up.png\") no-repeat'></div>\n"
                       "<div style=\"background-image: url(&quot;my%20pic.png&quot;)\"></div>\n"
                       "<div style=\"decorator: image(deco.png)\"></div>\n"
                       "<div style=\"decorator: image( /Textures/deco_root.png contain ); cursor: url(/Textures/cursor.png), auto\"></div>\n"
                       "</body>\n");
    assetIdentityWrite(project / "assets/ui/t/forms.css",
                       ".d { decorator: image(css_deco.png); }\n@spritesheet icons { src: sheet.png; a: 0px 0px 8px 8px; }\n");
    AssetDatabase database;
    database.open(project, "assets");
    AssetIndex index;
    index.open(&database, project, {"assets"});
    index.waitUntilReady();

    auto referrers = [&](const std::string& path) {
        std::set<std::string> owners;
        for (const DepEdge& edge : index.referencesTo(database.getAssetGuid(path), path, false, 1000)) {
            owners.insert(index.referrerPath(edge.referrer) + "|" + edge.field + "|" + depEdgeKindName(edge.kind));
        }
        return owners;
    };
    // the port's counts: these were 1, 1, 1 and 0, 0, 0
    EXPECT_EQ(referrers("assets/Textures/img_root.png"), (std::set<std::string>{"assets/ui/t/rootref.html|text:6|ui_image"}));
    EXPECT_EQ(referrers("assets/Textures/b_style_blk.png"), (std::set<std::string>{"assets/ui/t/rootref2.html|text:3|ui_image"}));
    EXPECT_EQ(referrers("assets/Textures/white_root.png"), (std::set<std::string>{"assets/ui/t/rootref.html|text:5|ui_image"}));
    EXPECT_EQ(referrers("assets/Textures/a_inl_unq.png"), (std::set<std::string>{"assets/ui/t/rootref2.html|text:5|ui_image"}));
    EXPECT_EQ(referrers("assets/ui/t/d_inl_rel.png"), (std::set<std::string>{"assets/ui/t/rootref2.html|text:7|ui_image"}));
    // '..', an entity-quoted percent-encoded name, RCSS decorators (beside the file and from the
    // root), a cursor, and a stylesheet's decorator and sprite sheet
    EXPECT_EQ(referrers("assets/ui/img/up.png"), (std::set<std::string>{"assets/ui/t/forms.html|text:2|ui_image"}));
    EXPECT_EQ(referrers("assets/ui/t/my pic.png"), (std::set<std::string>{"assets/ui/t/forms.html|text:3|ui_image"}));
    EXPECT_EQ(referrers("assets/ui/t/deco.png"), (std::set<std::string>{"assets/ui/t/forms.html|text:4|ui_image"}));
    EXPECT_EQ(referrers("assets/Textures/deco_root.png"), (std::set<std::string>{"assets/ui/t/forms.html|text:5|ui_image"}));
    EXPECT_EQ(referrers("assets/Textures/cursor.png"), (std::set<std::string>{"assets/ui/t/forms.html|text:5|ui_image"}));
    EXPECT_EQ(referrers("assets/ui/t/css_deco.png"), (std::set<std::string>{"assets/ui/t/forms.css|text:1|ui_image"}));
    EXPECT_EQ(referrers("assets/ui/t/sheet.png"), (std::set<std::string>{"assets/ui/t/forms.css|text:2|ui_image"}));
    index.close();
}

// #261 reopened: a script's path joined from literals (and locals assigned one literal once) is a
// reference; one with a runtime part is a pattern that may name textures, never a reference, and
// only when it names a folder below the root
namespace luapaths {
    const char* const kTextures[] = {"Layer Lab/GUI/IconMisc/Icon_Sword03.png", "Layer Lab/GUI/IconMisc/Icon_Shield.png", "TeamSeasRTX/Sprites/UI/fish.png",
                                     "TeamSeasRTX/Sprites/UI/fish.jpg", "ui/joined.png", "ui/moved.png", "ui/top.png", "ui/css/bg_1.png",
                                     "ui/in_call.png", "ui/icons/gem.png"};
    const char* const kCards =
        "local LL = \"/Layer Lab/GUI/\"\n"                                             // 1
        "local card = { icon = LL .. \"IconMisc/Icon_Sword03.png\" }\n"                 // 2
        "local function sprite(name) return \"/TeamSeasRTX/Sprites/UI/\" .. name .. \".png\" end\n"  // 3
        "local joined = \"/ui/\" .. \"joined.png\"\n"                                  // 4
        "local MOVED = \"/ui/\"\n"                                                      // 5
        "MOVED = \"/elsewhere/\"\n"                                                     // 6
        "local moved = MOVED .. \"moved.png\"\n"                                        // 7
        "local any = \"/ui/\" .. name\n"                                               // 8
        "el.style = \"background-image: url('/ui/css/bg_\" .. n .. \".png')\"\n"       // 9
        "img:setAttribute(\"src\", \"/ui/\" .. \"in_call.png\")\n"                       // 10
        "Texture(\"/ui/icons/\" .. kind .. \".png\")\n";                                // 11

    void write(const fs::path& project) {
        assetIdentityWrite(project / "project.yaml", "name: luapaths\nassetsDir: assets\n");
        for (const char* texture : kTextures) assetIdentityWrite(project / "assets" / texture, "png");
        assetIdentityWrite(project / "scripts/Cards.lua", kCards);
    }
}

TEST(AssetIndex, LuaPathsJoinedFromLiterals) {
    AssetTestDir dir;
    const fs::path project = dir.path / "project";
    luapaths::write(project);
    AssetDatabase database;
    database.open(project, "assets");
    AssetIndex index;
    index.open(&database, project, {"assets", "scripts"});
    index.waitUntilReady();
    auto referrers = [&](const std::string& path) {
        std::set<std::string> owners;
        for (const DepEdge& edge : index.referencesTo(database.getAssetGuid(path), path, false, 1000)) {
            owners.insert(index.referrerPath(edge.referrer) + "|" + edge.field);
        }
        return owners;
    };
    EXPECT_EQ(referrers("assets/Layer Lab/GUI/IconMisc/Icon_Sword03.png"), (std::set<std::string>{"scripts/Cards.lua|text:2"}));
    EXPECT_EQ(referrers("assets/ui/joined.png"), (std::set<std::string>{"scripts/Cards.lua|text:4"}));
    // a join inside a call's arguments
    EXPECT_EQ(referrers("assets/ui/in_call.png"), (std::set<std::string>{"scripts/Cards.lua|text:10"}));
    // a local assigned twice is no constant, and a runtime-built path is no reference
    EXPECT_TRUE(referrers("assets/ui/moved.png").empty());
    EXPECT_TRUE(referrers("assets/TeamSeasRTX/Sprites/UI/fish.png").empty());
    EXPECT_TRUE(referrers("assets/ui/css/bg_1.png").empty());
    index.close();
}

TEST(AssetIndex, LuaRuntimeBuiltPathsArePatterns) {
    AssetTestDir dir;
    const fs::path project = dir.path / "project";
    luapaths::write(project);
    AssetDatabase database;
    database.open(project, "assets");
    AssetIndex index;
    index.open(&database, project, {"assets", "scripts"});
    index.waitUntilReady();
    auto runtime = [&](const std::string& path) {
        std::set<std::string> patterns;
        size_t total = 0;
        for (const AssetIndex::RuntimePathMatch& match : index.runtimePathsTo(path, 100, total)) {
            patterns.insert(match.referrerPath + "|" + std::to_string(match.pattern.line) + "|" + match.pattern.prefix + "*" + match.pattern.suffix);
        }
        EXPECT_EQ(total, patterns.size());
        return patterns;
    };
    EXPECT_EQ(runtime("assets/TeamSeasRTX/Sprites/UI/fish.png"), (std::set<std::string>{"scripts/Cards.lua|3|assets/TeamSeasRTX/Sprites/UI/*.png"}));
    EXPECT_TRUE(runtime("assets/TeamSeasRTX/Sprites/UI/fish.jpg").empty());
    EXPECT_EQ(runtime("assets/ui/css/bg_1.png"), (std::set<std::string>{"scripts/Cards.lua|9|assets/ui/css/bg_*.png"}));
    // a runtime path built inside a call's arguments
    EXPECT_EQ(runtime("assets/ui/icons/gem.png"), (std::set<std::string>{"scripts/Cards.lua|11|assets/ui/icons/*.png"}));
    // "/ui/" alone names half a project; a joined path is no pattern
    EXPECT_TRUE(runtime("assets/ui/top.png").empty());
    EXPECT_TRUE(runtime("assets/ui/moved.png").empty());
    EXPECT_TRUE(runtime("assets/Layer Lab/GUI/IconMisc/Icon_Shield.png").empty());
    index.close();
}

// ==================================================================== AssetRefSchema

// AC12: every Catalog property that holds a reference, of every component, is a row. (The rows come
// from the reflection tables; AssetRefSchemaFrozen holds what they must keep.)
TEST(AssetRefSchema, CoversAllFields) {
    EntityRegistry registry;
    for (const reflect::ComponentDesc* desc : reflect::all()) {
        const Entity entity = registry.createEntity();
        if (!desc->find(&registry, entity)) {
            reflect::Value value(desc->body.ops);
            desc->add(&registry, entity, value.get());
        }
        if (MeshComponent* mesh = registry.findComponent<MeshComponent>(entity)) mesh->numSubmeshes = 1;
        if (TerrainComponent* terrain = registry.findComponent<TerrainComponent>(entity)) {
            terrain->blendMaps.resize(1);
            terrain->surfaceLayers.resize(1);
            terrain->foliageLayers.resize(1);
        }
        for (const auto& [name, property] : Catalog::findEntityProperties(&registry, entity, desc->type)) {
            const bool assetTyped = property.type == PropertyType::Texture || property.type == PropertyType::Asset ||
                                    property.type == PropertyType::Shader || property.type == PropertyType::Font;
            if (!assetTyped) continue;
            EXPECT_NE(AssetRefSchema::findRow(AssetRefScope::Component, desc->type, name == "font" ? "font[0]" : name), nullptr)
                << Catalog::getComponentName(desc->type) << " property " << name << " holds an asset but has no AssetRefSchema row";
        }
    }
}

TEST(AssetRefSchema, VisitorRewritesAndFlags) {
    EntityRegistry registry;
    const Entity entity = registry.createEntity();
    ModelComponent model;
    model.filename = "models/a.glb";
    model.needUpdateModel = false;
    registry.addComponent<ModelComponent>(entity, model);
    AudioSourceComponent audio;
    audio.filename = AssetRef("sounds/a.wav", Guid::parse("0123456789abcdef0123456789abcdef"));
    registry.addComponent<AudioSourceComponent>(entity, audio);

    std::vector<std::string> seen;
    const bool changed = AssetRefSchema::forEachAssetRef(registry, [&](AssetRef& ref, const AssetRefSite& site) {
        seen.push_back(site.locator() + " " + ref.path);
        if (site.component == "ModelComponent") ref.path = "models/b.glb";
    });
    EXPECT_TRUE(changed);
    std::sort(seen.begin(), seen.end());
    EXPECT_EQ(seen, (std::vector<std::string>{"entity:" + std::to_string(entity) + "/AudioSourceComponent.filename sounds/a.wav",
                                              "entity:" + std::to_string(entity) + "/ModelComponent.filename models/a.glb"}));
    EXPECT_EQ(registry.findComponent<ModelComponent>(entity)->filename.path, "models/b.glb");
    EXPECT_TRUE(registry.findComponent<ModelComponent>(entity)->needUpdateModel);
    // a GUID filled in is no path change: nothing reloads
    registry.findComponent<ModelComponent>(entity)->needUpdateModel = false;
    AssetRefSchema::forEachAssetRef(registry, [&](AssetRef& ref, const AssetRefSite&) {
        if (ref.guid.isNull()) ref.guid = Guid::parse("00000000000000000000000000000007");
    });
    EXPECT_FALSE(registry.findComponent<ModelComponent>(entity)->needUpdateModel);
    EXPECT_EQ(registry.findComponent<ModelComponent>(entity)->filename.guid.str(), "00000000000000000000000000000007");
}

// An Animation Player's clip entries are references (Find References, Missing Assets, renames):
// an .anim by GUID and path, a sub-clip by its model's path, the clip part kept
TEST(AssetRefSchema, AnimationPlayerClipEntries) {
    PathOnlyGuids::clear(); // no project is open: nothing says which file the model is
    EntityRegistry registry;
    const Entity entity = registry.createEntity();
    AnimationPlayerComponent player;
    player.clips = {{"anim/walk.anim", "0123456789abcdef0123456789abcdef", "Walk", ClipWrapMode::Loop},
                    {"models/hero.gltf#Run", "", "", ClipWrapMode::Default},
                    {"", "", "", ClipWrapMode::Default}};
    player.needsLoad = false;
    registry.addComponent<AnimationPlayerComponent>(entity, player);

    std::vector<std::string> seen;
    AssetRefSchema::forEachAssetRef(registry, [&](AssetRef& ref, const AssetRefSite& site) {
        seen.push_back(site.locator() + " " + ref.path + " " + ref.guid.str() + " " + assetTypeName(site.expected));
    });
    const std::string prefix = "entity:" + std::to_string(entity) + "/AnimationPlayerComponent.";
    EXPECT_EQ(seen, (std::vector<std::string>{prefix + "clips[0] anim/walk.anim 0123456789abcdef0123456789abcdef animation_clip",
                                              prefix + "clips[1] models/hero.gltf  model"}));
    EXPECT_NE(AssetRefSchema::findRow(AssetRefScope::Component, ComponentType::AnimationPlayerComponent, "clips[1]"), nullptr);

    // a GUID filled in for the model is no change: a sub-clip entry keeps none
    EXPECT_FALSE(AssetRefSchema::forEachAssetRef(registry, [&](AssetRef& ref, const AssetRefSite& site) {
        if (site.field == "clips[1]") ref.guid = Guid::parse("00000000000000000000000000000009");
    }));
    EXPECT_FALSE(registry.findComponent<AnimationPlayerComponent>(entity)->needsLoad);

    // moved files: the .anim takes its new path and GUID, the sub-clip its new model; the player reloads
    EXPECT_TRUE(AssetRefSchema::forEachAssetRef(registry, [&](AssetRef& ref, const AssetRefSite& site) {
        if (site.field == "clips[0]") ref = AssetRef("anim/moved/walk.anim", Guid::parse("00000000000000000000000000000008"));
        if (site.field == "clips[1]") ref.path = "models/moved/hero.gltf";
    }));
    const AnimationPlayerComponent& after = *registry.findComponent<AnimationPlayerComponent>(entity);
    EXPECT_EQ(after.clips[0].clip, "anim/moved/walk.anim");
    EXPECT_EQ(after.clips[0].guid, "00000000000000000000000000000008");
    EXPECT_EQ(after.clips[0].name, "Walk");
    EXPECT_EQ(after.clips[0].wrap, ClipWrapMode::Loop);
    EXPECT_EQ(after.clips[1].clip, "models/moved/hero.gltf#Run");
    EXPECT_EQ(after.clips[1].guid, "");
    EXPECT_TRUE(after.needsLoad);

    // the same entries in a closed scene file (a bare path entry too)
    const YAML::Node root = YAML::Load(R"(
entities:
  - type: Entity
    entity: 12
    name: Hero
    components:
      animationplayer:
        clips:
          - {clip: anim/walk.anim, guid: 0123456789abcdef0123456789abcdef, name: Walk}
          - {clip: "models/hero.gltf#Run"}
          - anim/idle.anim
)");
    std::vector<std::string> found;
    AssetRefSchema::extractDocumentRefs(root, false, [&](const AssetRefFound& ref) {
        found.push_back(ref.site.locator(ref.scope) + " " + ref.ref.path + " " + ref.ref.guid.str() + " " + assetTypeName(ref.site.expected));
    });
    EXPECT_EQ(found, (std::vector<std::string>{
        "entity:12/AnimationPlayerComponent.clips[0] anim/walk.anim 0123456789abcdef0123456789abcdef animation_clip",
        "entity:12/AnimationPlayerComponent.clips[1] models/hero.gltf  model",
        "entity:12/AnimationPlayerComponent.clips[2] anim/idle.anim  animation_clip",
    }));
}

TEST(AssetRefSchema, ExtractsDocumentShapes) {
    const YAML::Node root = YAML::Load(R"(
scene:
  defaultMeshShader: shaders/tint
  defaultMeshShaderGuid: 00000000000000000000000000000001|00000000000000000000000000000002
  postProcessing: {lutTexture: luts/warm.png}
prefabs:
  - {path: prefabs/Lamp.prefab, guid: 00000000000000000000000000000003}
entities:
  - type: Entity
    entity: 12
    name: Root
    components:
      text: {font: [fonts/a.ttf, fonts/b.ttf], fontGuid: [00000000000000000000000000000004, ""]}
    children:
      - type: Entity
        entity: 13
        name: Child
        components:
          prefab: {name: Lamp, path: prefabs/Lamp.prefab, guid: 00000000000000000000000000000003}
        prefabInstance:
          overrides:
            - registryEntity: 1001
              components:
                light:
                  spotMask: {textureType: 2D, source: path, path: textures/m.png, guid: 00000000000000000000000000000005}
)");
    std::vector<std::string> found;
    AssetRefSchema::extractDocumentRefs(root, false, [&](const AssetRefFound& ref) {
        found.push_back(ref.site.locator(ref.scope) + "#" + std::to_string(ref.site.ordinal) + " " + ref.ref.path + " " + ref.ref.guid.str() + " " + ref.entityPath);
    });
    std::sort(found.begin(), found.end());
    EXPECT_EQ(found, (std::vector<std::string>{
        "entity:12/TextComponent.font[0]#0 fonts/a.ttf 00000000000000000000000000000004 Root",
        "entity:12/TextComponent.font[1]#0 fonts/b.ttf  Root",
        "entity:13/PrefabComponent.path#0 prefabs/Lamp.prefab 00000000000000000000000000000003 Root/Child",
        "entity:13/prefabInstance[1001]/LightComponent.spotMask#0 textures/m.png 00000000000000000000000000000005 Root/Child",
        "scene/prefabs[0]#0 prefabs/Lamp.prefab 00000000000000000000000000000003 ",
        "settings/defaultMeshShader#0 shaders/tint.vert 00000000000000000000000000000001 ",
        "settings/defaultMeshShader#1 shaders/tint.frag 00000000000000000000000000000002 ",
        "settings/postProcessing.lutTexture#0 luts/warm.png  ",
    }));
}

// A save registers its file: the index cache is written by the background thread, not by the
// save, and close() writes what is still pending (R23; the worker once took a hash job from
// an empty queue when woken only for the save)
TEST(AssetDatabase, CacheSaveIsDeferredAndFlushedOnClose) {
    AssetTestDir dir;
    assetIdentityWrite(dir.path / "assets/a.png", "a");
    assetIdentityWrite(dir.path / "scenes/Main.scene", "id: 1\nname: Main\nentities: []\n");
    AssetDatabase database;
    database.open(dir.path, "assets");
    database.waitForBackgroundWork();
    const Guid scene = database.getAssetGuid("scenes/Main.scene");
    ASSERT_FALSE(scene.isNull());
    for (int i = 0; i < 20; i++) {
        assetIdentityWrite(dir.path / "scenes/Main.scene", "id: 1\nname: Main\nentities: []\n# save " + std::to_string(i) + "\n");
        database.registerAsset(dir.path / "scenes/Main.scene", scene.str());
    }
    database.waitForBackgroundWork();
    database.close();
    const std::string cache = assetIdentityRead(dir.path / ".jasperengine/assetdb/index.json");
    EXPECT_NE(cache.find(scene.str()), std::string::npos);

    // the cache written on close describes the file as it is: a warm open finds nothing changed
    AssetDatabase again;
    again.open(dir.path, "assets");
    EXPECT_EQ(again.getAssetGuid("scenes/Main.scene"), scene);
    EXPECT_TRUE(again.refresh().empty());
}

// The poll's walk runs on another thread: a scan taken before the database changed is dropped
TEST(AssetDatabase, StaleScanIsDropped) {
    AssetTestDir dir;
    assetIdentityWrite(dir.path / "assets/a.png", "a");
    AssetDatabase database;
    database.setBackgroundHashing(false);
    database.open(dir.path, "assets");
    const AssetDatabase::DiskScan before = database.scanDisk();
    ASSERT_TRUE(before.valid);
    assetIdentityWrite(dir.path / "assets/b.png", "b");
    database.importAssets(dir.path / "assets/b.png");      // the editor imported it meanwhile
    EXPECT_TRUE(database.refresh(before).empty());          // b.png must not come back as removed
    EXPECT_FALSE(database.getAssetGuid("assets/b.png").isNull());
    const AssetDatabase::DiskScan now = database.scanDisk();
    EXPECT_TRUE(database.refresh(now).empty());
}

// An importer's settings written to a sidecar before the asset got its GUID (S45: a texture's Sprite
// Mode set while it was being imported) survive the GUID's write
TEST(AssetDatabase, SettingsWrittenBeforeTheGuidSurvive) {
    AssetTestDir dir;
    assetIdentityWrite(dir.path / "assets/walk.png", "w");
    assetIdentityWrite(dir.path / "assets/walk.png.meta", "metaVersion: 1\nimport:\n  spriteSheet:\n    mode: multiple\n");
    AssetDatabase database;
    database.setBackgroundHashing(false);
    database.open(dir.path, "assets");
    database.importAssets(dir.path / "assets/walk.png");
    EXPECT_FALSE(database.getAssetGuid("assets/walk.png").isNull());
    std::ifstream in(dir.path / "assets/walk.png.meta");
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    EXPECT_NE(text.find("guid:"), std::string::npos) << text;
    EXPECT_NE(text.find("spriteSheet"), std::string::npos) << "the settings are kept: " << text;
    EXPECT_NE(text.find("mode: multiple"), std::string::npos) << text;
}

// ==================================================================== links and hard links (S68)

namespace {

    const char* const LINK_GUID_A = "aaaa0000000011112222333344445555";
    const char* const LINK_GUID_B = "bbbb0000000011112222333344445555";

    std::string prefabText(const std::string& guid, const std::string& name = "Thing") {
        return "guid: " + guid + "\nname: " + name + "\n";
    }

    bool makeDirLink(const fs::path& target, const fs::path& link) {
        std::error_code ec;
        fs::create_directories(link.parent_path(), ec);
        fs::create_directory_symlink(target, link, ec);
        return !ec;
    }

    bool makeFileLink(const fs::path& target, const fs::path& link) {
        std::error_code ec;
        fs::create_symlink(target, link, ec);
        return !ec;
    }

    bool makeHardLink(const fs::path& target, const fs::path& link) {
        std::error_code ec;
        fs::create_hard_link(target, link, ec);
        return !ec;
    }

    // a project with its assets folder, and a place outside it
    struct LinkProject {
        AssetTestDir dir;
        fs::path project = dir.path / "project";
        fs::path outside = dir.path / "outside";
        AssetDatabase database;
        LinkProject() {
            fs::create_directories(project / "assets");
            fs::create_directories(outside);
        }
        void open() {
            database.setBackgroundHashing(false);
            database.open(project, "assets");
        }
    };

    bool tracked(const AssetDatabase& database, const std::string& path) {
        bool found = false;
        database.forEachAsset([&](const AssetDatabase::AssetInfo& info) { found = found || info.path == path; });
        return found;
    }

    bool runningAsRoot() {
#ifdef _WIN32
        return false;
#else
        return ::geteuid() == 0;
#endif
    }

}

// R4: the file reached by a file link or a hard link is that file: no new GUID, nothing written;
// a real copy still gets one
TEST(AssetIdentityLinks, OneFileIsNeverACopy) {
    LinkProject p;
    const fs::path file = p.project / "assets" / "a.prefab";
    assetIdentityWrite(file, prefabText(LINK_GUID_A));
    const std::string bytes = assetIdentityRead(file);
    if (!makeFileLink(file, p.project / "assets" / "sym.prefab")) GTEST_SKIP() << "no symbolic links here";
    ASSERT_TRUE(makeHardLink(file, p.project / "assets" / "hard.prefab"));
    assetIdentityWrite(p.project / "assets" / "copy.prefab", bytes);

    for (int pass = 0; pass < 2; pass++) {
        if (pass == 0) p.open();                // the scan on open
        else {
            p.database.close();
            p.open();                           // and from the cache
        }
        EXPECT_EQ(assetIdentityRead(file), bytes) << "pass " << pass;
        const std::string copied = AssetDatabase::readGuid(p.project / "assets" / "copy.prefab");
        EXPECT_NE(copied, LINK_GUID_A) << "a real copy gets a GUID of its own";
        EXPECT_EQ(p.database.getGuid("assets/a.prefab"), LINK_GUID_A);
        EXPECT_EQ(p.database.getGuid("assets/sym.prefab"), LINK_GUID_A);
        EXPECT_EQ(p.database.getGuid("assets/hard.prefab"), LINK_GUID_A);
        EXPECT_EQ(p.database.getGuid(p.project / "assets" / "hard.prefab"), LINK_GUID_A);
        EXPECT_EQ(p.database.getGuid("assets/copy.prefab"), copied);
        EXPECT_EQ(p.database.getPath(std::string(LINK_GUID_A)), fs::path("assets/a.prefab"));
        EXPECT_FALSE(tracked(p.database, "assets/sym.prefab"));
        EXPECT_FALSE(tracked(p.database, "assets/hard.prefab"));
    }

    // made while the project is open: the refresh and an import decide the same
    const fs::path other = p.project / "assets" / "b.prefab";
    assetIdentityWrite(other, prefabText(LINK_GUID_B));
    ASSERT_TRUE(makeHardLink(other, p.project / "assets" / "bhard.prefab"));
    p.database.refresh();
    EXPECT_EQ(p.database.getGuid("assets/bhard.prefab"), LINK_GUID_B);
    EXPECT_EQ(p.database.getPath(std::string(LINK_GUID_B)), fs::path("assets/b.prefab")) << "the path tracked first stays the asset's";
    EXPECT_EQ(AssetDatabase::readGuid(other), LINK_GUID_B);
    EXPECT_TRUE(p.database.refresh().empty()) << "and the next refresh has nothing to say";

    ASSERT_TRUE(makeHardLink(other, p.project / "assets" / "bhard2.prefab"));
    p.database.importAssets("assets/bhard2.prefab");
    EXPECT_EQ(AssetDatabase::readGuid(other), LINK_GUID_B);
    EXPECT_EQ(p.database.getPath(std::string(LINK_GUID_B)), fs::path("assets/b.prefab"));

    // a save by the hard link's path keeps the asset where it is
    p.database.registerAsset("assets/bhard.prefab", LINK_GUID_B);
    EXPECT_EQ(p.database.getPath(std::string(LINK_GUID_B)), fs::path("assets/b.prefab"));
}

// R4: a sidecar asset's hard link is no asset of its own: no second meta, the same GUID. Written
// without a meta it never gets a new identity.
TEST(AssetIdentityLinks, HardLinkOfASidecarAssetGetsNoMeta) {
    LinkProject p;
    const fs::path file = p.project / "assets" / "tile.png";
    assetIdentityWrite(file, "not really a png");
    p.open();
    const std::string guid = p.database.getGuid("assets/tile.png");
    ASSERT_FALSE(guid.empty());
    if (!makeHardLink(file, p.project / "assets" / "tile2.png")) GTEST_SKIP() << "no hard links here";
    p.database.refresh();
    EXPECT_EQ(p.database.getGuid("assets/tile2.png"), guid);
    EXPECT_FALSE(fs::exists(p.project / "assets" / "tile2.png.meta"));
    p.database.close();
    p.open();
    EXPECT_EQ(p.database.getGuid("assets/tile2.png"), guid);
    EXPECT_EQ(p.database.getPath(guid), fs::path("assets/tile.png"));
    EXPECT_FALSE(fs::exists(p.project / "assets" / "tile2.png.meta"));
}

// R5: one asset, one path. A link to a project folder: lookups through it answer with the real path
// (no entries, no metas under it, no file system call needed), and a real copy made through it is a copy.
TEST(AssetIdentityLinks, LinkToAProjectFolderIsOneAssetUnderTwoNames) {
    LinkProject p;
    assetIdentityWrite(p.project / "assets" / "real" / "a.prefab", prefabText(LINK_GUID_A));
    assetIdentityWrite(p.project / "assets" / "real" / "tile.png", "png");
    if (!makeDirLink(p.project / "assets" / "real", p.project / "assets" / "alias")) GTEST_SKIP() << "no symbolic links here";
    p.open();
    const std::string tile = p.database.getGuid("assets/real/tile.png");
    ASSERT_FALSE(tile.empty());

    EXPECT_EQ(p.database.getGuid("assets/alias/a.prefab"), LINK_GUID_A);
    EXPECT_EQ(p.database.getGuid(p.project / "assets" / "alias" / "a.prefab"), LINK_GUID_A);
    EXPECT_EQ(p.database.getGuid("assets/alias/tile.png"), tile);
    EXPECT_EQ(p.database.toRelative("assets/alias/tile.png"), fs::path("assets/real/tile.png"));
    EXPECT_EQ(p.database.lookupPath("assets/alias/tile.png").path, "assets/real/tile.png");
    const AssetDatabase::Resolution byHint = p.database.resolve(Guid(), "assets/alias/tile.png", AssetType::Texture, true, true);
    EXPECT_EQ(byHint.path, "assets/real/tile.png") << "a reference made by the alias stores the real path";
    size_t count = 0;
    p.database.forEachAsset([&](const AssetDatabase::AssetInfo& info) {
        EXPECT_EQ(info.path.find("alias"), std::string::npos) << info.path;
        count++;
    });
    EXPECT_EQ(count, 2u);

    // a real copy made through the link is a new asset, at its real path
    fs::copy_file(p.project / "assets" / "real" / "a.prefab", p.project / "assets" / "alias" / "c.prefab");
    p.database.refresh();
    const std::string copied = AssetDatabase::readGuid(p.project / "assets" / "real" / "c.prefab");
    EXPECT_NE(copied, LINK_GUID_A);
    EXPECT_EQ(p.database.getPath(copied), fs::path("assets/real/c.prefab"));
    EXPECT_EQ(p.database.getGuid("assets/alias/c.prefab"), copied);
    EXPECT_EQ(AssetDatabase::readGuid(p.project / "assets" / "real" / "a.prefab"), LINK_GUID_A);

    // the link itself deleted or moved: what it leads to stays
    fs::rename(p.project / "assets" / "alias", p.project / "assets" / "alias2");
    EXPECT_TRUE(p.database.moveAssets("assets/alias", "assets/alias2").empty());
    EXPECT_EQ(p.database.getGuid("assets/alias2/a.prefab"), LINK_GUID_A);
    EXPECT_EQ(p.database.getPath(std::string(LINK_GUID_A)), fs::path("assets/real/a.prefab"));
    fs::remove(p.project / "assets" / "alias2");
    EXPECT_TRUE(p.database.removeAssets("assets/alias2").empty());
    EXPECT_EQ(p.database.getPath(std::string(LINK_GUID_A)), fs::path("assets/real/a.prefab"));
    EXPECT_TRUE(p.database.getGuid("assets/alias2/a.prefab").empty());
    EXPECT_TRUE(p.database.refresh().empty());
}

// R6: a folder moved and linked at its old name is a move: the files keep their bytes and GUIDs, the
// change says Moved, so references keep finding them; moved back, the same
TEST(AssetIdentityLinks, FolderMovedBehindALinkIsAMove) {
    LinkProject p;
    const fs::path old = p.project / "assets" / "kit";
    const fs::path moved = p.project / "assets" / "kit_real";
    assetIdentityWrite(old / "a.prefab", prefabText(LINK_GUID_A));
    assetIdentityWrite(old / "tile.png", "png");
    p.open();
    const std::string tile = p.database.getGuid("assets/kit/tile.png");
    const std::string prefabBytes = assetIdentityRead(old / "a.prefab"), metaBytes = assetIdentityRead(old / "tile.png.meta");

    fs::rename(old, moved);
    if (!makeDirLink(moved, old)) GTEST_SKIP() << "no symbolic links here";
    std::map<std::string, std::string> movedFrom;
    for (const AssetDatabase::Change& change : p.database.refresh()) {
        EXPECT_EQ(change.type, AssetDatabase::Change::Type::Moved) << change.path;
        movedFrom[change.path.generic_string()] = change.oldPath.generic_string();
    }
    EXPECT_EQ(movedFrom["assets/kit_real/a.prefab"], "assets/kit/a.prefab");
    EXPECT_EQ(movedFrom["assets/kit_real/tile.png"], "assets/kit/tile.png");
    EXPECT_EQ(assetIdentityRead(moved / "a.prefab"), prefabBytes);
    EXPECT_EQ(assetIdentityRead(moved / "tile.png.meta"), metaBytes);
    EXPECT_EQ(p.database.getGuid("assets/kit_real/a.prefab"), LINK_GUID_A);
    EXPECT_EQ(p.database.getGuid("assets/kit/a.prefab"), LINK_GUID_A);
    EXPECT_EQ(p.database.getPath(tile), fs::path("assets/kit_real/tile.png"));
    EXPECT_EQ(p.database.resolve(Guid::parse(tile), "assets/kit/tile.png", AssetType::Texture, true).path, "assets/kit_real/tile.png");

    p.database.close();
    p.open();
    EXPECT_EQ(p.database.getPath(tile), fs::path("assets/kit_real/tile.png"));
    EXPECT_EQ(assetIdentityRead(moved / "a.prefab"), prefabBytes);

    fs::remove(old);
    fs::rename(moved, old);
    p.database.refresh();
    EXPECT_EQ(p.database.getPath(tile), fs::path("assets/kit/tile.png"));
    EXPECT_EQ(assetIdentityRead(old / "a.prefab"), prefabBytes);
}

// R7: a link out of the project is a project folder: indexed by the project path, metas beside the
// files, the nested links followed, cycles and a link to a folder holding the project ended
TEST(AssetIdentityLinks, LinkOutOfTheProjectIsAProjectFolder) {
    LinkProject p;
    const fs::path shared = p.outside / "shared";
    assetIdentityWrite(shared / "tile.png", "png");
    assetIdentityWrite(shared / "sub" / "a.prefab", prefabText(LINK_GUID_A));
    assetIdentityWrite(p.outside / "extra" / "more.json", "{}");
    assetIdentityWrite(p.outside / "single.png", "single");
    if (!makeDirLink(shared, p.project / "assets" / "shared")) GTEST_SKIP() << "no symbolic links here";
    ASSERT_TRUE(makeDirLink(p.outside / "extra", shared / "more"));
    ASSERT_TRUE(makeDirLink(shared, shared / "loop"));             // leads to the folder it is in
    ASSERT_TRUE(makeDirLink(shared / "sub", shared / "sub" / "self"));
    ASSERT_TRUE(makeDirLink(p.project, p.project / "assets" / "up"));   // leads to the project
    ASSERT_TRUE(makeDirLink(p.dir.path, shared / "above"));        // leads to what holds both
    ASSERT_TRUE(makeDirLink(p.outside / "nowhere", p.project / "assets" / "broken"));
    ASSERT_TRUE(makeFileLink(p.outside / "single.png", p.project / "assets" / "single.png"));
    p.open();

    const std::string tile = p.database.getGuid("assets/shared/tile.png");
    ASSERT_FALSE(tile.empty());
    EXPECT_TRUE(fs::is_regular_file(shared / "tile.png.meta")) << "the meta lies beside the file";
    EXPECT_EQ(p.database.getGuid("assets/shared/sub/a.prefab"), LINK_GUID_A);
    EXPECT_FALSE(p.database.getGuid("assets/shared/more/more.json").empty()) << "a link inside a linked folder";
    EXPECT_TRUE(fs::is_regular_file(p.outside / "extra" / "more.json.meta"));
    EXPECT_FALSE(p.database.getGuid("assets/single.png").empty());
    EXPECT_TRUE(fs::is_regular_file(p.project / "assets" / "single.png.meta")) << "a linked file's meta lies beside its project path";
    EXPECT_EQ(p.database.getPath(tile), fs::path("assets/shared/tile.png"));
    EXPECT_EQ(p.database.getGuid(p.project / "assets" / "shared" / "tile.png"), tile);
    EXPECT_EQ(p.database.getGuid(shared / "tile.png"), tile) << "its real path names it too";
    EXPECT_EQ(p.database.getGuid("assets/shared/loop/loop/tile.png"), tile) << "the path through the cycle names the same asset";
    p.database.forEachAsset([&](const AssetDatabase::AssetInfo& info) {
        EXPECT_EQ(info.path.find("/loop"), std::string::npos) << info.path;
        EXPECT_EQ(info.path.find("/self"), std::string::npos) << info.path;
        EXPECT_NE(info.path.rfind("assets/up", 0), 0u) << info.path;
        EXPECT_EQ(info.path.find(".."), std::string::npos) << info.path;
    });
    EXPECT_EQ(p.database.getOrphanMetas().size(), 0u);

    // the same on the next session, from the metas
    const std::string meta = assetIdentityRead(shared / "tile.png.meta");
    p.database.close();
    p.open();
    EXPECT_EQ(p.database.getGuid("assets/shared/tile.png"), tile);
    EXPECT_EQ(assetIdentityRead(shared / "tile.png.meta"), meta);
    EXPECT_TRUE(p.database.refresh().empty()) << "the walk of a linked folder finds it as it is";

    // two names for one outside folder: one asset, at the first name in path order
    ASSERT_TRUE(makeDirLink(shared, p.project / "assets" / "zshared"));
    p.database.refresh();
    EXPECT_EQ(p.database.getPath(tile), fs::path("assets/shared/tile.png"));
    EXPECT_EQ(p.database.getGuid("assets/zshared/tile.png"), tile);

    // a change seen through the link
    assetIdentityWrite(shared / "tile.png", "another png");
    touchLater(shared / "tile.png");
    bool modified = false;
    for (const AssetDatabase::Change& change : p.database.refresh()) {
        modified = modified || (change.type == AssetDatabase::Change::Type::Modified && change.path == fs::path("assets/shared/tile.png"));
    }
    EXPECT_TRUE(modified);

    // the link removed: its assets leave the project, the target's files stay
    fs::remove(p.project / "assets" / "shared");
    fs::remove(p.project / "assets" / "zshared");
    p.database.refresh();
    EXPECT_TRUE(p.database.getGuid("assets/shared/tile.png").empty());
    EXPECT_TRUE(fs::is_regular_file(shared / "tile.png.meta"));
}

// R7: bounded: the walk through links stops at its limit, with what it reached kept
TEST(AssetIdentityLinks, WalkThroughLinksIsBounded) {
    LinkProject p;
    for (int i = 0; i < 40; i++) assetIdentityWrite(p.outside / "big" / ("f" + std::to_string(i) + ".txt"), "x");
    if (!makeDirLink(p.outside / "big", p.project / "assets" / "big")) GTEST_SKIP() << "no symbolic links here";
    assetIdentityWrite(p.project / "assets" / "own.txt", "mine");
    {
        const jasperengine::editor::test::LinkedEntryLimit limit(10);
        p.open();
    }
    size_t linked = 0;
    p.database.forEachAsset([&](const AssetDatabase::AssetInfo& info) {
        if (info.path.rfind("assets/big/", 0) == 0) linked++;
    });
    EXPECT_LE(linked, 10u);
    EXPECT_FALSE(p.database.getGuid("assets/own.txt").empty());
}

// R7: a read-only target is reported, not a failure: the assets work with stable GUIDs, nothing is
// tried again by every refresh. (As root, who writes through a read-only folder, a folder at the
// meta's name makes the write fail the same way.)
TEST(AssetIdentityLinks, ReadOnlyTargetIsReported) {
    LinkProject p;
    const fs::path shared = p.outside / "shared";
    assetIdentityWrite(shared / "tile.png", "png");
    if (!makeDirLink(shared, p.project / "assets" / "shared")) GTEST_SKIP() << "no symbolic links here";
    // root ignores the folder's permissions, and on Windows fs::permissions only sets the read-only
    // attribute, which doesn't refuse a new file in a folder: a folder at the .meta's name blocks it
#ifdef _WIN32
    const bool blockByFolder = true;
#else
    const bool blockByFolder = runningAsRoot();
#endif
    if (blockByFolder) {
        fs::create_directories(shared / "tile.png.meta" / "blocker");
    } else {
        fs::permissions(shared, fs::perms::owner_read | fs::perms::owner_exec);
    }
    struct Restore {
        fs::path folder;
        ~Restore() {
            std::error_code ec;
            fs::permissions(folder, fs::perms::owner_all, ec);
        }
    } restore{shared};
    p.open();
    const std::string guid = p.database.getGuid("assets/shared/tile.png");
    EXPECT_EQ(guid, AssetDatabase::legacyGuid("assets/shared/tile.png")) << "derived from its path: the same next session";
    EXPECT_FALSE(fs::is_regular_file(shared / "tile.png.meta"));
    EXPECT_EQ(p.database.getReadOnlyLinkedAssets(), std::vector<std::string>{"assets/shared/tile.png"});
    EXPECT_TRUE(p.database.refresh().empty()) << "no write tried again, no change reported";

    p.database.close();
    p.open();
    EXPECT_EQ(p.database.getGuid("assets/shared/tile.png"), guid);
    EXPECT_EQ(p.database.getReadOnlyLinkedAssets().size(), 1u);

    // writable again: the identity lands beside the file and the report goes
    if (blockByFolder) {
        fs::remove_all(shared / "tile.png.meta");
    } else {
        fs::permissions(shared, fs::perms::owner_all);
    }
    p.database.close();
    p.open();
    EXPECT_EQ(p.database.getGuid("assets/shared/tile.png"), guid);
    EXPECT_TRUE(fs::is_regular_file(shared / "tile.png.meta"));
    EXPECT_TRUE(p.database.getReadOnlyLinkedAssets().empty());
}

// A link out of the project that is not under the assets root is a plain folder of the disk: not walked,
// and nothing written there, even when an import names a file behind it
TEST(AssetIdentityLinks, LinkOutsideTheAssetRootIsNotScanned) {
    LinkProject p;
    assetIdentityWrite(p.outside / "tile.png", "png");
    if (!makeDirLink(p.outside, p.project / "lib")) GTEST_SKIP() << "no symbolic links here";
    p.open();
    EXPECT_FALSE(fs::exists(p.outside / "tile.png.meta"));
    EXPECT_TRUE(p.database.getGuid("lib/tile.png").empty());
    EXPECT_TRUE(p.database.refresh().empty());
    EXPECT_TRUE(p.database.importAssets("lib/tile.png").empty());
    EXPECT_TRUE(p.database.importAssets("lib").empty());
    EXPECT_FALSE(fs::exists(p.outside / "tile.png.meta"));
    EXPECT_FALSE(p.database.allowsWritesAt(p.project / "lib" / "tile.png"));
    EXPECT_TRUE(p.database.allowsWritesAt(p.project / "assets" / "tile.png"));

    // the same link under the assets root is what the user linked in
    ASSERT_TRUE(makeDirLink(p.outside, p.project / "assets" / "lib"));
    p.database.refresh();
    EXPECT_FALSE(p.database.getGuid("assets/lib/tile.png").empty());
    EXPECT_TRUE(fs::is_regular_file(p.outside / "tile.png.meta"));
}

// A pinned root swapped for a link: not read, not written, whichever operation comes; back, it works
TEST(AssetIdentityLinks, RootSwappedForALinkIsNotFollowed) {
    LinkProject p;
    assetIdentityWrite(p.outside / "tile.png", "png");
    assetIdentityWrite(p.project / "assets" / "own.png", "own");
    const fs::path root = p.project / "assets";
    p.database.setPinnedRoots({{root, safewrite::resolvedPath(root)}}, fs::path());
    p.open();
    const std::string own = p.database.getGuid("assets/own.png");
    ASSERT_FALSE(own.empty());

    fs::rename(root, p.project / "assets_moved");
    if (!makeDirLink(p.outside, root)) GTEST_SKIP() << "no symbolic links here";
    p.database.refresh();
    EXPECT_TRUE(p.database.getGuid("assets/tile.png").empty());
    p.database.importAssets("assets/tile.png");
    p.database.importAssets("assets");
    p.database.registerAsset("assets/tile.png", LINK_GUID_A);
    EXPECT_FALSE(fs::exists(p.outside / "tile.png.meta")) << "nothing written through the swapped root";
    EXPECT_FALSE(p.database.allowsWritesAt(root / "tile.png"));

    p.database.close();
    p.open();
    EXPECT_FALSE(fs::exists(p.outside / "tile.png.meta")) << "nor by the scan on open";
    EXPECT_TRUE(p.database.getGuid("assets/tile.png").empty());

    fs::remove(root);
    fs::rename(p.project / "assets_moved", root);
    p.database.refresh();
    EXPECT_EQ(p.database.getGuid("assets/own.png"), own);
    EXPECT_TRUE(p.database.allowsWritesAt(root / "tile.png"));

    // a root that was a link when it was pinned stays followed
    const fs::path linked = p.dir.path / "linked_project";
    fs::create_directories(linked);
    assetIdentityWrite(p.outside / "second" / "b.png", "png");
    ASSERT_TRUE(makeDirLink(p.outside / "second", linked / "assets"));
    AssetDatabase other;
    other.setBackgroundHashing(false);
    other.setPinnedRoots({{linked / "assets", safewrite::resolvedPath(linked / "assets")}}, fs::path());
    other.open(linked, "assets");
    EXPECT_FALSE(other.getGuid("assets/b.png").empty());
    EXPECT_TRUE(fs::is_regular_file(p.outside / "second" / "b.png.meta"));
}

// R8: a project without links: no table, keys as written, no change
TEST(AssetIdentityLinks, NoLinksChangeNothing) {
    LinkProject p;
    assetIdentityWrite(p.project / "assets" / "a.prefab", prefabText(LINK_GUID_A));
    assetIdentityWrite(p.project / "assets" / "tile.png", "png");
    p.open();
    EXPECT_TRUE(p.database.getLinkedOutTargets().empty());
    EXPECT_EQ(p.database.toRelative("assets/nothing/../tile.png"), fs::path("assets/tile.png"));
    EXPECT_EQ(p.database.toRelative(p.project / "assets" / "tile.png"), fs::path("assets/tile.png"));
    EXPECT_EQ(p.database.getReadOnlyLinkedAssets().size(), 0u);
    EXPECT_TRUE(p.database.refresh().empty());
    // (what a real copy does is in OneFileIsNeverACopy; the cache keeps the format it had)
    EXPECT_TRUE(fs::is_regular_file(p.project / ".jasperengine" / "assetdb" / "index.json"));
}

}  // namespace asset_AssetIdentityTest_cpp
