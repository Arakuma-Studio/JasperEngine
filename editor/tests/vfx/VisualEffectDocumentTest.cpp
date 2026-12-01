// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
//
// The .vfx editor document and asset wiring (docs/specs/VFX-visual-effects.md R59, R92, R102,
// R105, AC2, AC43) on a headless project: one document per path; Create writes a document that
// loads clean and whose GUID the asset database reads from the file; a stale expect_rev, a dry
// run and an invalid document write nothing; a newer version opens read-only and refuses every
// commit; an outside change reloads the open document and reaches its listeners and the
// observers; the dependency index finds what each asset field kind of a .vfx names.

#include <gtest/gtest.h>

#include "support/EditorTestSupport.h"

#include "AppSettings.h"
#include "JasperEngine.h"
#include "Project.h"
#include "asset/AssetIndex.h"
#include "asset/AssetTypes.h"
#include "command/CommandHistory.h"
#include "util/AssetDatabase.h"
#include "vfx/VfxCodec.h"
#include "vfx/VfxDocumentOps.h"
#include "vfx/VfxLayerFields.h"
#include "vfx/VisualEffectDocument.h"

#include "support/PosixCompat.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace VisualEffectDocumentTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    struct VfxDocumentHeadless {
        bool ready = false;
        fs::path dir;
        std::unique_ptr<Project> project;
    };

    VfxDocumentHeadless& vfxDocumentHeadless() {
        static VfxDocumentHeadless h = []() {
            VfxDocumentHeadless out;
            const fs::path root = fs::temp_directory_path() / ("jasper-vfx-document-test-" + std::to_string(::getpid()));
            fs::remove_all(root);
            fs::create_directories(root / "config");
            setenv("XDG_CONFIG_HOME", (root / "config").c_str(), 1);
            out.dir = root / "project";
            fs::create_directories(out.dir / ".jasperengine");
            fs::create_directories(out.dir / "assets");
            std::ofstream(out.dir / "project.yaml") << "name: vfxdocument\nassetsDir: assets\n";
            AppSettings::initialize();
            out.project.reset(new Project());
            editor::test::useProjectPaths(out.project.get());
            Engine::pauseGameEvents(true);
            Engine::setAsyncLoading(false);
            out.ready = out.project->loadProject(out.dir, false);
            return out;
        }();
        if (h.project) editor::test::useProjectPaths(h.project.get());
        return h;
    }

    Project* vfxProject() { return vfxDocumentHeadless().project.get(); }
    const fs::path& vfxRoot() { return vfxDocumentHeadless().dir; }
    CommandHistory* vfxHistory() { return vfxProject()->getProjectCommandHistory(); }

    std::string vfxReadAll(const fs::path& path) {
        std::ifstream file(path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    }

    void vfxWriteAll(const fs::path& path, const std::string& content) {
        fs::create_directories(path.parent_path());
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << content;
    }

    // a fresh folder under assets/, project-relative
    std::string vfxFolder(const std::string& name) {
        fs::remove_all(vfxRoot() / "assets" / name);
        fs::create_directories(vfxRoot() / "assets" / name);
        return "assets/" + name;
    }

    std::shared_ptr<vfxedit::VisualEffectDocument> vfxCreate(const std::string& relative) {
        std::string error;
        std::shared_ptr<vfxedit::VisualEffectDocument> document =
            vfxedit::VisualEffectDocuments::create(vfxProject(), relative, nullptr, "Create Visual Effect", &error);
        EXPECT_TRUE(document) << error;
        return document;
    }

    vfx::Layer vfxLayer(const std::string& id, vfx::LayerType type, int order) {
        vfx::Layer layer;
        layer.id = id;
        layer.name = id;
        layer.type = type;
        layer.order = order;
        return layer;
    }

    void vfxSet(vfx::Layer& layer, const char* key, const std::string& path) {
        const vfx::FieldSetResult set = vfx::setValue(layer, key, vfx::tokenValue(path));
        ASSERT_TRUE(set.ok) << key << ": " << set.error;
    }

    class VisualEffectDocumentTest : public ::testing::Test {
    protected:
        void SetUp() override { ASSERT_TRUE(vfxDocumentHeadless().ready) << "the headless project did not open"; }
        void TearDown() override { vfxedit::VisualEffectDocuments::closeAll(); }
    };

}

TEST_F(VisualEffectDocumentTest, CreateWritesADocumentThatLoadsClean) {
    const std::string dir = vfxFolder("create");
    const size_t position = vfxHistory()->position();
    std::shared_ptr<vfxedit::VisualEffectDocument> document = vfxCreate(dir + "/New Visual Effect.vfx");
    ASSERT_TRUE(document);
    EXPECT_EQ(vfxHistory()->position(), position + 1) << "one undo step";
    const fs::path file = vfxRoot() / dir / "New Visual Effect.vfx";
    const std::string text = vfxReadAll(file);
    vfx::VfxDocument read;
    std::vector<vfx::Issue> issues;
    ASSERT_TRUE(vfx::VfxCodec::read(text, read, issues));
    EXPECT_TRUE(vfx::validate(read, issues));
    EXPECT_TRUE(issues.empty()) << (issues.empty() ? std::string() : issues[0].code + " " + issues[0].message);
    EXPECT_EQ(vfx::VfxCodec::write(read), text) << "canonical";
    EXPECT_EQ(read.duration, 2.0f);
    EXPECT_TRUE(read.layers.empty());
    ASSERT_EQ(read.paths.size(), 1u);
    EXPECT_EQ(read.paths.entries()[0].value.templateKey, "arc");
    EXPECT_EQ(read.guid.size(), 32u);
    EXPECT_EQ(document->guid(), read.guid);
    EXPECT_TRUE(document->issues().empty());
    EXPECT_TRUE(document->editable());
    EXPECT_EQ(document->assetPath(), "create/New Visual Effect.vfx");
    EXPECT_EQ(vfx::VfxCodec::readGuid(text), read.guid);

    // the asset type row: identity in the file, as .titleart
    const AssetTypeInfo* info = AssetTypes::find(fs::path(dir + "/New Visual Effect.vfx"), fs::path("assets"));
    ASSERT_NE(info, nullptr);
    EXPECT_EQ(info->type, AssetType::VisualEffect);
    EXPECT_EQ(info->identity, AssetIdentity::InFile);
    vfxProject()->refreshAssetDatabase(true);
    EXPECT_EQ(vfxProject()->getAssetDatabase().getGuid(fs::path(dir + "/New Visual Effect.vfx")), read.guid)
        << "the database reads the GUID the file holds";
    EXPECT_EQ(vfxReadAll(file), text) << "and leaves the file as it is";

    std::string error;
    EXPECT_FALSE(vfxedit::VisualEffectDocuments::create(vfxProject(), dir + "/New Visual Effect.vfx", nullptr, "", &error)) << "refused when it exists";
    EXPECT_FALSE(vfxedit::VisualEffectDocuments::create(vfxProject(), dir + "/x.particles", nullptr, "", &error));
    EXPECT_FALSE(vfxedit::VisualEffectDocuments::create(vfxProject(), "/tmp/outside.vfx", nullptr, "", &error));
    ASSERT_TRUE(vfxHistory()->undo());
    EXPECT_FALSE(fs::exists(file)) << "undo deletes the document";
}

TEST_F(VisualEffectDocumentTest, OneDocumentPerPath) {
    const std::string dir = vfxFolder("shared");
    std::shared_ptr<vfxedit::VisualEffectDocument> created = vfxCreate(dir + "/a.vfx");
    ASSERT_TRUE(created);
    std::string error;
    EXPECT_EQ(vfxedit::VisualEffectDocuments::open(vfxProject(), dir + "/a.vfx", &error), created);
    EXPECT_EQ(vfxedit::VisualEffectDocuments::open(vfxProject(), "shared/a.vfx", &error), created) << "assets-relative";
    EXPECT_EQ(vfxedit::VisualEffectDocuments::open(vfxProject(), created->absolutePath().string(), &error), created) << "absolute";
    EXPECT_EQ(vfxedit::VisualEffectDocuments::find(created->absolutePath()), created);
    EXPECT_FALSE(vfxedit::VisualEffectDocuments::open(vfxProject(), dir + "/missing.vfx", &error));
    vfxWriteAll(vfxRoot() / dir / "broken.vfx", "{ not json");
    EXPECT_FALSE(vfxedit::VisualEffectDocuments::open(vfxProject(), dir + "/broken.vfx", &error));
    EXPECT_FALSE(error.empty());
}

TEST_F(VisualEffectDocumentTest, StaleRevDryRunAndInvalidWriteNothing) {
    const std::string dir = vfxFolder("refused");
    std::shared_ptr<vfxedit::VisualEffectDocument> document = vfxCreate(dir + "/a.vfx");
    ASSERT_TRUE(document);
    const std::string before = vfxReadAll(document->absolutePath());
    const size_t position = vfxHistory()->position();
    vfx::VfxDocument next = document->doc();
    next.duration = 3.0f;

    vfxedit::VfxCommitOptions stale;
    stale.expectRev = (int64_t)document->rev() + 5;
    const vfxedit::VfxCommitResult refused = document->commit(next, stale);
    EXPECT_FALSE(refused.ok);
    EXPECT_EQ(refused.code, "rev_mismatch");
    EXPECT_NE(refused.message.find("Nothing was applied."), std::string::npos) << refused.message;

    vfxedit::VfxCommitOptions dry;
    dry.dryRun = true;
    dry.expectRev = (int64_t)document->rev();
    const vfxedit::VfxCommitResult preview = document->commit(next, dry);
    EXPECT_TRUE(preview.ok) << preview.message;
    EXPECT_TRUE(preview.changed);
    vfx::VfxDocument wouldBe;
    std::vector<vfx::Issue> issues;
    ASSERT_TRUE(vfx::VfxCodec::read(preview.text, wouldBe, issues));
    EXPECT_EQ(wouldBe.duration, 3.0f) << "the dry run returns the text it would write";
    EXPECT_EQ(wouldBe.guid, document->guid()) << "with the document's GUID";

    vfx::VfxDocument invalid = document->doc();
    invalid.duration = 0.0f;
    const vfxedit::VfxCommitResult bad = document->commit(invalid, "Set Duration");
    EXPECT_FALSE(bad.ok);
    EXPECT_EQ(bad.code, "invalid");
    bool named = false;
    for (const vfx::Issue& issue : bad.issues) named = named || issue.code == "bad_duration";
    EXPECT_TRUE(named) << bad.message;

    EXPECT_EQ(vfxReadAll(document->absolutePath()), before) << "nothing was written";
    EXPECT_EQ(vfxHistory()->position(), position) << "and no step was made";
    EXPECT_EQ(document->doc().duration, 2.0f);
}

TEST_F(VisualEffectDocumentTest, NewerVersionOpensReadOnlyAndRefusesCommits) {
    const std::string dir = vfxFolder("newer");
    const fs::path file = vfxRoot() / dir / "future.vfx";
    const std::string text = "{\n  \"format\": \"jasperengine.vfx\",\n  \"version\": 99,\n  \"guid\": \"5e1a5b1c0d0e4f00a1b2c3d4e5f6ffff\",\n"
                             "  \"duration\": 1.5,\n  \"warp\": {\"drive\": 9},\n  \"layers\": {}\n}\n";
    vfxWriteAll(file, text);
    std::string error;
    std::shared_ptr<vfxedit::VisualEffectDocument> document = vfxedit::VisualEffectDocuments::open(vfxProject(), dir + "/future.vfx", &error);
    ASSERT_TRUE(document) << error;
    EXPECT_FALSE(document->editable());
    EXPECT_FALSE(document->readOnlyReason().empty());
    EXPECT_EQ(document->doc().duration, 1.5f) << "it loads as far as this build understands it";
    const size_t position = vfxHistory()->position();
    vfx::VfxDocument next = document->doc();
    next.duration = 2.0f;
    const vfxedit::VfxCommitResult result = document->commit(next, "Set Duration");
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(result.code, "read_only");
    EXPECT_EQ(vfxReadAll(file), text) << "never overwritten";
    EXPECT_EQ(vfxHistory()->position(), position);
}

TEST_F(VisualEffectDocumentTest, OutsideChangeReloadsAndNotifies) {
    const std::string dir = vfxFolder("outside");
    std::shared_ptr<vfxedit::VisualEffectDocument> document = vfxCreate(dir + "/a.vfx");
    ASSERT_TRUE(document);
    const uint64_t rev = document->rev();
    int heard = 0;
    vfxedit::VfxChangeOrigin last = vfxedit::VfxChangeOrigin::Person;
    const int listener = document->addListener([&](vfxedit::VfxChangeOrigin origin) {
        heard++;
        last = origin;
    });
    std::vector<fs::path> observed;
    const int observer = vfxedit::VisualEffectDocuments::addObserver([&](const fs::path& path, vfxedit::VfxChangeOrigin) { observed.push_back(path); });

    vfx::VfxDocument changed = document->doc();
    changed.seed = 77;
    vfxWriteAll(document->absolutePath(), vfx::VfxCodec::write(changed));
    vfxedit::VisualEffectDocuments::filesChanged({document->absolutePath()}, vfxedit::VfxChangeOrigin::Disk);
    EXPECT_EQ(document->doc().seed, 77u);
    EXPECT_GT(document->rev(), rev);
    EXPECT_EQ(heard, 1);
    EXPECT_EQ(last, vfxedit::VfxChangeOrigin::Disk);
    ASSERT_EQ(observed.size(), 1u);
    EXPECT_EQ(observed[0], document->absolutePath());

    // a file that stops parsing keeps the last good value and says so
    vfxWriteAll(document->absolutePath(), "{ broken");
    vfxedit::VisualEffectDocuments::filesChanged({document->absolutePath()}, vfxedit::VfxChangeOrigin::Disk);
    EXPECT_FALSE(document->loadError().empty());
    EXPECT_EQ(document->doc().seed, 77u);

    // an effect nobody has open still reaches the observers (previews, live instances)
    const fs::path closed = vfxRoot() / dir / "closed.vfx";
    vfxWriteAll(closed, vfx::VfxCodec::write(changed));
    vfxedit::VisualEffectDocuments::filesChanged({closed, vfxRoot() / dir / "other.particles"}, vfxedit::VfxChangeOrigin::Disk);
    ASSERT_EQ(observed.size(), 3u);
    EXPECT_EQ(observed[2], closed.lexically_normal()) << "only .vfx files";
    vfxedit::VisualEffectDocuments::removeObserver(observer);
    document->removeListener(listener);
}

TEST_F(VisualEffectDocumentTest, IndexFindsEveryAssetFieldKind) {
    const std::string dir = vfxFolder("refs");
    vfx::VfxDocument doc = vfxedit::makeNewVisualEffect();
    vfx::Marker impact;
    impact.time = 0.2f;
    impact.sound = "refs/hit.soundevent";
    doc.markers.set("impact", impact);
    vfx::Layer sparks = vfxLayer("sparks", vfx::LayerType::Particles, 0);
    sparks.effect = "refs/sparks.particles";
    sparks.hasDuration = false;
    doc.layers.set(sparks.id, sparks);
    vfx::Layer blade = vfxLayer("blade", vfx::LayerType::Ribbon, 1);
    blade.hasPlacement = true;
    blade.placement.path = "arc";
    ASSERT_NO_FATAL_FAILURE(vfxSet(blade, "pattern", "texture"));
    ASSERT_NO_FATAL_FAILURE(vfxSet(blade, "patternTexture", "refs/noise.png"));
    doc.layers.set(blade.id, blade);
    vfx::Layer word = vfxLayer("word", vfx::LayerType::Lettering, 2);
    ASSERT_NO_FATAL_FAILURE(vfxSet(word, "title", "refs/zan.titleart"));
    doc.layers.set(word.id, word);
    vfx::Layer card = vfxLayer("card", vfx::LayerType::Media, 3);
    ASSERT_NO_FATAL_FAILURE(vfxSet(card, "source", "refs/burst.webm"));
    doc.layers.set(card.id, card);
    vfx::Layer hit = vfxLayer("hit", vfx::LayerType::Screen, 4);
    ASSERT_NO_FATAL_FAILURE(vfxSet(hit, "shakePreset", "refs/hit.shake"));
    doc.layers.set(hit.id, hit);
    doc.guid = AssetDatabase::generateGuid();
    vfxWriteAll(vfxRoot() / dir / "slash.vfx", vfx::VfxCodec::write(doc));
    vfxWriteAll(vfxRoot() / dir / "noise.png", "not really an image");
    vfxProject()->refreshAssetDatabase(true);
    const Guid referrer = vfxProject()->getAssetDatabase().getAssetGuid(fs::path(dir + "/slash.vfx"));
    ASSERT_FALSE(referrer.isNull());
    EXPECT_EQ(referrer.str(), doc.guid);
    EXPECT_TRUE(AssetIndex::isReferrerType(AssetType::VisualEffect, dir + "/slash.vfx"));

    const std::vector<DepEdge> edges = AssetIndex::extractFile(vfxProject()->getAssetDatabase(), vfxRoot(), {"assets", ""}, dir + "/slash.vfx",
                                                              AssetType::VisualEffect, referrer);
    auto edgeOf = [&](const std::string& field) -> const DepEdge* {
        for (const DepEdge& edge : edges) {
            if (edge.field == field) return &edge;
        }
        return nullptr;
    };
    struct Expected {
        const char* field;
        const char* target;
        AssetType type;
    };
    const Expected expected[] = {
        {"markers.impact.sound", "assets/refs/hit.soundevent", AssetType::SoundEvent},
        {"layers.sparks.effect", "assets/refs/sparks.particles", AssetType::ParticleEffect},
        {"layers.blade.patternTexture", "assets/refs/noise.png", AssetType::Texture},
        {"layers.word.title", "assets/refs/zan.titleart", AssetType::TitleArt},
        {"layers.card.source", "assets/refs/burst.webm", AssetType::Unknown},
        {"layers.hit.shakePreset", "assets/refs/hit.shake", AssetType::Unknown},
    };
    for (const Expected& e : expected) {
        const DepEdge* edge = edgeOf(e.field);
        ASSERT_NE(edge, nullptr) << e.field;
        EXPECT_EQ(edge->kind, DepEdgeKind::VisualEffectAsset) << e.field;
        EXPECT_EQ(edge->targetPath, e.target) << e.field;
        EXPECT_EQ(edge->expected, e.type) << e.field;
    }
    EXPECT_EQ(edges.size(), std::size(expected)) << "nothing else";
    const Guid noise = vfxProject()->getAssetDatabase().getAssetGuid(fs::path(dir + "/noise.png"));
    ASSERT_FALSE(noise.isNull());
    EXPECT_EQ(edgeOf("layers.blade.patternTexture")->target.str(), noise.str()) << "a target the database knows is linked by GUID";
    EXPECT_STREQ(depEdgeKindName(DepEdgeKind::VisualEffectAsset), "visual_effect_asset");
    EXPECT_EQ(depEdgeKindFromName("visual_effect_asset"), DepEdgeKind::VisualEffectAsset);
}

}  // namespace VisualEffectDocumentTest_cpp
