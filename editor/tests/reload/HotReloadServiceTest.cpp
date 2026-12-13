// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
//
// HotReloadService::apply on a headless project (S05 AC10), fed change sets directly (no
// watcher): a texture that fails to decode keeps the old one and is tried once more; a shader
// include reaches only the forks that include it; an open scene changed on disk gets its bar
// and is left as it is; the file kinds the funnel dispatches on.

#include "support/EditorTestSupport.h"
#include "support/ModelFixtures.h"
#include "TempDir.h"

#include "Project.h"
#include "Scene.h"
#include "animation/ClipBinding.h"
#include "component/MeshComponent.h"
#include "component/ModelComponent.h"
#include "component/Transform.h"
#include "dialogue/DialogueKind.h"
#include "dialogue/DialogueProgram.h"
#include "dialogue/DialogueRunner.h"
#include "dialogue/DialogueVariables.h"
#include "graph/GraphDocument.h"
#include "graph/GraphRegistry.h"
#include "io/watch/FileWatchService.h"
#include "object/Model.h"
#include "pool/TextureDataPool.h"
#include "procmat/ProceduralMaterialKind.h"
#include "mcp/McpValues.h"
#include "reload/HotReloadService.h"
#include "reload/handlers/ReloadHandlers.h"
#include "subsystem/MeshSystem.h"
#include "texture/Texture.h"
#include "Log.h"
#include "util/PngWriter.h"
#include "vfx/VfxCodec.h"
#include "vfx/VisualEffectDocument.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <functional>
#include <thread>

namespace jasperengine::editor {

    // the queue of the scenes' model reloads, which the editor's frames run (Project::refreshFbxImports)
    struct ModelReloadTestAccess {
        static void queue(Project& project, const std::filesystem::path& fbx) { project.queueModelReload(fbx); }
        static std::filesystem::path apply(Project& project) { return project.applyModelReloads(true); }
    };

}

namespace HotReloadServiceTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::test;

namespace fs = std::filesystem;

namespace {

    void hotReloadServiceWriteText(const fs::path& path, const std::string& text) {
        fs::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << text;
    }

    void writeSolidPng(const fs::path& path, unsigned char r, unsigned char g, unsigned char b) {
        std::vector<unsigned char> pixels;
        for (int i = 0; i < 4 * 4; i++) pixels.insert(pixels.end(), {r, g, b, 255});
        ASSERT_TRUE(writePng(path, 4, 4, 4, pixels.data(), 4 * 4));
    }

    class HotReloadServiceTests : public ::testing::Test {
    protected:
        TempDir dir;
        Project project;
        HotReloadService& service = HotReloadService::get();

        void SetUp() override {
            editor::test::ensureEngine();
            std::string error;
            ASSERT_TRUE(project.createProjectAt(dir.path() / "HotReload", "HotReload", &error)) << error;
            // (a project resets the engine's settings: textures load on this thread from here)
            Engine::setAsyncLoading(false);
            service.attach(project);
        }
        void TearDown() override {
            service.detach();
            // closes the project's scenes as a project switch does
            project.releaseScenes();
        }
        // what the editor's loop does with the watcher running (App::pollExternalChanges),
        // until `done` or `limit`
        bool pumpUntil(const std::function<bool()>& done, std::chrono::milliseconds limit) {
            const auto end = std::chrono::steady_clock::now() + limit;
            while (std::chrono::steady_clock::now() < end) {
                FileWatchService::get().pump(50.0);
                service.update();
                project.updateAssetScan();
                if (done()) return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            return done();
        }
        // what the editor's frames do: adopt finished reloads, until none is left
        void settle(std::chrono::milliseconds limit = std::chrono::milliseconds(5000)) {
            const auto end = std::chrono::steady_clock::now() + limit;
            do {
                service.update();
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            } while (!service.idle() && std::chrono::steady_clock::now() < end);
            service.update();
        }
    };

}

TEST_F(HotReloadServiceTests, TextureFailureKeepsTheOldOneAndRetriesOnce) {
    const fs::path file = project.getProjectPath() / "assets" / "hr" / "tex.png";
    writeSolidPng(file, 255, 0, 0);
    Texture texture(file.string());
    ASSERT_TRUE(texture.load());
    const std::string id = texture.getId();
    const uint32_t generation = TextureDataPool::generation(id);

    // a file that is not an image any more
    hotReloadServiceWriteText(file, "not a png");
    const auto started = std::chrono::steady_clock::now();
    ApplyResult result = service.apply(ChangeSet::fromPaths({file}), ApplyOptions());
    ASSERT_EQ(result.pending.size(), 1u);
    settle();
    HotReloadService::Record record;
    ASSERT_TRUE(service.lastRecordOf("assets/hr/tex.png", record));
    EXPECT_FALSE(record.ok);
    EXPECT_EQ(record.attempts, 2) << "a failure is tried once more";
    EXPECT_GE(std::chrono::steady_clock::now() - started, std::chrono::milliseconds(500)) << "after 500 ms";
    EXPECT_EQ(TextureDataPool::generation(id), generation) << "the old pixels stay";
    EXPECT_EQ(static_cast<unsigned char*>(texture.getData().getData())[0], 255);
    bool problem = false;
    for (const Json& item : service.takeLateProblems()) problem = problem || item.value("path", std::string()) == "assets/hr/tex.png";
    EXPECT_TRUE(problem) << "a problem names the file";

    // and a good file after it reloads (generation up, every copy sees it)
    writeSolidPng(file, 0, 255, 0);
    service.apply(ChangeSet::fromPaths({file}), ApplyOptions());
    settle();
    ASSERT_TRUE(service.lastRecordOf("assets/hr/tex.png", record));
    EXPECT_TRUE(record.ok);
    EXPECT_EQ(TextureDataPool::generation(id), generation + 1);
    ASSERT_TRUE(texture.load());
    EXPECT_EQ(static_cast<unsigned char*>(texture.getData().getData())[1], 255);
}

namespace {

    // the journal change `sequence` of `file` (what the watcher delivers and McpAutoSync passes on)
    ChangeSet journalChange(const fs::path& file, uint64_t sequence) {
        ChangeSet set = ChangeSet::fromPaths({file});
        set.changes[0].sequence = sequence;
        return set;
    }

    void setMtime(const fs::path& file, fs::file_time_type time) {
        std::error_code ec;
        fs::last_write_time(file, time, ec);
        ASSERT_FALSE(ec) << ec.message();
    }

    unsigned char firstTexel(Texture& texture) {
        return static_cast<unsigned char*>(texture.getData().getData())[0];
    }

}

TEST_F(HotReloadServiceTests, AppliedOnceThenCurrent) {
    const fs::path file = project.getProjectPath() / "assets" / "hr" / "once.png";
    writeSolidPng(file, 10, 20, 30);
    Texture texture(file.string());
    ASSERT_TRUE(texture.load());
    writeSolidPng(file, 40, 50, 60);
    const uint64_t before = service.reloadCount();
    service.apply(journalChange(file, 7), ApplyOptions());
    settle();
    EXPECT_EQ(service.reloadCount(), before + 1);
    // the same journal change again (an MCP call's pick-up of what the watcher reloaded, just
    // after the save): reported, not redone
    ApplyResult again = service.apply(journalChange(file, 7), ApplyOptions());
    EXPECT_TRUE(again.pending.empty());
    ASSERT_EQ(again.reloaded.size(), 1u);
    EXPECT_EQ(again.reloaded[0]["path"], "assets/hr/once.png");
    settle();
    EXPECT_EQ(service.reloadCount(), before + 1);
}

TEST_F(HotReloadServiceTests, SettledStampSaysCurrent) {
    const fs::path file = project.getProjectPath() / "assets" / "hr" / "settled.png";
    writeSolidPng(file, 10, 20, 30);
    Texture texture(file.string());
    ASSERT_TRUE(texture.load());
    writeSolidPng(file, 40, 50, 60);
    setMtime(file, fs::file_time_type::clock::now() - std::chrono::seconds(10));
    const uint64_t before = service.reloadCount();
    service.apply(ChangeSet::fromPaths({file}), ApplyOptions());
    settle();
    EXPECT_EQ(service.reloadCount(), before + 1);
    // the file as reloaded, stamped long after its write: a path with no journal change is current
    service.apply(ChangeSet::fromPaths({file}), ApplyOptions());
    settle();
    EXPECT_EQ(service.reloadCount(), before + 1);
}

// Two saves in one timestamp tick keep the mtime and the size: a stamp taken that close to the
// write does not say the second one is the first; the bytes do
TEST_F(HotReloadServiceTests, RacyStampComparesTheBytes) {
    const fs::path file = project.getProjectPath() / "assets" / "hr" / "racy.png";
    writeSolidPng(file, 10, 20, 30);
    Texture texture(file.string());
    ASSERT_TRUE(texture.load());

    // one tick for every save, ahead of the clock: racy however slowly the test runs (sanitizers)
    const fs::file_time_type tick = fs::file_time_type::clock::now() + std::chrono::hours(1);
    writeSolidPng(file, 40, 50, 60);
    setMtime(file, tick);
    service.apply(journalChange(file, 11), ApplyOptions());
    settle();
    ASSERT_TRUE(texture.load());
    EXPECT_EQ(firstTexel(texture), 40);

    // the next save, same size, same tick, read later through a path (no journal change) and
    // through the watcher's next journal change
    const uintmax_t size = fs::file_size(file);
    writeSolidPng(file, 70, 80, 90);
    setMtime(file, tick);
    ASSERT_EQ(fs::file_size(file), size) << "the same stat (time and size) as the save reloaded";
    const uint64_t before = service.reloadCount();
    service.apply(ChangeSet::fromPaths({file}), ApplyOptions());
    settle();
    EXPECT_EQ(service.reloadCount(), before + 1) << "a racy stamp with other bytes is not current";
    ASSERT_TRUE(texture.load());
    EXPECT_EQ(firstTexel(texture), 70);

    writeSolidPng(file, 100, 110, 120);
    setMtime(file, tick);
    ASSERT_EQ(fs::file_size(file), size);
    service.apply(journalChange(file, 12), ApplyOptions());
    settle();
    EXPECT_EQ(service.reloadCount(), before + 2) << "a new journal change of a racy stamp reloads";
    ASSERT_TRUE(texture.load());
    EXPECT_EQ(firstTexel(texture), 100);

    // the same bytes again (the watcher's change for the save a path reload already read): current
    service.apply(journalChange(file, 13), ApplyOptions());
    service.apply(ChangeSet::fromPaths({file}), ApplyOptions());
    settle();
    EXPECT_EQ(service.reloadCount(), before + 2) << "a racy stamp with the same bytes is current";

    // the editor's own write is the one it reloaded (it knows what it wrote)
    ChangeSet own = ChangeSet::fromPaths({file});
    own.changes[0].origin = ChangeOrigin::Editor;
    service.apply(own, ApplyOptions());
    settle();
    EXPECT_EQ(service.reloadCount(), before + 2);
}

TEST_F(HotReloadServiceTests, ShaderIncludeReachesOnlyItsForks) {
    const fs::path root = project.getProjectPath();
    hotReloadServiceWriteText(root / "shaders" / "lib" / "common.glsl", "float common() { return 1.0; }\n");
    hotReloadServiceWriteText(root / "shaders" / "a.vert", "#version 450\nvoid main() {}\n");
    hotReloadServiceWriteText(root / "shaders" / "a.frag", "#version 450\n#include \"lib/common.glsl\"\nvoid main() {}\n");
    hotReloadServiceWriteText(root / "shaders" / "b.vert", "#version 450\nvoid main() {}\n");
    hotReloadServiceWriteText(root / "shaders" / "b.frag", "#version 450\nvoid main() {}\n");
    const std::set<std::string> changed = {"shaders/lib/common.glsl"};
    EXPECT_TRUE(reload::shaderSourcesReach(&project, "shaders/a", 0, changed)) << "a includes it";
    EXPECT_FALSE(reload::shaderSourcesReach(&project, "shaders/b", 0, changed)) << "b does not";
    EXPECT_TRUE(reload::shaderSourcesReach(&project, "shaders/b", 0, {"shaders/b.frag"})) << "its own entry point";
}

TEST_F(HotReloadServiceTests, OpenSceneChangedOnDiskShowsTheBarAndStays) {
    SceneProject* scene = nullptr;
    for (SceneProject& candidate : project.getScenes()) {
        if (candidate.scene && !candidate.filepath.empty()) scene = &candidate;
    }
    if (!scene) {
        // a new project's scene is saved on its first save
        ASSERT_TRUE(project.saveSceneNow(project.getSelectedSceneId(), "scenes/Main.scene"));
        scene = project.getSelectedScene();
    }
    ASSERT_NE(scene, nullptr);
    const size_t entities = scene->entities.size();
    const fs::path file = project.getProjectPath() / scene->filepath;
    // another program appends to it
    {
        std::ofstream out(file, std::ios::binary | std::ios::app);
        out << "\n# edited outside\n";
    }
    service.apply(ChangeSet::fromPaths({file}), ApplyOptions());
    EXPECT_TRUE(service.hasExternalChange(scene->id)) << "the Scene view shows Reload / Keep Mine";
    EXPECT_EQ(scene->entities.size(), entities) << "never reloaded on its own";
    service.keepMine(scene->id);
    EXPECT_FALSE(service.hasExternalChange(scene->id));
}

TEST_F(HotReloadServiceTests, EditorWritesFanOutButDoNotTouchScenes) {
    SceneProject* scene = project.getSelectedScene();
    ASSERT_NE(scene, nullptr);
    if (scene->filepath.empty()) {
        ASSERT_TRUE(project.saveSceneNow(scene->id, "scenes/Main.scene"));
    }
    FileChange change;
    change.kind = FileChangeKind::Modified;
    change.path = project.getProjectPath() / project.getScene(scene->id)->filepath;
    change.origin = ChangeOrigin::Editor;
    ChangeSet set;
    set.changes.push_back(change);
    service.apply(set, ApplyOptions());
    EXPECT_FALSE(service.hasExternalChange(scene->id)) << "the editor's own save is no external change";
}

// S90 review I4: the editor's own writes of a graph file (an agent's write_file, a delete in the Project
// window) reach its open document, which then never writes a deleted file back
TEST_F(HotReloadServiceTests, EditorWritesAndDeletesReachAnOpenGraph) {
    graph::GraphKindDesc kind;
    kind.id = "reload_test";
    kind.fileExtension = ".rtgraph";
    graph::NodeTypeDesc box;
    box.id = "box";
    kind.nodeTypes = {box};
    graph::GraphRegistry::get().registerKind(kind);
    const fs::path file = project.getProjectPath() / "assets" / "flow.rtgraph";
    auto graphText = [](const std::string& nodes) {
        return R"({"formatVersion": 1, "kind": "reload_test", "kindVersion": 1, "nextId": 9, "nodes": [)" + nodes + R"(], "edges": []})";
    };
    hotReloadServiceWriteText(file, graphText(R"({"id": "n1", "type": "box", "position": [0, 0]})"));
    std::string error;
    std::shared_ptr<GraphDocument> document = GraphDocument::open(&project, file.string(), &error);
    ASSERT_TRUE(document) << error;

    auto apply = [&](FileChangeKind changeKind) {
        FileChange change;
        change.kind = changeKind;
        change.path = file;
        change.origin = ChangeOrigin::Editor;
        ChangeSet set;
        set.changes.push_back(change);
        service.apply(set, ApplyOptions());
    };
    hotReloadServiceWriteText(file, graphText(R"({"id": "n1", "type": "box", "position": [0, 0]}, {"id": "n2", "type": "box", "position": [9, 9]})"));
    apply(FileChangeKind::Modified);
    EXPECT_EQ(document->graph().nodes.size(), 2u) << "write_file's content reached the document";

    fs::remove(file);
    apply(FileChangeKind::Removed);
    EXPECT_FALSE(document->editable()) << "a deleted file's document is read-only";
    EXPECT_FALSE(document->apply({{"moveNodes", {{"positions", {{"n1", {5, 5}}}}}}}, "", &error));
    EXPECT_FALSE(fs::exists(file)) << "never written back";
    GraphDocument::closeAll();
    graph::GraphRegistry::get().unregisterKind("reload_test");
}

// VFX AC43: another program's write of a .vfx reloads its open document; the document's listeners
// and the observers (previews, live instances) hear it as a change on disk
TEST_F(HotReloadServiceTests, VisualEffectChangeReloadsItsOpenDocument) {
    std::string error;
    std::shared_ptr<vfxedit::VisualEffectDocument> document =
        vfxedit::VisualEffectDocuments::create(&project, "assets/fx/blast.vfx", nullptr, "", &error);
    ASSERT_TRUE(document) << error;
    vfxedit::VfxChangeOrigin heard = vfxedit::VfxChangeOrigin::Person;
    const int listener = document->addListener([&](vfxedit::VfxChangeOrigin origin) { heard = origin; });
    int observed = 0;
    const int observer = vfxedit::VisualEffectDocuments::addObserver([&](const fs::path&, vfxedit::VfxChangeOrigin) { observed++; });

    vfx::VfxDocument changed = document->doc();
    changed.duration = 0.75f;
    hotReloadServiceWriteText(document->absolutePath(), vfx::VfxCodec::write(changed));
    service.apply(ChangeSet::fromPaths({document->absolutePath()}), ApplyOptions());
    settle();
    EXPECT_EQ(document->doc().duration, 0.75f) << "the open document took the file";
    EXPECT_EQ(heard, vfxedit::VfxChangeOrigin::Disk);
    EXPECT_EQ(observed, 1);
    HotReloadService::Record record;
    ASSERT_TRUE(service.lastRecordOf("assets/fx/blast.vfx", record));
    EXPECT_EQ(record.kind, "vfx");
    EXPECT_TRUE(record.ok);

    vfxedit::VisualEffectDocuments::removeObserver(observer);
    document->removeListener(listener);
    vfxedit::VisualEffectDocuments::closeAll();
}

TEST(ModelReloadTests, HierarchyMismatchIsReportedNotRebuilt) {
    editor::test::ensureEngine();
    TempDir dir;
    const fs::path file = dir.path() / "model.gltf";
    auto gltf = [](const std::string& nodes, const std::string& roots) {
        return "{\"asset\": {\"version\": \"2.0\"}, \"scene\": 0, \"scenes\": [{\"nodes\": [" + roots + "]}], \"nodes\": [" + nodes + "]}";
    };
    hotReloadServiceWriteText(file, gltf("{\"name\": \"Root\", \"children\": [1]}, {\"name\": \"Arm\"}", "0"));
    std::shared_ptr<MeshSystem::ModelReload> first = MeshSystem::parseModelForReload(file.string());
    MeshSystem::adoptModelReload(first);   // what the scene loaded

    // the same nodes with other contents: rebuilt in place
    hotReloadServiceWriteText(file, gltf("{\"name\": \"Root\", \"children\": [1], \"translation\": [1, 0, 0]}, {\"name\": \"Arm\"}", "0"));
    std::string why;
    EXPECT_TRUE(MeshSystem::modelHierarchyMatches(*MeshSystem::parseModelForReload(file.string()), why)) << why;

    // a node more: no rebuild, a reason that names it
    hotReloadServiceWriteText(file, gltf("{\"name\": \"Root\", \"children\": [1, 2]}, {\"name\": \"Arm\"}, {\"name\": \"Leg\"}", "0"));
    EXPECT_FALSE(MeshSystem::modelHierarchyMatches(*MeshSystem::parseModelForReload(file.string()), why));
    EXPECT_NE(why.find("nodes"), std::string::npos) << why;

    // a broken file throws with the parser's message (the reload keeps the old one)
    hotReloadServiceWriteText(file, "{ not json");
    EXPECT_THROW(MeshSystem::parseModelForReload(file.string()), std::runtime_error);
}

namespace {

    // Root > Arm (a triangle), and Leg (a triangle) under Root when `leg`; Root marked as the
    // model's own GameObject (Collapse Single Root, spec S94 F51) when `collapsed`
    void writeArmModel(const fs::path& file, bool leg, bool collapsed) {
        editor::test::GltfBuild build;
        nlohmann::ordered_json primitive = {{"attributes", {{"POSITION", build.addFloats({0, 0, 0, 1, 0, 0, 0, 1, 0}, 3, 34962, true)}}},
                                            {"indices", build.addIndices({0, 1, 2}, 5123)}};
        build.json["meshes"].push_back({{"name", "Tri"}, {"primitives", {primitive}}});
        nlohmann::ordered_json root = {{"name", "Root"}, {"translation", {0.0, 0.9, 0.0}}, {"children", leg ? nlohmann::ordered_json::array({1, 2}) : nlohmann::ordered_json::array({1})}};
        build.json["nodes"] = nlohmann::ordered_json::array({root, {{"name", "Arm"}, {"mesh", 0}}});
        if (leg) build.json["nodes"].push_back({{"name", "Leg"}, {"mesh", 0}});
        nlohmann::ordered_json scene = {{"nodes", {0}}};
        if (collapsed) scene["extras"] = {{"jasperengineModelRoot", true}};
        build.json["scenes"] = nlohmann::ordered_json::array({scene});
        build.json["scene"] = 0;
        const std::vector<uint8_t> bytes = build.glb();
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary | std::ios::trunc).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }

    Entity hotReloadNamed(Scene& scene, Entity root, const std::string& name) {
        for (Entity child : anim::getChildren(&scene, root)) {
            if (scene.getEntityName(child) == name) return child;
            const Entity below = hotReloadNamed(scene, child, name);
            if (below != NULL_ENTITY) return below;
        }
        return NULL_ENTITY;
    }

    // a GameObject the user hangs on a model node
    Entity hangHat(Scene& scene, Entity node) {
        const Entity hat = scene.createUserEntity();
        scene.addComponent<Transform>(hat);
        scene.setEntityName(hat, "Hat");
        scene.addEntityChild(node, hat, false);
        return hat;
    }

}

TEST(ModelReloadTests, ANodeAddedKeepsWhatTheUserHungOnTheOthers) {
    // main's rule: a reload pairs the GameObjects by name, so the user's additions stay
    editor::test::ensureEngine();
    TempDir dir;
    const fs::path file = dir.path() / "arm.glb";
    writeArmModel(file, false, false);
    Scene scene;
    Model model(&scene);
    model.setPreserveHierarchy(true);
    std::shared_ptr<MeshSystem> meshes = scene.getSystem<MeshSystem>();
    ASSERT_TRUE(meshes->loadGLTF(model.getEntity(), file.string()));
    const Entity arm = hotReloadNamed(scene, model.getEntity(), "Arm");
    ASSERT_NE(arm, NULL_ENTITY);
    const Entity hat = hangHat(scene, arm);

    writeArmModel(file, true, false);
    MeshSystem::adoptModelReload(MeshSystem::parseModelForReload(file.string()));
    EXPECT_TRUE(meshes->reloadModelFile(file.string()));
    meshes->createOrUpdateModel(model.getEntity(), scene.getComponent<ModelComponent>(model.getEntity()),
                                scene.getComponent<MeshComponent>(model.getEntity()));
    EXPECT_TRUE(scene.isEntityCreated(arm)) << "the Arm GameObject is the one it was";
    ASSERT_TRUE(scene.isEntityCreated(hat));
    EXPECT_EQ(scene.getComponent<Transform>(hat).parent, arm) << "the user's Hat stays on it";
}

TEST(ModelReloadTests, ACollapseChangeIsLeftToTheImportsReload) {
    // Collapse Single Root turned on, then off: every node moves under the model, so the hot
    // reload neither calls it the same hierarchy nor pairs its GameObjects by name (the editor's
    // reload of the import rebuilds them and puts the user's additions back, ModelLoadCmd)
    editor::test::ensureEngine();
    for (bool collapsedBefore : {false, true}) {
        SCOPED_TRACE(collapsedBefore ? "turned off" : "turned on");
        TempDir dir;
        const fs::path file = dir.path() / "arm.glb";
        writeArmModel(file, false, collapsedBefore);
        Scene scene;
        Model model(&scene);
        model.setPreserveHierarchy(true);
        std::shared_ptr<MeshSystem> meshes = scene.getSystem<MeshSystem>();
        ASSERT_TRUE(meshes->loadGLTF(model.getEntity(), file.string()));
        const Entity arm = hotReloadNamed(scene, model.getEntity(), "Arm");
        ASSERT_NE(arm, NULL_ENTITY);
        const Entity hat = hangHat(scene, arm);
        const auto loaded = scene.getComponent<ModelComponent>(model.getEntity()).gltfModel;

        writeArmModel(file, false, !collapsedBefore);
        std::shared_ptr<MeshSystem::ModelReload> parsed = MeshSystem::parseModelForReload(file.string());
        std::string why;
        EXPECT_FALSE(MeshSystem::modelHierarchyMatches(*parsed, why));
        EXPECT_NE(why.find("Collapse Single Root"), std::string::npos) << why;
        MeshSystem::adoptModelReload(parsed);
        EXPECT_FALSE(meshes->reloadModelFile(file.string())) << "no GameObject of the other layout reloads";
        EXPECT_EQ(scene.getComponent<ModelComponent>(model.getEntity()).gltfModel, loaded);
        EXPECT_TRUE(scene.isEntityCreated(arm));
        ASSERT_TRUE(scene.isEntityCreated(hat));
        EXPECT_EQ(scene.getComponent<Transform>(hat).parent, arm);
    }
}

TEST_F(HotReloadServiceTests, AQueuedModelReloadSaysLoadingUntilItRuns) {
    // #992: a new import of an FBX reaches the scenes' models on a later frame (applyModelReloads); in
    // between, a model of it is not the file as it is, and get_model_info / get_entity say loading
    SceneProject* scene = project.getSelectedScene();
    ASSERT_NE(scene, nullptr);
    ASSERT_NE(scene->scene, nullptr);
    const fs::path fbx = (project.getAssetsPath() / "models" / "crate.fbx").lexically_normal();
    hotReloadServiceWriteText(fbx, "; an FBX the test never converts");
    const Entity entity = scene->scene->createUserEntity();
    scene->scene->addComponent<Transform>(entity);
    scene->scene->addComponent<ModelComponent>(entity);
    scene->scene->getComponent<ModelComponent>(entity).filename = std::string("models/crate.fbx");
    EXPECT_FALSE(project.isModelReloadPending("models/crate.fbx"));
    EXPECT_FALSE(mcp::McpValues::isModelLoading(&project, scene->id, entity));

    ModelReloadTestAccess::queue(project, fbx);
    EXPECT_TRUE(project.isModelReloadPending("models/crate.fbx")) << "the reload has not run";
    EXPECT_TRUE(mcp::McpValues::isModelLoading(&project, scene->id, entity)) << "get_model_info says loading";

    // nothing of it is loaded, so the reload has nothing to wait for and ends here
    EXPECT_TRUE(ModelReloadTestAccess::apply(project).empty());
    EXPECT_FALSE(project.isModelReloadPending("models/crate.fbx"));
    EXPECT_FALSE(mcp::McpValues::isModelLoading(&project, scene->id, entity));
    scene->scene->destroyEntity(entity);
}

TEST(HotReloadKinds, FilesByKind) {
    EXPECT_EQ(reload::kindOf("a/b.PNG"), "texture");
    EXPECT_EQ(reload::kindOf("a/b.svg"), "texture");
    EXPECT_EQ(reload::kindOf("a/b.cube"), "texture");
    EXPECT_EQ(reload::kindOf("a/b.glb"), "model");
    EXPECT_EQ(reload::kindOf("a/b.material"), "material");
    EXPECT_EQ(reload::kindOf("a/b.glsl"), "shader");
    EXPECT_EQ(reload::kindOf("a/b.ogg"), "audio");
    EXPECT_EQ(reload::kindOf("a/b.ttf"), "font");
    EXPECT_EQ(reload::kindOf("a/b.lua"), "script");
    EXPECT_EQ(reload::kindOf("a/b.css"), "ui");
    EXPECT_EQ(reload::kindOf("a/b.scene"), "scene");
    EXPECT_EQ(reload::kindOf("a/b.prefab"), "prefab");
    EXPECT_EQ(reload::kindOf("a/b.shake"), "animation") << "Shake Presets: read again, their problems reported";
    EXPECT_EQ(reload::kindOf("a/b.vfx"), "vfx");
    EXPECT_EQ(reload::kindOf("project.yaml"), "project");
    EXPECT_EQ(reload::kindOf("a/b.bin"), "");
    EXPECT_TRUE(reload::isEditorOwnedFile("assets/terrain_maps/terrain_edit_height.png"));
    EXPECT_FALSE(reload::isEditorOwnedFile("assets/maps/terrain_edit_height.png"));
}

TEST(HotReloadKinds, ChangeSetFromPathsAsksTheDisk) {
    TempDir dir;
    hotReloadServiceWriteText(dir.path() / "there.txt", "x");
    ChangeSet set = ChangeSet::fromPaths({dir.path() / "there.txt", dir.path() / "gone.txt"});
    ASSERT_EQ(set.changes.size(), 2u);
    EXPECT_EQ(set.changes[0].kind, FileChangeKind::Modified);
    EXPECT_EQ(set.changes[1].kind, FileChangeKind::Removed);
    EXPECT_EQ(set.changes[0].origin, ChangeOrigin::External);
}

// S04's identity follows a rename made by another program through the watcher alone: the
// database looks at the disk when a batch arrives (no poll), the GUID stays with the file and
// the old path no longer resolves. With the meta carried along (git mv), and without it (a file
// manager renaming the image only: the orphan meta is adopted, S04 R5).
TEST_F(HotReloadServiceTests, ExternalRenameKeepsTheGuidThroughTheWatcher) {
    AssetDatabase& database = project.getAssetDatabase();
    const fs::path folder = project.getProjectPath() / "assets" / "hr";
    writeSolidPng(folder / "hero.png", 10, 20, 30);
    writeSolidPng(folder / "villain.png", 40, 50, 60);
    project.refreshAssetDatabase(true);
    // R5 gives the orphan meta to the renamed file by the content hash the index has of the old
    // one (without a hash it needs the same file name, which a rename never keeps). The hashes
    // are computed in the background after the refresh: a loaded machine had not done the
    // villain's yet when it was renamed, and the villain got a new identity.
    database.waitForBackgroundWork();
    const std::string hero = database.getGuid("assets/hr/hero.png");
    const std::string villain = database.getGuid("assets/hr/villain.png");
    ASSERT_FALSE(hero.empty());
    ASSERT_FALSE(villain.empty());
    ASSERT_TRUE(fs::exists(folder / "hero.png.meta"));

    service.startWatching(project);
    ASSERT_TRUE(FileWatchService::get().isAttached());
    ASSERT_TRUE(FileWatchService::get().flush(std::chrono::milliseconds(5000)));

    fs::rename(folder / "hero.png", folder / "hero_moved.png");
    fs::rename(folder / "hero.png.meta", folder / "hero_moved.png.meta");
    fs::rename(folder / "villain.png", folder / "villain_moved.png");
    const bool followed = pumpUntil([&]() {
        return database.getPath(hero).generic_string() == "assets/hr/hero_moved.png" &&
               database.getPath(villain).generic_string() == "assets/hr/villain_moved.png";
    }, std::chrono::milliseconds(10000));
    service.stopWatching();
    ASSERT_TRUE(followed) << "hero at " << database.getPath(hero) << ", villain at " << database.getPath(villain);
    EXPECT_EQ(database.getGuid("assets/hr/hero_moved.png"), hero);
    EXPECT_EQ(database.getGuid("assets/hr/villain_moved.png"), villain);
    EXPECT_TRUE(database.getGuid("assets/hr/hero.png").empty());
    EXPECT_TRUE(database.getGuid("assets/hr/villain.png").empty());
    // the orphan meta went with its file
    EXPECT_TRUE(fs::exists(folder / "villain_moved.png.meta"));
    EXPECT_FALSE(fs::exists(folder / "villain.png.meta"));
}

// Without the watcher nothing looks at the disk on its own any more (S04's 2 s poll is gone):
// only a forced refresh (Assets > Refresh, a tool answering from the database) sees a rename
TEST_F(HotReloadServiceTests, NoAssetPollWithoutTheWatcher) {
    AssetDatabase& database = project.getAssetDatabase();
    const fs::path folder = project.getProjectPath() / "assets" / "hr";
    writeSolidPng(folder / "still.png", 1, 2, 3);
    project.refreshAssetDatabase(true);
    const std::string guid = database.getGuid("assets/hr/still.png");
    ASSERT_FALSE(guid.empty());

    fs::rename(folder / "still.png", folder / "still_moved.png");
    fs::rename(folder / "still.png.meta", folder / "still_moved.png.meta");
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(3000);
    while (std::chrono::steady_clock::now() < end) {
        project.updateAssetScan();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    EXPECT_EQ(database.getPath(guid).generic_string(), "assets/hr/still.png") << "something polled";
    project.refreshAssetDatabase(true);
    EXPECT_EQ(database.getPath(guid).generic_string(), "assets/hr/still_moved.png");
}

// #607: a .procmat edited while the editor was closed says what the bake will refuse when the project
// opens (the next MCP call's problems, the Console once), and the watcher's import of a change says it too
TEST_F(HotReloadServiceTests, AGraphEditedWhileClosedIsReportedWhenTheProjectOpens) {
    procmat::registerProceduralMaterialKind();
    const fs::path file = project.getProjectPath() / "assets" / "mats" / "offline.procmat";
    const std::string noOutput = R"({"formatVersion": 1, "kind": "procedural_material", "kindVersion": 1, "nextId": 3,
        "nodes": [{"id": "n1", "type": "perlin", "position": [0, 0]}], "edges": []})";
    hotReloadServiceWriteText(file, noOutput);
    // the project opens again
    service.detach();
    service.attach(project);
    Json reported = Json::array();
    const auto hasNoOutput = [](const Json& problems) {
        return std::any_of(problems.begin(), problems.end(), [](const Json& p) {
            return p.value("path", std::string()) == "assets/mats/offline.procmat" && p.value("code", std::string()) == "no-output" && p.value("severity", std::string()) == "error";
        });
    };
    EXPECT_TRUE(pumpUntil([&]() {
        for (const Json& problem : service.takeLateProblems()) reported.push_back(problem);
        return hasNoOutput(reported);
    }, std::chrono::milliseconds(15000))) << "the open check reports it: " << reported.dump();
    for (const Json& problem : reported) {
        if (problem.value("code", std::string()) == "no-output") {
            EXPECT_FALSE(problem.value("suggestion", std::string()).empty()) << "with the fix";
        }
    }
    // the watcher's import of the same file: the same error
    Json imported = Json::array();
    reload::addGraphFileProblems(project, file, imported);
    EXPECT_TRUE(hasNoOutput(imported)) << imported.dump();
}

// #607: the Console's line comes once per content (the open check, then the watcher only for a change),
// and a project without graph files costs the open check nothing
TEST_F(HotReloadServiceTests, AGraphsErrorsReachTheConsoleOncePerContent) {
    EXPECT_TRUE(pumpUntil([&]() { return !service.graphScanRunning(); }, std::chrono::milliseconds(15000)));
    EXPECT_EQ(service.graphFilesScanned(), 0u) << "no graph file, nothing read";
    procmat::registerProceduralMaterialKind();
    const fs::path file = project.getProjectPath() / "assets" / "mats" / "logged.procmat";
    const auto withScale = [](int scale) {
        return R"({"formatVersion": 1, "kind": "procedural_material", "kindVersion": 1, "nextId": 5, "nodes": [
            {"id": "n1", "type": "perlin", "position": [0, 0], "params": {"scale_x": )" + std::to_string(scale) + R"(}},
            {"id": "n2", "type": "material_output", "position": [300, 0]}],
            "edges": [{"id": "e3", "from": {"node": "n1", "port": "output"}, "to": {"node": "n2", "port": "base_color"}}]})";
    };
    hotReloadServiceWriteText(file, withScale(100));
    const fs::path root = project.getProjectPath();
    reload::GraphFileFindings found = reload::graphFileFindings(root, file);
    EXPECT_NE(found.consoleLine.find("node 'n1'"), std::string::npos) << found.consoleLine;
    EXPECT_NE(found.consoleLine.find("scale_x"), std::string::npos) << found.consoleLine;
    EXPECT_TRUE(reload::logGraphFindings(found));
    EXPECT_FALSE(reload::logGraphFindings(reload::graphFileFindings(root, file))) << "the same content: not again";
    hotReloadServiceWriteText(file, withScale(200));
    EXPECT_TRUE(reload::logGraphFindings(reload::graphFileFindings(root, file))) << "a new content with errors: again";
    hotReloadServiceWriteText(file, withScale(8));
    found = reload::graphFileFindings(root, file);
    EXPECT_TRUE(found.consoleLine.empty());
    EXPECT_FALSE(reload::logGraphFindings(found));
    hotReloadServiceWriteText(file, withScale(200));
    EXPECT_TRUE(reload::logGraphFindings(reload::graphFileFindings(root, file))) << "broken again after a fix: told again";
}

// dialogue-graphs.md R12, AC9: a dialogue edited while a runner plays it: the presented line's new
// text reaches onLine again; once its node is deleted the runner stops with a warning naming it
TEST_F(HotReloadServiceTests, DialogueEditInPlayKeepsTheRunner) {
    dialogue::registerDialogueKind();
    dialogue::Programs::clear();
    dialogue::Variables::reset();
    const fs::path file = project.getProjectPath() / "assets" / "talk.dialogue";
    auto dialogueText = [](const std::string& lines) {
        return R"({"formatVersion": 1, "kind": "dialogue", "kindVersion": 1, "nextId": 9, "nodes": [)"
               R"({"id": "n1", "type": "entry", "position": [0, 0], "params": {"name": "start"}})" + lines +
               R"(], "edges": [{"id": "e5", "from": {"node": "n1", "port": "next"}, "to": {"node": "n2", "port": "in"}}],)"
               R"( "metadata": {"namespace": "talk"}})";
    };
    const std::string line = R"(, {"id": "n2", "type": "line", "position": [200, 0], "params": {"speaker": "guard", "text": "%TEXT%"}})";
    auto withText = [&](const std::string& text) {
        std::string out = line;
        out.replace(out.find("%TEXT%"), 6, text);
        return dialogueText(out);
    };
    hotReloadServiceWriteText(file, withText("Halt."));
    std::string error;
    std::shared_ptr<const dialogue::Program> program = dialogue::Programs::load(file.string(), &error);
    ASSERT_TRUE(program) << error;
    dialogue::Runner runner;
    std::vector<std::string> lines;
    runner.onLine = [&](dialogue::Runner&, const dialogue::Line& shown) { lines.push_back(shown.text); };
    runner.setDialogue(program);
    ASSERT_TRUE(runner.start());
    ASSERT_EQ(lines, std::vector<std::string>{"Halt."});

    auto apply = [&]() {
        FileChange change;
        change.kind = FileChangeKind::Modified;
        change.path = file;
        change.origin = ChangeOrigin::External;
        ChangeSet set;
        set.changes.push_back(change);
        service.apply(set, ApplyOptions());
    };
    hotReloadServiceWriteText(file, withText("Halt! Who goes there?"));
    apply();
    EXPECT_EQ(lines, (std::vector<std::string>{"Halt.", "Halt! Who goes there?"})) << "the presented line is sent again";
    EXPECT_EQ(runner.getState(), dialogue::RunnerState::Line);
    EXPECT_EQ(runner.getCurrentNode(), "n2");

    std::vector<std::string> warnings;
    const LogListenerId listener = Log::addListener([&](const jasperengine::LogEntry& entry) {
        if (entry.level == LogLevel::Warn && entry.message.find("n2") != std::string::npos) warnings.push_back(entry.message);
    });
    std::string ended = "-";
    runner.onEnd = [&](dialogue::Runner&, const std::string& result) { ended = result; };
    hotReloadServiceWriteText(file, dialogueText(""));
    apply();
    Log::removeListener(listener);
    EXPECT_EQ(runner.getState(), dialogue::RunnerState::Ended);
    EXPECT_EQ(ended, "");
    ASSERT_EQ(warnings.size(), 1u);
    EXPECT_NE(warnings[0].find("gone"), std::string::npos) << warnings[0];
    dialogue::Programs::clear();
}

}  // namespace HotReloadServiceTest_cpp
