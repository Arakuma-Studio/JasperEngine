// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The target GPUs of a project (docs/specs/S108-shader-cost.md R14-R18, AC9): the defaults without a key, the list's
// rules, the names a phone gives its GPU, project.yaml, and each edit one undo step.

#include "shadercost/ShaderCostSettings.h"

#include "Project.h"
#include "TempDir.h"
#include "command/CommandHistory.h"
#include "command/type/ProjectSettingsValuesCmd.h"
#include "device/GpuTierDatabase.h"
#include "project/ProjectSettings.h"
#include "settings/SettingsRegistry.h"

#include "yaml-cpp/yaml.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace ShaderCostSettingsTest_cpp {

using namespace jasperengine::editor;
using namespace jasperengine::editor::shadercost;
using nlohmann::json;

namespace {

    const char* const kKey = "quality.shader_cost.gpus";

    std::vector<std::string> allCores() {
        return knownCores({});
    }

    std::string refusal(const json& value, const std::vector<TargetGpu>& current = {}) {
        std::vector<TargetGpu> gpus;
        std::string error;
        EXPECT_FALSE(fromJson(value, allCores(), current, gpus, error)) << value;
        return error;
    }

    // one edit of Project Settings or set_project_settings
    bool edit(Project& project, const json& value) {
        auto* command = new ProjectSettingsValuesCmd(&project, {{kKey, value}}, "Edit");
        command->setNoMerge();
        return project.getProjectCommandHistory()->addCommand(command);
    }

    std::unique_ptr<Project> openProject(const jasperengine::test::TempDir& dir, const std::string& extra = "") {
        std::filesystem::create_directories(dir.path() / "assets");
        dir.write("project.yaml", "name: cost\nassetsDir: assets\n" + extra);
        auto project = std::make_unique<Project>();
        project->setSkipProjectLock(true);
        EXPECT_TRUE(project->loadProject(dir.path(), false));
        return project;
    }

}

TEST(ShaderCostSettings, NamesOfPhonesBecomeCores) {
    const std::vector<std::string> cores = allCores();
    const std::vector<std::pair<const char*, const char*>> names = {
        {"Mali-G57", "Mali-G57"}, {"mali-g57", "Mali-G57"}, {"Mali-G57 MC2", "Mali-G57"}, {"G57", "Mali-G57"},
        {"Mali-G715-Immortalis MC11", "Immortalis-G715"}, {"Immortalis-G715 MC10", "Immortalis-G715"}, {"Mali-G715 MC7", "Mali-G715"},
        {"ARM Mali-G78 MP14", "Mali-G78"}, {"Mali-G78AE", "Mali-G78AE"}, {"mali g1", "Mali G1"}, {"Mali-G1-Ultra MC12", "Mali G1"},
        // the only core of its number: the word Immortalis is not needed
        {"Mali-G925 MC12", "Immortalis-G925"},
        {"Adreno (TM) 740", ""}, {"Mali-G59", ""}, {"Mali-T880", ""}, {"Mali-G57 --vulkan", ""}, {"", ""}, {"-D X=1", ""}};
    for (const auto& [name, core] : names) EXPECT_EQ(coreFromName(name, cores), core) << name;
    // a core newer than this editor: malioc's own list has it
    EXPECT_EQ(coreFromName("mali-g9999 mc4", {"Mali-G9999"}), "Mali-G9999");
    EXPECT_EQ(coreGeneration("Mali-G9999"), "Newer");
    EXPECT_EQ(coreGeneration("Mali-G57"), "Valhall");
    EXPECT_EQ(closestCores("Mali-G59", cores, 1), std::vector<std::string>{"Mali-G57"});
}

// AC23: every Mali of the GPU tier database is a core malioc has, or one said not to be measured
TEST(ShaderCostSettings, EveryMaliOfTheTierDatabaseHasACoreOrAReason) {
    const std::vector<std::string> cores = allCores();
    const json database = json::parse(jasperengine::GpuTierDatabase::embeddedJson());
    size_t mapped = 0, refused = 0;
    for (const json& rule : database["rules"]) {
        if (rule.value("vendor", "") != "arm" || rule.value("kind", "") != "name") continue;
        const std::string name = rule["name"];
        const PhoneGpu gpu = phoneGpu(name, cores);
        EXPECT_TRUE(gpu.mali) << name;
        const bool midgard = name.rfind("mali t", 0) == 0;
        EXPECT_EQ(gpu.core.empty(), midgard) << name << " -> " << gpu.core;
        EXPECT_EQ(gpu.why.empty(), !midgard) << name << ": " << gpu.why;
        (gpu.core.empty() ? refused : mapped)++;
    }
    EXPECT_GE(mapped, 15u);
    EXPECT_GE(refused, 4u);
}

TEST(ShaderCostSettings, TheNameADriverGivesItsGpu) {
    const std::vector<std::string> cores = allCores();
    const std::vector<std::pair<const char*, const char*>> names = {
        {"Mali-G57 MC2", "Mali-G57"}, {"Mali-G57 MC2 r0p1", "Mali-G57"}, {"ANGLE (ARM, Mali-G57 MC2, OpenGL ES 3.2)", "Mali-G57"},
        {"Mali-G715-Immortalis MC11", "Immortalis-G715"}, {"Mali-G1-Ultra MC12", "Mali G1"}, {"Immortalis-G925 MC12 v1.r49p1", "Immortalis-G925"}};
    for (const auto& [name, core] : names) EXPECT_EQ(phoneGpu(name, cores).core, core) << name;
    for (const char* old : {"Mali-T880", "Mali-T720", "Mali-400 MP", "Mali-450 MP4"}) {
        EXPECT_EQ(phoneGpu(old, cores).core, "") << old;
        EXPECT_NE(phoneGpu(old, cores).why.find("older than Bifrost"), std::string::npos) << old;
    }
    EXPECT_NE(phoneGpu("Mali-G9999 MC4", cores).why.find("newer malioc"), std::string::npos);
    for (const char* other : {"Adreno (TM) 740", "PowerVR Rogue GE8320", "Apple A17 Pro GPU", ""}) {
        EXPECT_FALSE(phoneGpu(other, cores).mali) << other;
        EXPECT_EQ(phoneGpu(other, cores).core, "") << other;
    }
}

TEST(ShaderCostSettings, AddFromDevice) {
    const std::vector<std::string> cores = allCores();
    const std::vector<TargetGpu> gpus = {{"Mali-G57", true}};
    std::string error;
    EXPECT_EQ(addPhoneGpu("Mali-G68 MC4", cores, gpus, error), (std::vector<TargetGpu>{{"Mali-G57", true}, {"Mali-G68", false}})) << error;
    EXPECT_FALSE(addPhoneGpu("Mali-G57 MC2", cores, gpus, error));
    EXPECT_NE(error.find("listed already"), std::string::npos) << error;
    EXPECT_FALSE(addPhoneGpu("Adreno (TM) 740", cores, gpus, error));
    EXPECT_NE(error.find("not a Mali"), std::string::npos) << error;
    EXPECT_FALSE(addPhoneGpu("Mali-T880", cores, gpus, error));
    EXPECT_NE(error.find("older than Bifrost"), std::string::npos) << error;
    std::vector<TargetGpu> full;
    for (size_t i = 0; i < kMaxTargetGpus; i++) full.push_back({builtinCores()[i].name, i == 0});
    EXPECT_FALSE(addPhoneGpu("Mali-G57 MC2", cores, full, error));
    EXPECT_NE(error.find("at most 8"), std::string::npos) << error;
}

TEST(ShaderCostSettings, ListRules) {
    std::vector<TargetGpu> gpus;
    std::string error;
    ASSERT_TRUE(fromJson(json::parse(R"(["mali-g57 MC2", {"core": "Mali-G715-Immortalis MC11"}])"), allCores(), {}, gpus, error)) << error;
    EXPECT_EQ(gpus, (std::vector<TargetGpu>{{"Mali-G57", true}, {"Immortalis-G715", false}})) << "the first is the main one unless another says so";
    ASSERT_TRUE(fromJson(json::parse(R"([{"core": "Mali-G52"}, {"core": "Mali-G57", "main": true}])"), allCores(), {}, gpus, error)) << error;
    EXPECT_EQ(mainGpu(gpus), "Mali-G57");
    std::vector<TargetGpu> again;
    ASSERT_TRUE(fromJson(toJson(gpus), allCores(), {}, again, error)) << error;
    EXPECT_EQ(again, gpus);

    EXPECT_NE(refusal(json::array()).find("1 to 8"), std::string::npos);
    json nine = json::array();
    for (size_t i = 0; i < 9; i++) nine.push_back(builtinCores()[i].name);
    EXPECT_NE(refusal(nine).find("1 to 8"), std::string::npos);
    EXPECT_NE(refusal(json::parse(R"([{"core":"Mali-G57","main":true},{"core":"Mali-G52","main":true}])")).find("main"), std::string::npos);
    const std::string twice = refusal(json::parse(R"(["Mali-G57", "mali-g57 mc2"])"));
    EXPECT_NE(twice.find("Mali-G57 is listed twice"), std::string::npos) << twice;
    const std::string unknown = refusal(json::parse(R"(["Mali-G59"])"));
    EXPECT_NE(unknown.find("Mali-G57"), std::string::npos) << "the closest is named: " << unknown;
    EXPECT_NE(refusal(json::parse(R"([{"core":"Mali-G57","max_cycles":3}])")).find("max_cycles"), std::string::npos);
    // a core malioc dropped stays where the project had it
    ASSERT_TRUE(fromJson(json::parse(R"(["Mali-G0", "Mali-G57"])"), allCores(), {{"Mali-G0", true}}, gpus, error)) << error;
    EXPECT_EQ(gpus.front().core, "Mali-G0");
}

TEST(ShaderCostSettings, ProjectFollowsTheDefaultsUntilEdited) {
    jasperengine::test::TempDir dir;
    std::unique_ptr<Project> project = openProject(dir);
    ASSERT_TRUE(project->saveProjectFile());
    const std::string saved = dir.read("project.yaml");
    ASSERT_EQ(saved.find("shaderCost"), std::string::npos) << "an old project stays as it was";
    EXPECT_TRUE(project->settings().getShaderCostGpus().empty());
    EXPECT_EQ(mainGpu(effectiveTargetGpus(project->settings().getShaderCostGpus())), "Mali-G57");

    SettingsContext context;
    context.projectPtr = project.get();
    const SettingRow* row = SettingsRegistry::get().find(kKey);
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->page, "Quality");
    EXPECT_EQ(row->section, "Shader Cost");
    EXPECT_EQ(row->get(context), toJson(defaultTargetGpus())) << "what is in effect, not an empty list";

    ASSERT_TRUE(edit(*project, json::parse(R"(["Mali-G52", {"core": "mali g1", "main": true}])")));
    const std::vector<TargetGpu> chosen = {{"Mali-G52", false}, {"Mali G1", true}};
    EXPECT_EQ(project->settings().getShaderCostGpus(), chosen);
    EXPECT_NE(dir.read("project.yaml").find("{core: Mali G1, main: true}"), std::string::npos) << dir.read("project.yaml");
    {
        Project reopened;
        reopened.setSkipProjectLock(true);
        ASSERT_TRUE(reopened.loadProject(dir.path(), false));
        EXPECT_EQ(reopened.settings().getShaderCostGpus(), chosen);
    }
    EXPECT_FALSE(edit(*project, json::parse(R"(["Mali-G59"])"))) << "refused: nothing changes";
    EXPECT_EQ(project->settings().getShaderCostGpus(), chosen);

    // Reset to Defaults removes the key, and each edit is one step
    ASSERT_TRUE(edit(*project, nullptr));
    EXPECT_EQ(dir.read("project.yaml"), saved);
    ASSERT_TRUE(project->getProjectCommandHistory()->undo());
    EXPECT_EQ(project->settings().getShaderCostGpus(), chosen);
    ASSERT_TRUE(project->getProjectCommandHistory()->undo());
    EXPECT_EQ(dir.read("project.yaml"), saved) << "undone byte for byte";
}

TEST(ShaderCostSettings, UnsupportedCoreIsKept) {
    jasperengine::test::TempDir dir;
    std::unique_ptr<Project> project = openProject(dir, "shaderCost:\n  gpus:\n    - {core: Mali-G0, main: true}\n    - {core: Mali-G57}\n");
    const std::vector<TargetGpu> stored = {{"Mali-G0", true}, {"Mali-G57", false}};
    EXPECT_EQ(project->settings().getShaderCostGpus(), stored);
    ASSERT_TRUE(edit(*project, json::parse(R"(["Mali-G57"])")));
    ASSERT_TRUE(project->getProjectCommandHistory()->undo()) << "an undo brings back a core malioc does not know";
    EXPECT_EQ(project->settings().getShaderCostGpus(), stored);
}

// R15, R45: optional keys, each edit one undo step
TEST(ShaderCostSettings, LimitsAndBuildAction) {
    jasperengine::test::TempDir dir;
    std::unique_ptr<Project> project = openProject(dir);
    ASSERT_TRUE(project->saveProjectFile());
    const std::string saved = dir.read("project.yaml");
    EXPECT_EQ(project->settings().getShaderCostBuildAction(), BudgetAction::Off);

    ASSERT_TRUE(edit(*project, json::parse(R"([{"core": "Mali-G57", "max_shader_cycles": 8, "max_frame_cycles": 2.5}, {"core": "Mali-G52", "max_shader_cycles": 0}])")));
    EXPECT_NE(dir.read("project.yaml").find("{core: Mali-G57, main: true, maxShaderCycles: 8, maxFrameCycles: 2.5}"), std::string::npos) << dir.read("project.yaml");
    EXPECT_NE(dir.read("project.yaml").find("- {core: Mali-G52}"), std::string::npos) << "no limit is no key";
    auto* action = new ProjectSettingsValuesCmd(project.get(), {{"quality.shader_cost.build_action", "fail"}}, "Set When Over Budget");
    action->setNoMerge();
    ASSERT_TRUE(project->getProjectCommandHistory()->addCommand(action));
    {
        Project reopened;
        reopened.setSkipProjectLock(true);
        ASSERT_TRUE(reopened.loadProject(dir.path(), false));
        const std::vector<TargetGpu> gpus = reopened.settings().getShaderCostGpus();
        ASSERT_EQ(gpus.size(), 2u);
        EXPECT_EQ(gpus, project->settings().getShaderCostGpus());
        EXPECT_EQ(gpus[0].maxShaderCycles, 8.0);
        EXPECT_EQ(gpus[0].maxFrameCycles, 2.5);
        EXPECT_EQ(reopened.settings().getShaderCostBuildAction(), BudgetAction::Fail);
        std::vector<TargetGpu> again;
        std::string error;
        ASSERT_TRUE(fromJson(toJson(gpus), allCores(), {}, again, error)) << error;
        EXPECT_EQ(again, gpus);
    }
    // the action alone, over the default GPUs
    ASSERT_TRUE(edit(*project, nullptr));
    EXPECT_NE(dir.read("project.yaml").find("buildAction: fail"), std::string::npos);
    for (int i = 0; i < 3; i++) ASSERT_TRUE(project->getProjectCommandHistory()->undo());
    EXPECT_EQ(dir.read("project.yaml"), saved) << "undone byte for byte";

    for (const char* bad : {R"([{"core":"Mali-G57","max_shader_cycles":-1}])", R"([{"core":"Mali-G57","max_frame_cycles":"8"}])", R"([{"core":"Mali-G57","max_frame_cycles":1e9}])"})
        EXPECT_NE(refusal(json::parse(bad)).find("0 (no limit) to 1000000"), std::string::npos) << bad;
    EXPECT_FALSE(project->getProjectCommandHistory()->addCommand(new ProjectSettingsValuesCmd(project.get(), {{"quality.shader_cost.build_action", "stop"}}, "Edit")));
}

TEST(ShaderCostSettings, DamagedKeyMeansTheDefaults) {
    EXPECT_EQ(decodeShaderCostBuildAction(YAML::Load("buildAction: [1]")), BudgetAction::Off);
    EXPECT_EQ(decodeShaderCostSettings(YAML::Load("gpus: [{core: Mali-G57, maxShaderCycles: -3, maxFrameCycles: many}]")), (std::vector<TargetGpu>{{"Mali-G57", true}}));
    EXPECT_TRUE(decodeShaderCostSettings(YAML::Load("gpus: 3")).empty());
    EXPECT_TRUE(decodeShaderCostSettings(YAML::Load("[]")).empty());
    EXPECT_TRUE(decodeShaderCostSettings(YAML::Node()).empty());
    // what can be read is: one main, no core twice
    EXPECT_EQ(decodeShaderCostSettings(YAML::Load("gpus: [{core: Mali-G57}, 4, {main: true}, {core: Mali-G57}, {core: Mali-G52, main: nonsense}]")),
              (std::vector<TargetGpu>{{"Mali-G57", true}, {"Mali-G52", false}}));
}

}
