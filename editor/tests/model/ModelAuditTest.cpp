// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Spec S53 R5, R18: a model that requires an extension the engine cannot read reads as failed
// (its cook status, no measured numbers), and shows the loader's finding once, though the cook's
// record names the file by its asset path and the last load by its absolute path.

#include <gtest/gtest.h>

#include "support/EditorTestSupport.h"
#include "support/TestTempDir.h"

#include "model/ModelAudit.h"
#include "model/ModelCookQueue.h"

#include "json.hpp"

#include <algorithm>
#include <fstream>
#include <memory>

namespace ModelAuditTest_cpp {

namespace fs = std::filesystem;
using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::test;

TEST(ModelAudit, AnUnreadRequiredExtensionFailsAndShowsOneFinding){
    jasperengine::test::TestTempDir dir{"model-audit-unread"};
    fs::copy(fs::path(JASPER_TEST_REPO_DIR) / "tools/fixtures/textures", dir.path(), fs::copy_options::recursive | fs::copy_options::overwrite_existing);
    const nlohmann::ordered_json gltf = {{"asset", {{"version", "2.0"}}}, {"extensionsUsed", {"VENDOR_required_test"}},
            {"extensionsRequired", {"VENDOR_required_test"}}, {"meshes", nlohmann::ordered_json::array()}};
    const fs::path file = dir.path() / "assets" / "models" / "unread.gltf";
    std::ofstream(file) << gltf.dump();
    auto project = std::make_unique<Project>();
    project->setSkipProjectLock(true);
    ASSERT_TRUE(project->loadProject(dir.path(), false));
    project->getAssetIndex().waitUntilReady();
    ModelCookQueue& queue = ModelCookQueue::get();
    queue.attach(project.get());
    const std::string assetPath = "models/unread.gltf";
    ASSERT_TRUE(queue.waitFor({assetPath}, {ModelFamily::Desktop}, 60.0));

    // what a load of the source reports, by its absolute path
    GltfDiagnostic loaded;
    loaded.severity = GltfDiagnosticSeverity::Error;
    loaded.extension = "VENDOR_required_test";
    loaded.message = "glTF " + file.generic_string() + " requires VENDOR_required_test, which the engine does not read; it is loaded without it";
    loaded.fix = "export the model again without VENDOR_required_test";
    ModelLoadDiagnostics::set(file.generic_string(), {loaded});

    const ModelAuditRow row = ModelAudit::row(*project, assetPath, ModelFamily::Desktop);
    EXPECT_EQ(row.status(), "failed");
    ASSERT_TRUE(row.hasState);
    EXPECT_EQ(row.state.status, ModelCookStatus::Failed);
    EXPECT_EQ(row.diagnostics.size(), 1u) << "the cook's record and the last load name one finding";
    const long long errors = std::count_if(row.issues.begin(), row.issues.end(), [](const ModelIssue& issue){ return issue.severity == "error"; });
    EXPECT_EQ(errors, 1);
    ASSERT_FALSE(row.issues.empty());
    EXPECT_EQ(row.issues[0].code, "gltf-required-extension");
    const nlohmann::json json = nlohmann::json::parse(ModelAudit::toJson(row, true).dump());
    EXPECT_EQ(json["status"], "failed");
    EXPECT_EQ(json["cook"]["status"], "failed");
    EXPECT_FALSE(json["cook"].contains("record"));

    ModelLoadDiagnostics::clear(file.generic_string());
    queue.attach(nullptr);
    closeProject(*project);
}

// The cook's surface checks (ModelCookRecord::openMeshes, facetedMeshes) as Audit issues: open
// edges always informational (#585: a kit pillar without its top), faceted normals offering
// Normals Calculate while the normals are imported (#376)
TEST(ModelAudit, OpenEdgesAndFacetedNormalsAreInformational){
    ModelAuditRow row;
    row.assetPath = "models/kit.glb";
    row.headerRead = true;
    row.hasState = true;
    row.state.status = ModelCookStatus::Cooked;
    row.state.record.openMeshes = {"Pillar: 4 open edges"};
    row.state.record.facetedMeshes = {"Bottle: 15 of 16 soft edges drawn hard"};
    row.resolved.normals = ModelNormals::Import;
    auto find = [](const std::vector<ModelIssue>& issues, const std::string& code) -> const ModelIssue* {
        for (const ModelIssue& issue : issues)
            if (issue.code == code) return &issue;
        return nullptr;
    };

    std::vector<ModelIssue> issues = ModelAudit::issues(row);
    const ModelIssue* open = find(issues, "mesh-open-edges");
    ASSERT_NE(open, nullptr);
    EXPECT_EQ(open->severity, "info");
    EXPECT_EQ(open->fix, ModelIssue::Fix::None);
    EXPECT_NE(open->message.find("Pillar: 4 open edges"), std::string::npos) << open->message;
    const ModelIssue* faceted = find(issues, "mesh-faceted");
    ASSERT_NE(faceted, nullptr);
    EXPECT_EQ(faceted->severity, "info");
    EXPECT_EQ(faceted->fix, ModelIssue::Fix::Settings);
    EXPECT_EQ(faceted->settings, Json({{"normals", "calculate"}}));
    EXPECT_NE(faceted->message.find("Bottle"), std::string::npos) << faceted->message;

    // calculated normals have nothing to fix; a stale record tells nothing until its recook
    row.resolved.normals = ModelNormals::Calculate;
    EXPECT_EQ(find(ModelAudit::issues(row), "mesh-faceted"), nullptr);
    row.state.stale = true;
    EXPECT_EQ(find(ModelAudit::issues(row), "mesh-open-edges"), nullptr);

    const nlohmann::json record = nlohmann::json::parse(ModelAudit::recordJson(row.state.record).dump());
    EXPECT_EQ(record["open_meshes"], nlohmann::json::array({"Pillar: 4 open edges"}));
    EXPECT_EQ(record["faceted_meshes"], nlohmann::json::array({"Bottle: 15 of 16 soft edges drawn hard"}));
}

}  // namespace ModelAuditTest_cpp
