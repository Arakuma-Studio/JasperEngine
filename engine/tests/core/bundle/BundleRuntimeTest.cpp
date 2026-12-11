// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A game's bundles at run time (docs/specs/content-bundles.md R15 to R19, R25, R26, R28, R30,
// R34, R42, R48, R54, R66): the build is a content pack holding the embedded bundles' files and
// manifests, as a player build ships them; the bundle files are written into a folder that
// stands in for data://bundles/. Every read goes through ContentFiles, as the engine's readers do.

#include <gtest/gtest.h>

#include "asset/AssetMap.h"
#include "audio/AudioImport.h"
#include "bundle/BundleCatalog.h"
#include "bundle/BundleCatalogFile.h"
#include "bundle/BundleRuntime.h"
#include "bundle/BundleState.h"
#include "bundle/Bundles.h"
#include "io/ContentFiles.h"
#include "io/ResourcePack.h"
#include "io/watch/FileWatcher.h"
#include "localization/Localization.h"
#include "script/DataAsset.h"
#include "script/LuaContentViews.h"
#include "texture/CookedTextures.h"
#include "thread/MainThreadQueue.h"

#include "TempDir.h"
#include "TestSystem.h"
#include "TestBundle.h"
#include "TestPack.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace BundleRuntimeTest_cpp {

using namespace jasperengine;
using namespace jasperengine::bundle;
using testsupport::TestBundleFile;
using testsupport::TestBundleSpec;

namespace {

    class BundleRuntimeTest : public ::testing::Test {
    protected:
        test::TempDir dir;
        std::unique_ptr<testsupport::ScopedContentPack> build;
        Ed25519Seed seed = testsupport::testSeed(7);
        std::vector<player::GameScene> registeredScenes;
        std::vector<player::GamePrefab> registeredPrefabs;

        std::filesystem::path folder() const { return dir.path() / "bundles"; }

        void SetUp() override {
            std::filesystem::create_directories(folder());
        }

        void TearDown() override {
            BundleRuntime::end();
            build.reset();
        }

        // the build: the base bundle embedded with `files`, which it holds all of
        void makeBuild(const std::map<std::string, std::string>& files) {
            makeBuild(files, baseManifest());
        }

        void makeBuild(const std::map<std::string, std::string>& files, BundleManifest base) {
            testsupport::TestEmbedded embedded;
            std::vector<std::string> held;
            for (const auto& [path, data] : files) held.push_back(path);
            embedded.manifests.push_back(std::move(base));
            embedded.heldPaths.push_back(held);
            build.reset();
            build = std::make_unique<testsupport::ScopedContentPack>(
                testsupport::embeddedContent(embedded, files, {ed25519PublicKey(seed)}, 100));
        }

        static BundleManifest baseManifest(uint64_t stamp = 100) {
            BundleManifest manifest = testsupport::testManifest("base", stamp);
            manifest.startScene = 1;
            manifest.scenes.push_back({1, "Menu", "scenes/1.jscn", {1}, {1}});
            manifest.settings = nlohmann::json::object();
            return manifest;
        }

        static PlayerCapabilities capabilities() {
            PlayerCapabilities out;
            out.contentMajor = 1;
            out.platform = "linux";
            out.shaderLanguage = "glsl410";
            out.textureFamilies = {"desktop"};
            return out;
        }

        BundleStart startBundles(bool allowUnsigned = false) {
            BundleStartOptions options;
            options.folder = folder();
            options.capabilities = capabilities();
            options.engineHooks = false;
            options.allowUnsigned = allowUnsigned;
            options.localization = "l10n/manifest.json";
            options.registerContent = [this](const std::vector<player::GameScene>& scenes, const std::vector<player::GamePrefab>& prefabs) {
                registeredScenes.insert(registeredScenes.end(), scenes.begin(), scenes.end());
                registeredPrefabs.insert(registeredPrefabs.end(), prefabs.begin(), prefabs.end());
            };
            return BundleRuntime::start(options);
        }

        BundleStart restart(bool allowUnsigned = false) {
            BundleRuntime::end();
            return startBundles(allowUnsigned);
        }

        TestBundleSpec spec(const std::string& name, uint64_t stamp, std::vector<TestBundleFile> files) const {
            TestBundleSpec out;
            out.manifest = testsupport::testManifest(name, stamp);
            out.files = std::move(files);
            out.signer = seed;
            return out;
        }

        testsupport::TestBundle writeBundle(const std::string& fileName, TestBundleSpec bundle) const {
            testsupport::TestBundle made = testsupport::makeTestBundle(std::move(bundle));
            EXPECT_TRUE(testsupport::writeTestFile(folder() / fileName, made.bytes));
            return made;
        }

        static std::string content(const std::string& path) {
            std::vector<unsigned char> bytes;
            if (!ContentFiles::read(path, bytes)) return "<unreadable>";
            return std::string(bytes.begin(), bytes.end());
        }

        static std::string statusOf(const std::string& name) {
            const std::optional<BundleInfo> found = Bundles::get(name);
            return found ? found->status : "<unknown>";
        }

        // the status of the file of that name in Bundles.list()
        static std::string fileStatus(const std::string& name, int64_t stamp) {
            for (const BundleInfo& info : Bundles::list())
                if (info.name == name && info.stamp == stamp && info.source == "file") return info.status;
            return "<unknown>";
        }

        void flipByte(const std::string& fileName, uint64_t offset) const {
            std::fstream file(folder() / fileName, std::ios::in | std::ios::out | std::ios::binary);
            ASSERT_TRUE(file.good());
            file.seekg(static_cast<std::streamoff>(offset));
            char byte = 0;
            file.read(&byte, 1);
            byte = static_cast<char>(byte ^ 0x5A);
            file.seekp(static_cast<std::streamoff>(offset));
            file.write(&byte, 1);
        }
    };

    std::string readText(const std::filesystem::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }

}

// R34: a build without bundles/index.json runs no bundle code: no folder is read, no state is
// written, no layer or Lua view is installed, the content generation stays, every read is the build's
TEST_F(BundleRuntimeTest, ABuildWithoutABundleIndexDoesNothing) {
    testsupport::ScopedContentPack plain(testsupport::ScopedContentPack::Files{{"assets/menu.txt", "build"}});
    writeBundle("alpha.jbundle", spec("alpha", 200, {{"assets/menu.txt", "bundle"}}));
    const uint64_t generation = ContentFiles::generation();
    test::TestSystem::get().backupExclusions.clear();

    const BundleStart started = startBundles();

    EXPECT_FALSE(started.active);
    EXPECT_TRUE(test::TestSystem::get().backupExclusions.empty()) << "no folder is touched for the backups";
    EXPECT_FALSE(Bundles::enabled());
    EXPECT_FALSE(BundleRuntime::active());
    EXPECT_EQ(ResourcePack::contentLayer(), nullptr);
    EXPECT_EQ(luaContentViews(), nullptr);
    EXPECT_EQ(ContentFiles::generation(), generation);
    EXPECT_TRUE(Bundles::list().empty());
    EXPECT_FALSE(std::filesystem::exists(folder() / kStateFileName));
    EXPECT_EQ(content("asset://menu.txt"), "build");
    EXPECT_EQ(Bundles::mountNow("data://bundles/alpha.jbundle", {}).error.code, "not_available");
}

// R15, R28, R46: each file is verified at every start; what fails is not a candidate and says why
TEST_F(BundleRuntimeTest, FilesAreVerifiedAtEveryStart) {
    makeBuild({{"assets/menu.txt", "embedded"}});
    writeBundle("alpha.jbundle", spec("alpha", 200, {{"assets/alpha.txt", "alpha"}}));
    TestBundleSpec unsigned_ = spec("beta", 200, {{"assets/beta.txt", "beta"}});
    unsigned_.signer.reset();
    writeBundle("beta.jbundle", unsigned_);
    const testsupport::TestBundle tampered = writeBundle("gamma.jbundle", spec("gamma", 200, {{"assets/gamma.txt", "gamma"}}));
    // a byte of the envelope (the build stamp), which the signature covers
    flipByte("gamma.jbundle", BundlePack::HEADER_BYTES);
    TestBundleSpec otherKey = spec("delta", 200, {{"assets/delta.txt", "delta"}});
    otherKey.signer = testsupport::testSeed(9);
    writeBundle("delta.jbundle", otherKey);
    TestBundleSpec android = spec("epsilon", 200, {{"assets/epsilon.txt", "epsilon"}});
    android.manifest.platform = "android";
    writeBundle("epsilon.jbundle", android);
    TestBundleSpec newer = spec("zeta", 200, {{"assets/zeta.txt", "zeta"}});
    newer.editManifest = [](nlohmann::json& json) { json["schemaVersion"] = BundleManifest::SCHEMA_MAJOR + 1; };
    writeBundle("zeta.jbundle", newer);
    const testsupport::TestBundle good = testsupport::makeTestBundle(spec("eta", 200, {{"assets/eta.txt", "eta"}}));
    ASSERT_TRUE(testsupport::writeTestFile(folder() / "eta.jbundle", std::vector<uint8_t>(good.bytes.begin(), good.bytes.begin() + 40)));

    ASSERT_TRUE(startBundles().active);
    EXPECT_EQ(statusOf("alpha"), "active");
    EXPECT_EQ(content("asset://alpha.txt"), "alpha");
    EXPECT_EQ(statusOf("beta"), "bad_signature");
    EXPECT_NE(Bundles::get("beta")->reason.find("--allow-unsigned-bundles"), std::string::npos) << Bundles::get("beta")->reason;
    EXPECT_EQ(content("asset://beta.txt"), "<unreadable>");
    EXPECT_EQ(statusOf("gamma"), "bad_signature");
    EXPECT_EQ(statusOf("delta"), "bad_signature");
    EXPECT_EQ(statusOf("epsilon"), "wrong_platform");
    EXPECT_EQ(statusOf("zeta"), "needs_app_update");
    EXPECT_EQ(fileStatus("eta.jbundle", 0), "corrupt");
    EXPECT_EQ(statusOf("base"), "active");

    // a Development Build started with --allow-unsigned-bundles takes the unsigned one
    restart(true);
    EXPECT_EQ(statusOf("beta"), "active");
    EXPECT_EQ(content("asset://beta.txt"), "beta");

    // a file changed between two starts is refused at the second (nothing is cached)
    flipByte("alpha.jbundle", BundlePack::HEADER_BYTES);
    restart();
    EXPECT_EQ(statusOf("alpha"), "bad_signature");
    EXPECT_EQ(content("asset://alpha.txt"), "<unreadable>");
    (void)tampered;
}

// R32: a game with bundles keeps data://bundles/ out of the device's backups (Apple's storage
// guidelines: content the game can download again is not backed up), at every start, before a
// file of it is there
TEST_F(BundleRuntimeTest, TheBundlesFolderIsKeptOutOfBackups) {
    makeBuild({{"assets/menu.txt", "embedded"}});
    test::TestSystem::get().backupExclusions.clear();

    ASSERT_TRUE(startBundles().active);
    restart();

    const std::vector<std::string> expected(2, watch::pathToUtf8(folder()));
    EXPECT_EQ(test::TestSystem::get().backupExclusions, expected);
}

// R16: the copy of the newer build serves a path, whatever order the files come in
TEST_F(BundleRuntimeTest, TheNewestCopyOfAPathServesItInEitherOrder) {
    makeBuild({{"assets/shared.txt", "embedded"}});
    writeBundle("a-first.jbundle", spec("one", 200, {{"assets/shared.txt", "one", true}}));
    writeBundle("z-last.jbundle", spec("two", 300, {{"assets/shared.txt", "two"}}));
    startBundles();
    EXPECT_EQ(content("asset://shared.txt"), "two");

    writeBundle("a-first.jbundle", spec("one", 400, {{"assets/shared.txt", "one", true}}));
    restart();
    EXPECT_EQ(content("asset://shared.txt"), "one");
    uint64_t size = 0;
    ASSERT_TRUE(ContentFiles::size("asset://shared.txt", size));
    EXPECT_EQ(size, 3u);
    EXPECT_TRUE(ContentFiles::exists("asset://shared.txt"));
}

// R15, R17, R18: a newer base file replaces the embedded menu, its settings and scenes apply; an
// older one is superseded and the build's copy stays
TEST_F(BundleRuntimeTest, ANewerBaseFileReplacesTheEmbeddedOneAndAnOlderOneIsIgnored) {
    makeBuild({{"assets/menu.txt", "embedded"}, {"scenes/1.jscn", "scene"}});
    TestBundleSpec older = spec("base", 50, {{"assets/menu.txt", "older"}, {"scenes/1.jscn", "older scene"}});
    older.manifest = baseManifest(50);
    writeBundle("base-old.jbundle", older);
    BundleStart started = startBundles();
    EXPECT_EQ(content("asset://menu.txt"), "embedded");
    EXPECT_EQ(fileStatus("base", 50), "superseded");
    EXPECT_TRUE(started.settings.is_null()) << "the embedded base's settings are game.json's";
    EXPECT_TRUE(started.scenes.empty());
    EXPECT_EQ(started.startScene, 1u);

    TestBundleSpec newer = spec("base", 500, {{"assets/menu.txt", "newer"}, {"scenes/1.jscn", "newer scene"}});
    newer.manifest = baseManifest(500);
    newer.manifest.settings = nlohmann::json{{"title", "Newer"}};
    writeBundle("base-new.jbundle", newer);
    started = restart();
    EXPECT_EQ(content("asset://menu.txt"), "newer");
    EXPECT_EQ(content("content://scenes/1.jscn"), "newer scene");
    EXPECT_EQ(fileStatus("base", 500), "active");
    EXPECT_EQ(started.settings.value("title", std::string()), "Newer");
    ASSERT_EQ(started.scenes.size(), 1u);
    EXPECT_EQ(started.scenes[0].name, "Menu");
}

// R26: a folder lists the union of what the build and the active bundles hold, each name once
TEST_F(BundleRuntimeTest, AFolderListsEveryActiveBundlesEntries) {
    makeBuild({{"assets/dir/a.txt", "a"}, {"assets/dir/both.txt", "build"}});
    writeBundle("extra.jbundle", spec("extra", 200, {{"assets/dir/b.txt", "b"}, {"assets/dir/both.txt", "bundle"}, {"assets/dir/sub/c.txt", "c"}}));
    startBundles();
    std::vector<ContentFiles::Entry> entries;
    ASSERT_TRUE(ContentFiles::list("asset://dir", entries));
    std::vector<std::string> names;
    for (const ContentFiles::Entry& entry : entries) names.push_back(entry.name + (entry.folder ? "/" : ""));
    EXPECT_EQ(names, (std::vector<std::string>{"a.txt", "b.txt", "both.txt", "sub/"}));
    EXPECT_EQ(content("asset://dir/both.txt"), "bundle");
}

// R26: the indexes read once are merged over the active bundles, the newest entry winning per key
TEST_F(BundleRuntimeTest, IndexesAreMergedOverTheActiveBundles) {
    CookedTextures::setProvider(nullptr, "");
    CookedTextures::reset();
    DataAsset::setIndexProvider(nullptr);
    const AssetMap::Resolver* resolver = AssetMap::getResolver();
    AssetMap::setResolver(nullptr);
    AssetMap::reset();

    auto textures = [](int width, const char* only) {
        return nlohmann::json{{"textures", {{"both.png", {{"file", "both.ktx2"}, {"width", width}}}, {only, {{"file", "x.ktx2"}, {"width", 1}}}}}}.dump();
    };
    auto dataAssets = [](const char* only, const char* module) {
        DataAsset::Index index;
        index.classes[only].module = std::string(only) + ".lua";
        index.classes["Both"].module = module;
        return DataAsset::encodeIndex(index);
    };
    auto audio = [](const char* only, double gain) {
        return nlohmann::json{{"format", AudioImportTable::FORMAT}, {"version", 1},
                              {"clips", {{"both.wav", {{"gain_db", gain}}}, {only, {{"gain_db", -1.0}}}}}}.dump();
    };
    const Guid baseGuid = Guid::parse("11111111111111111111111111111111");
    const Guid bothGuid = Guid::parse("22222222222222222222222222222222");
    const Guid bonusGuid = Guid::parse("33333333333333333333333333333333");
    auto assetMap = [&](const Guid& only, const char* onlyPath, const char* bothPath) {
        const std::vector<uint8_t> bytes = AssetMap::encode({{only, AssetType::Unknown, false, onlyPath}, {bothGuid, AssetType::Unknown, false, bothPath}});
        return std::string(bytes.begin(), bytes.end());
    };
    makeBuild({{"assets/je-cooked/desktop/index.json", textures(1, "base.png")},
               {"assets/je-dataassets.json", dataAssets("BaseItem", "old.lua")},
               {"assets/je-audio-imports.json", audio("base.wav", -2.0)},
               {"assets/assetmap.bin", assetMap(baseGuid, "base.png", "old/both.png")}});
    writeBundle("bonus.jbundle", spec("bonus", 200, {{"assets/je-cooked/desktop/index.json", textures(2, "bonus.png")},
                                                      {"assets/je-dataassets.json", dataAssets("BonusItem", "new.lua")},
                                                      {"assets/je-audio-imports.json", audio("bonus.wav", -6.0)},
                                                      {"assets/assetmap.bin", assetMap(bonusGuid, "bonus.png", "new/both.png")}}));
    startBundles();

    CookedTextureEntry entry;
    ASSERT_TRUE(CookedTextures::find("base.png", entry));
    ASSERT_TRUE(CookedTextures::find("bonus.png", entry));
    ASSERT_TRUE(CookedTextures::find("both.png", entry));
    EXPECT_EQ(entry.width, 2);

    const DataAsset::Index& index = DataAsset::index();
    EXPECT_TRUE(index.classes.count("BaseItem"));
    EXPECT_TRUE(index.classes.count("BonusItem"));
    ASSERT_TRUE(index.classes.count("Both"));
    EXPECT_EQ(index.classes.at("Both").module, "new.lua");

    ASSERT_TRUE(AudioImportTable::load(AudioImportTable::FILE_NAME));
    EXPECT_TRUE(AudioImportTable::find("base.wav").has_value());
    EXPECT_TRUE(AudioImportTable::find("bonus.wav").has_value());
    ASSERT_TRUE(AudioImportTable::find("both.wav").has_value());
    EXPECT_FLOAT_EQ(AudioImportTable::find("both.wav")->gainDb, -6.0f);

    std::string path;
    EXPECT_TRUE(AssetMap::findPath(baseGuid, path));
    EXPECT_TRUE(AssetMap::findPath(bonusGuid, path));
    ASSERT_TRUE(AssetMap::findPath(bothGuid, path));
    EXPECT_EQ(path, "new/both.png");

    AudioImportTable::clear();
    CookedTextures::reset();
    AssetMap::reset();
    AssetMap::setResolver(resolver);
}

// R48: the String Tables are the union of the active bundles' namespaces, a namespace two hold
// whole from the newer
TEST_F(BundleRuntimeTest, StringTablesAreMergedByNamespace) {
    Localization::resetForTesting();
    auto manifestOf = [](std::vector<std::pair<std::string, std::string>> namespaces) {
        LocalizationManifest manifest;
        manifest.languages = {"en"};
        for (const auto& [name, file] : namespaces) {
            LocalizationNamespace ns;
            ns.name = name;
            ns.sourceLanguage = "en";
            ns.files["en"] = file;
            manifest.namespaces.push_back(ns);
        }
        return manifest.toJson();
    };
    BundleManifest base = baseManifest();
    base.stringTables["menu"] = {"assets/l10n/menu.en.json"};
    base.stringTables["shared"] = {"assets/l10n/shared-base.en.json"};
    makeBuild({{"assets/l10n/manifest.json", manifestOf({{"menu", "l10n/menu.en.json"}, {"shared", "l10n/shared-base.en.json"}})}}, base);
    TestBundleSpec mini = spec("mini", 200, {{"assets/l10n/manifest.json", manifestOf({{"mini", "l10n/mini.en.json"}, {"shared", "l10n/shared-mini.en.json"}})}});
    mini.manifest.stringTables["mini"] = {"assets/l10n/mini.en.json"};
    mini.manifest.stringTables["shared"] = {"assets/l10n/shared-mini.en.json"};
    writeBundle("mini.jbundle", mini);
    startBundles();

    BundleRuntime::applyLocalization("l10n/manifest.json");
    std::map<std::string, std::string> files;
    for (const LocalizationNamespace& ns : Localization::getManifest().namespaces) files[ns.name] = ns.files.at("en");
    EXPECT_EQ(files, (std::map<std::string, std::string>{{"menu", "l10n/menu.en.json"},
                                                          {"mini", "l10n/mini.en.json"},
                                                          {"shared", "l10n/shared-mini.en.json"}}));
    Localization::resetForTesting();
}

// R19 At Next Start: a new name is active at once (its scenes register, its paths read); a newer
// build of an active one waits for the next start; what was served does not change
TEST_F(BundleRuntimeTest, MountingAddsANewBundleNowAndANewerBuildAtTheNextStart) {
    makeBuild({{"assets/menu.txt", "embedded"}, {"assets/shared.txt", "embedded"}});
    startBundles();
    TestBundleSpec mini = spec("minigame", 200, {{"assets/mini.txt", "mini"}, {"assets/shared.txt", "mini's"}, {"scenes/9.jscn", "scene"}});
    mini.manifest.scenes.push_back({9, "Mini", "scenes/9.jscn", {9}, {9}});
    mini.manifest.prefabs.push_back({"0123456789abcdef0123456789abcdef", "prefabs/Coin", "prefabs/0123456789abcdef0123456789abcdef.jpfb"});
    writeBundle("minigame.jbundle", mini);
    EXPECT_EQ(content("asset://mini.txt"), "<unreadable>");

    const uint64_t generation = ContentFiles::generation();
    BundleMountResult mounted = Bundles::mountNow("data://bundles/minigame.jbundle", {});
    EXPECT_FALSE(mounted.error) << mounted.error.message;
    EXPECT_EQ(mounted.status, "active");
    EXPECT_EQ(mounted.activated, (std::vector<std::string>{"minigame"}));
    EXPECT_EQ(mounted.scenes, (std::vector<std::string>{"Mini"}));
    EXPECT_NE(ContentFiles::generation(), generation);
    EXPECT_EQ(content("asset://mini.txt"), "mini");
    EXPECT_EQ(content("asset://shared.txt"), "embedded") << "a path already served keeps its copy until the next start";
    ASSERT_EQ(registeredScenes.size(), 1u);
    EXPECT_EQ(registeredScenes[0].id, 9u);
    ASSERT_EQ(registeredPrefabs.size(), 1u);
    EXPECT_EQ(statusOf("minigame"), "active");
    EXPECT_FALSE(Bundles::mountNow("data://bundles/minigame.jbundle", {}).error) << "the same build again is no error";

    TestBundleSpec newerBase = spec("base", 500, {{"assets/menu.txt", "newer"}});
    newerBase.manifest = baseManifest(500);
    writeBundle("base.jbundle", newerBase);
    mounted = Bundles::mountNow("data://bundles/base.jbundle", {});
    EXPECT_FALSE(mounted.error) << mounted.error.message;
    EXPECT_EQ(mounted.status, "pending_restart");
    EXPECT_EQ(mounted.waitingForRestart, (std::vector<std::string>{"base"}));
    EXPECT_EQ(content("asset://menu.txt"), "embedded");
    EXPECT_EQ(fileStatus("base", 500), "pending_restart");

    restart();
    EXPECT_EQ(content("asset://menu.txt"), "newer");
    EXPECT_EQ(content("asset://shared.txt"), "mini's");

    EXPECT_EQ(Bundles::mountNow("data://other/minigame.jbundle", {}).error.code, "not_in_bundle_directory");
    EXPECT_EQ(Bundles::mountNow("data://bundles/../minigame.jbundle", {}).error.code, "not_in_bundle_directory");
    BundleMountOptions whenMounted;
    whenMounted.apply = "when_mounted";
    EXPECT_EQ(Bundles::mountNow("data://bundles/minigame.jbundle", whenMounted).error.code, "not_available");
}

// R19, R36: Bundles.mount verifies on a job and calls back on the main thread
TEST_F(BundleRuntimeTest, MountCallsBackOnTheMainThreadQueue) {
    makeBuild({{"assets/menu.txt", "embedded"}});
    startBundles();
    writeBundle("later.jbundle", spec("later", 200, {{"assets/later.txt", "later"}}));
    bool called = false;
    BundleMountResult got;
    Bundles::mount("data://bundles/later.jbundle", {}, [&](const BundleMountResult& result) {
        called = true;
        got = result;
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!called && std::chrono::steady_clock::now() < deadline) {
        MainThreadQueue::drain();
        if (!called) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    ASSERT_TRUE(called);
    EXPECT_FALSE(got.error) << got.error.message;
    EXPECT_EQ(content("asset://later.txt"), "later");

    bool refused = false;
    Bundles::mount("data://bundles/missing.jbundle", {}, [&](const BundleMountResult& result) { refused = result.error.code == "corrupt"; });
    called = false;
    Bundles::mount("data://elsewhere.jbundle", {}, [&](const BundleMountResult& result) {
        called = true;
        got = result;
    });
    while ((!called || !refused) && std::chrono::steady_clock::now() < deadline) {
        MainThreadQueue::drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    EXPECT_TRUE(refused) << "a file that is not there cannot be opened";
    EXPECT_EQ(got.error.code, "not_in_bundle_directory");
}

// R52, R54: a bundle with a key of its own is locked until the game gives the key; a wrong key is
// bad_key; the key is in no file afterwards; remember needs the project content key
TEST_F(BundleRuntimeTest, ABundleWithItsOwnKeyIsLockedUntilUnlocked) {
    makeBuild({{"assets/menu.txt", "embedded"}});
    CipherKey key{};
    for (size_t i = 0; i < key.size(); i++) key[i] = static_cast<uint8_t>(i * 13 + 1);
    const std::string keyText = [&]() {
        static const char digits[] = "0123456789abcdef";
        std::string out;
        for (uint8_t byte : key) {
            out += digits[byte >> 4];
            out += digits[byte & 15];
        }
        return out;
    }();
    TestBundleSpec secret = spec("secret", 200, {{"assets/secret.txt", "secret", true}});
    secret.ownKey = key;
    writeBundle("secret.jbundle", secret);
    startBundles();
    EXPECT_EQ(statusOf("secret"), "locked");
    EXPECT_EQ(content("asset://secret.txt"), "<unreadable>");

    BundleFileInfo info;
    ASSERT_FALSE(Bundles::info("data://bundles/secret.jbundle", info));
    EXPECT_TRUE(info.locked);
    EXPECT_EQ(info.name, "secret");
    EXPECT_EQ(info.stamp, 200);
    EXPECT_TRUE(info.scenes.empty()) << "a locked file tells its envelope only";

    std::string wrong = keyText;
    wrong[0] = wrong[0] == '0' ? '1' : '0';
    EXPECT_EQ(Bundles::unlock("secret", wrong, false).error.code, "bad_key");
    EXPECT_EQ(Bundles::unlock("secret", "not hex", false).error.code, "bad_key");
    EXPECT_EQ(Bundles::unlock("secret", keyText, true).error.code, "not_available") << "no project key to keep it with";
    EXPECT_EQ(statusOf("secret"), "bad_key");

    const BundleMountResult unlocked = Bundles::unlock("secret", keyText, false);
    EXPECT_FALSE(unlocked.error) << unlocked.error.message;
    EXPECT_EQ(statusOf("secret"), "active");
    EXPECT_EQ(content("asset://secret.txt"), "secret");

    // the same through mount's key option
    CipherKey second = key;
    second[0] ^= 0xFF;
    TestBundleSpec vault = spec("vault", 200, {{"assets/vault.txt", "vault"}});
    vault.ownKey = second;
    writeBundle("vault.jbundle", vault);
    BundleMountOptions withKey;
    withKey.key = std::string(keyText);
    withKey.key[0] = "0123456789abcdef"[second[0] >> 4];
    withKey.key[1] = "0123456789abcdef"[second[0] & 15];
    const BundleMountResult mounted = Bundles::mountNow("data://bundles/vault.jbundle", withKey);
    EXPECT_FALSE(mounted.error) << mounted.error.message;
    EXPECT_EQ(content("asset://vault.txt"), "vault");

    // without remember the key was never written: the next start has it locked again
    BundleRuntime::end();
    for (const auto& entry : std::filesystem::directory_iterator(folder()))
        EXPECT_EQ(readText(entry.path()).find(keyText), std::string::npos) << entry.path();
    startBundles();
    EXPECT_EQ(statusOf("secret"), "locked");
}

// R28: an entry changed after a good start fails its read and marks its bundle corrupt
TEST_F(BundleRuntimeTest, AnEntryThatFailsItsHashMarksTheBundleCorrupt) {
    makeBuild({{"assets/menu.txt", "embedded"}});
    const testsupport::TestBundle made = writeBundle("alpha.jbundle", spec("alpha", 200, {{"assets/x.txt", "the bytes"}, {"assets/y.txt", "fine"}}));
    startBundles();
    ASSERT_EQ(statusOf("alpha"), "active");
    flipByte("alpha.jbundle", made.offsets.at("assets/x.txt"));
    EXPECT_EQ(content("asset://x.txt"), "<unreadable>");
    const std::optional<BundleInfo> alpha = Bundles::get("alpha");
    ASSERT_TRUE(alpha.has_value());
    EXPECT_EQ(alpha->status, "corrupt");
    EXPECT_NE(alpha->reason.find("assets/x.txt"), std::string::npos) << alpha->reason;
    EXPECT_EQ(content("asset://y.txt"), "fine");
}

// R21: the Lua views give the newest copy, and an older bundle broken against it its own
TEST_F(BundleRuntimeTest, LuaViewsGiveEachBundleTheCopyItRuns) {
    BundleManifest base = baseManifest();
    base.lua["lua/shared/Economy.lua"].exportsOpen = false;
    base.lua["lua/shared/Economy.lua"].exports = {"coins"};
    makeBuild({{"lua/shared/Economy.lua", "return {coins = 1}"}}, base);
    TestBundleSpec old = spec("old", 200, {{"lua/shared/Economy.lua", "return {oldName = 1}"}, {"lua/old/Main.lua", "x"}});
    old.manifest.lua["lua/shared/Economy.lua"].exportsOpen = false;
    old.manifest.lua["lua/shared/Economy.lua"].exports = {"oldName"};
    old.manifest.lua["lua/old/Main.lua"].uses["lua/shared/Economy.lua"] = {"oldName"};
    old.manifest.scenes.push_back({77, "Old", "scenes/77.jscn", {77}, {77}});
    writeBundle("old.jbundle", old);
    TestBundleSpec newer = spec("newer", 300, {{"lua/shared/Economy.lua", "return {newName = 1}"}});
    newer.manifest.lua["lua/shared/Economy.lua"].exportsOpen = false;
    newer.manifest.lua["lua/shared/Economy.lua"].exports = {"newName"};
    writeBundle("newer.jbundle", newer);
    startBundles();

    LuaContentViews* views = luaContentViews();
    ASSERT_NE(views, nullptr);
    LuaChunkSource newest;
    ASSERT_TRUE(views->readLua(-1, "shared/Economy.lua", newest));
    EXPECT_EQ(std::string(newest.bytes.begin(), newest.bytes.end()), "return {newName = 1}");
    const int oldBundle = views->bundleOfScene(77);
    ASSERT_GE(oldBundle, 0);
    LuaChunkSource own;
    ASSERT_TRUE(views->readLua(oldBundle, "shared/Economy.lua", own));
    EXPECT_EQ(std::string(own.bytes.begin(), own.bytes.end()), "return {oldName = 1}");
    EXPECT_EQ(own.bundle, oldBundle);
    EXPECT_NE(own.identity, newest.identity);
    EXPECT_EQ(views->bundleOfScene(12345), -1);
    LuaChunkSource none;
    EXPECT_FALSE(views->readLua(-1, "nowhere.lua", none));
    const std::optional<BundleInfo> info = Bundles::get("old");
    ASSERT_TRUE(info.has_value());
    EXPECT_EQ(info->privateModules, (std::vector<std::string>{"lua/shared/Economy.lua"}));

    const uint64_t generation = views->generation();
    writeBundle("extra.jbundle", spec("extra", 400, {{"assets/extra.txt", "x"}}));
    EXPECT_FALSE(Bundles::mountNow("data://bundles/extra.jbundle", {}).error);
    EXPECT_NE(views->generation(), generation);
}

// R30, R31: a new bundle that fails two starts is disabled and the embedded build runs again;
// Bundles.enable retries it; a healthy start deletes the file it replaced
TEST_F(BundleRuntimeTest, StartupProtectionDisablesABundleThatFailsTwoStarts) {
    makeBuild({{"assets/menu.txt", "embedded"}});
    TestBundleSpec broken = spec("base", 500, {{"assets/menu.txt", "broken"}});
    broken.manifest = baseManifest(500);
    writeBundle("base.jbundle", broken);

    for (int start = 0; start < 2; start++) {
        startBundles();
        EXPECT_EQ(content("asset://menu.txt"), "broken") << start;
        BundleRuntime::scriptError(1.0);
        BundleRuntime::end();
    }
    startBundles();
    EXPECT_EQ(content("asset://menu.txt"), "embedded");
    EXPECT_EQ(fileStatus("base", 500), "disabled");

    EXPECT_FALSE(Bundles::enable("base"));
    restart();
    EXPECT_EQ(content("asset://menu.txt"), "broken");
    BundleRuntime::cleanExit();

    // a healthy start lets the older build's file go
    TestBundleSpec fixed = spec("base", 600, {{"assets/menu.txt", "fixed"}});
    fixed.manifest = baseManifest(600);
    writeBundle("base-fixed.jbundle", fixed);
    restart();
    EXPECT_EQ(content("asset://menu.txt"), "fixed");
    BundleRuntime::startSceneLoaded(0.0);
    BundleRuntime::tick(kHealthyWindowSeconds - 1.0);
    EXPECT_TRUE(std::filesystem::exists(folder() / "base.jbundle"));
    BundleRuntime::tick(kHealthyWindowSeconds + 1.0);
    EXPECT_FALSE(std::filesystem::exists(folder() / "base.jbundle"));
    EXPECT_TRUE(std::filesystem::exists(folder() / "base-fixed.jbundle"));
}

// R66: a signed catalog compared with what is installed; an unsigned one is refused
TEST_F(BundleRuntimeTest, CompareReadsASignedCatalogAgainstWhatIsInstalled) {
    makeBuild({{"assets/menu.txt", "embedded"}});
    writeBundle("mini.jbundle", spec("mini", 300, {{"assets/mini.txt", "mini"}}));
    startBundles();

    BundleCatalog catalog;
    catalog.platform = "linux";
    catalog.shaderLanguage = "glsl410";
    auto entry = [](const std::string& name, int64_t stamp, const std::string& format) {
        CatalogEntry out;
        out.name = name;
        out.stamp = stamp;
        out.file = name + "-linux.jbundle";
        out.contentFormat = format;
        return out;
    };
    catalog.entries = {entry("base", 500, "1.15"), entry("mini", 300, "1.15"), entry("next", 900, "2.0"), entry("other", 100, "1.15")};
    const std::string text = catalog.toJson();
    std::vector<uint8_t> file = encodeCatalogFile(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size()), 0, CipherNonce{});
    const std::vector<uint8_t> unsignedFile = file;
    setCatalogSignature(file, keyId(ed25519PublicKey(seed)), Ed25519Signature{});
    const Sha256::Digest digest = catalogSignedDigest(file);
    setCatalogSignature(file, keyId(ed25519PublicKey(seed)), ed25519Sign(seed, std::span<const uint8_t>(digest.data(), digest.size())));

    std::vector<BundleCompareRow> rows;
    ASSERT_FALSE(Bundles::compare(file, rows));
    std::map<std::string, std::string> status;
    for (const BundleCompareRow& row : rows) status[row.name] = row.status + (row.code.empty() ? "" : ":" + row.code);
    EXPECT_EQ(status, (std::map<std::string, std::string>{{"base", "update_available"},
                                                           {"mini", "up_to_date"},
                                                           {"next", "incompatible:needs_app_update"},
                                                           {"other", "not_installed"}}));

    EXPECT_EQ(Bundles::compare(unsignedFile, rows).code, "bad_signature");
    ASSERT_TRUE(testsupport::writeTestFile(dir.path() / "catalog.jcatalog", file));
    EXPECT_FALSE(Bundles::compareFile("data://catalog.jcatalog", rows));
    EXPECT_EQ(rows.size(), 4u);
}

}  // namespace BundleRuntimeTest_cpp
