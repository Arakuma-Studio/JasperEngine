// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// The Shader Cost window's list (docs/specs/S108-shader-cost.md R40) without the window: its states, one analysis however
// many frames show it, a new one when the scope, a fork or the GPUs change, and none at all while nobody calls it.

#include "shadercost/ShaderCostList.h"

#include "Project.h"
#include "TempDir.h"
#include "device/DeviceSettings.h"
#include "project/ProjectSettings.h"
#include "shadercost/ShaderCompareChoices.h"
#include "support/EditorTestSupport.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ShaderCostListTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::shadercost;
namespace fs = std::filesystem;

namespace {

    struct ListTool {
        std::atomic<bool> installed{true};
        std::atomic<int> runs{0};
        fs::path program;

        // while held, no analysis ends: it waits for its shaders' sources, which every one asks for (also
        // one whose numbers are known)
        void hold(bool on) {
            {
                std::lock_guard<std::mutex> lock(mutex);
                held = on;
            }
            changed.notify_all();
        }
        void waitWhileHeld() {
            std::unique_lock<std::mutex> lock(mutex);
            changed.wait(lock, [this]() { return !held; });
        }

    private:
        std::mutex mutex;
        std::condition_variable changed;
        bool held = false;
    };

    // The frame that starts an analysis also takes its result when it is there already: held until the test
    // has looked at the one under way, and let go however the scope ends
    struct HeldAnalysis {
        explicit HeldAnalysis(ListTool& tool): tool(tool) { tool.hold(true); }
        ~HeldAnalysis() { tool.hold(false); }
        HeldAnalysis(const HeldAnalysis&) = delete;
        HeldAnalysis& operator=(const HeldAnalysis&) = delete;

    private:
        ListTool& tool;
    };

    class ListProvider : public ShaderCostProvider {
    public:
        explicit ListProvider(ListTool& tool): tool(tool) {}

        ToolDetection find(const ToolSearch&) override {
            ToolDetection detection;
            if (tool.installed) detection.install = ToolInstall{tool.program, "path", "2026.7.0", "1"};
            else detection.problem = "not installed";
            return detection;
        }
        bool listGpus(const ToolInstall&, std::vector<std::string>& gpus, CostError&) override {
            gpus = {"Mali-G52", "Mali-G57", "Mali-G615", "Immortalis-G925", "Mali-G31"};
            return true;
        }
        bool analyze(const ToolInstall& install, CostStage stage, const std::string&, const std::string& gpu, const jobs::CancelToken*,
                     ShaderStageCost& cost, CostError&) override {
            tool.runs++;
            cost.stage = stage;
            cost.gpu = gpu;
            cost.toolVersion = install.version;
            HardwareUnit unit;
            unit.id = "texture";
            unit.label = "texture samples";
            unit.longest = unit.total = unit.shortest = gpu == "Mali-G31" ? 12.0 : 3.0;
            cost.programs.push_back({"Main", {unit}, {}});
            return true;
        }

    private:
        ListTool& tool;
    };

    class ShaderCostListTest : public ::testing::Test {
    protected:
        void SetUp() override {
            editor::test::ensureEngine();
            tool.program = dir.write("bin/malioc", "program");
            fs::create_directories(dir.path() / "game" / "assets");
            dir.write("game/project.yaml", "name: list\nassetsDir: assets\n");
            dir.write("game/shaders/Rock.vert", "void main() {}\n");
            dir.write("game/shaders/Rock.frag", "void main() {}\n");
            project.setSkipProjectLock(true);
            ASSERT_TRUE(project.loadProject(dir.path() / "game", false));
            service = std::make_unique<ShaderCostService>(std::make_unique<ListProvider>(tool), [this](ShaderKey key, Project*, const SpirvLoopReader&) {
                tool.waitWhileHeld();
                ShaderData data;
                for (ShaderStageType type : {ShaderStageType::VERTEX, ShaderStageType::FRAGMENT}) {
                    ShaderStage stage;
                    stage.type = type;
                    stage.source = "source " + std::to_string(key.properties) + " " + std::to_string(key.customId);
                    data.stages.push_back(stage);
                }
                return data;
            });
            list = std::make_unique<ShaderCostList>(*service);
            query.scope = CostScope::Shader;
            query.shader = "mesh:Uv1";
        }

        // frames until nothing runs
        ShaderCostList::State settled() {
            for (int frame = 0; frame < 20000; frame++) {
                list->update(&project, query, revision);
                if (!list->running() && list->state() != ShaderCostList::State::Running) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return list->state();
        }

        std::vector<std::string> names() const {
            std::vector<std::string> names;
            for (const ShaderCostItem& item : list->items()) names.push_back(item.name);
            return names;
        }

        jasperengine::test::TempDir dir;
        ListTool tool;
        Project project;
        std::unique_ptr<ShaderCostService> service;
        std::unique_ptr<ShaderCostList> list;
        ShaderCostQuery query;
        uint32_t revision = 0;
    };

}

TEST_F(ShaderCostListTest, OneAnalysisHoweverManyFrames) {
    ASSERT_EQ(settled(), ShaderCostList::State::Ready) << list->message();
    ASSERT_EQ(names(), std::vector<std::string>{"mesh:Uv1"});
    const ShaderCostItem& item = list->items().front();
    EXPECT_EQ(item.cycles, 3.0);
    EXPECT_EQ(item.limitedBy, "texture samples");
    EXPECT_EQ(item.users, "no open scene");
    EXPECT_FALSE(item.share) << "one shader has no frame";
    EXPECT_FALSE(item.spill) << "a number the tool did not give is unknown";
    const int runs = tool.runs;
    for (int frame = 0; frame < 100; frame++) list->update(&project, query, revision);
    EXPECT_FALSE(list->running());
    EXPECT_EQ(tool.runs, runs);

    // a fork's file was saved: the lines stay until the new ones are there
    revision++;
    {
        const HeldAnalysis held(tool);
        list->update(&project, query, revision);
        EXPECT_TRUE(list->running());
        EXPECT_EQ(list->state(), ShaderCostList::State::Ready);
    }
    EXPECT_EQ(settled(), ShaderCostList::State::Ready);
}

// Another tier has other variants: the list asks for them again, and the ones measured are not measured twice
TEST_F(ShaderCostListTest, AnotherTierIsAskedAgain) {
    ASSERT_EQ(settled(), ShaderCostList::State::Ready);
    const int runs = tool.runs;
    DeviceSettings settings = project.settings().getDeviceSettings();
    settings.forcedTier[static_cast<size_t>(DevicePlatformGroup::Mobile)] = DeviceTier::High;
    project.settings().setDeviceSettings(settings);
    {
        const HeldAnalysis held(tool);
        list->update(&project, query, revision);
        EXPECT_TRUE(list->running());
    }
    EXPECT_EQ(settled(), ShaderCostList::State::Ready);
    EXPECT_EQ(tool.runs, runs) << "mesh:Uv1 is the same shader on every tier";
}

// R19: another GPU is measured too, and the project's own list stays as it is
TEST_F(ShaderCostListTest, AnotherGpuIsMeasuredWithoutTouchingTheProject) {
    ASSERT_EQ(settled(), ShaderCostList::State::Ready);
    const int runs = tool.runs;
    query.gpu = "Mali-G52";
    ASSERT_EQ(settled(), ShaderCostList::State::Ready);
    EXPECT_EQ(tool.runs, runs) << "the project's GPUs are measured already";
    EXPECT_EQ(list->cost().gpu, "Mali-G52");
    query.gpu = "Mali-G31";
    ASSERT_EQ(settled(), ShaderCostList::State::Ready) << list->message();
    EXPECT_EQ(list->items().front().cycles, 12.0);
    EXPECT_TRUE(project.settings().getShaderCostGpus().empty());
}

TEST_F(ShaderCostListTest, StatesSayWhatIsMissing) {
    tool.installed = false;
    EXPECT_EQ(settled(), ShaderCostList::State::ToolMissing);
    EXPECT_TRUE(list->items().empty());
    // installed meanwhile, found by the setup dialog's look: the list goes on by itself
    tool.installed = true;
    service->lookNow(ShaderCostService::searchFor(&project), true);
    EXPECT_EQ(settled(), ShaderCostList::State::Ready);

    query.shader = "shaders/Nope";
    EXPECT_EQ(settled(), ShaderCostList::State::Failed);
    EXPECT_NE(list->message().find("shaders/Nope"), std::string::npos) << list->message();

    query.scope = CostScope::Project;
    ASSERT_EQ(settled(), ShaderCostList::State::Ready) << list->message();
    const std::vector<std::string> shown = names();
    EXPECT_NE(std::find(shown.begin(), shown.end(), "shaders/Rock"), shown.end());

    // the window closed
    list->clear();
    EXPECT_TRUE(list->items().empty());
    EXPECT_FALSE(list->running());
}

// R35: each measured version is kept, and Compare With... offers the ones the files do not have now
TEST_F(ShaderCostListTest, AMeasuredVersionCanBeComparedTo) {
    query.shader = "shaders/Rock";
    ASSERT_EQ(settled(), ShaderCostList::State::Ready) << list->message();
    const auto ids = [this]() {
        std::vector<std::string> ids;
        for (const CompareChoice& choice : compareChoices(&project, "shaders/Rock", ShaderType::MESH)) ids.push_back(choice.id);
        return ids;
    };
    EXPECT_EQ(ids(), (std::vector<std::string>{"engine", "committed"})) << "the only version is the current one";

    dir.write("game/shaders/Rock.frag", "void main() { discard; }\n");
    ShaderVersion before;
    std::string error;
    const std::vector<std::string> now = ids();
    ASSERT_EQ(now.size(), 3u);
    ASSERT_TRUE(ShaderVersions::load(ShaderVersions::folderOf(&project), now.front(), before, error)) << error;
    EXPECT_EQ(before.files.at("shaders/Rock.frag"), "void main() {}\n");
    revision++;
    ASSERT_EQ(settled(), ShaderCostList::State::Ready);
    EXPECT_EQ(ids(), now) << "the new version is the files' own now";
}

// Without a graphics device the frame is not counted: the list says so and goes by cycles
TEST_F(ShaderCostListTest, SceneWithoutACountedFrame) {
    project.createNewScene("Level", SceneType::SCENE_3D);
    query.scope = CostScope::Scene;
    query.sceneId = project.getSelectedSceneId();
    ASSERT_EQ(settled(), ShaderCostList::State::Ready) << list->message();
    EXPECT_FALSE(list->cost().counted);
    EXPECT_FALSE(list->targets().frameError.empty());
}

TEST(ShaderCostAgentPrompt, NamesTheShaderAndItsNumbers) {
    ShaderCostItem item;
    item.name = "shaders/Rock";
    item.file = "shaders/Rock.frag";
    item.users = "Cliff and 3 more";
    item.cycles = 12.5;
    item.limitedBy = "texture samples";
    item.shareSaid = "at most 42% of the frame's shading";
    item.atMost = true;
    item.bound = "The cycles are a maximum: a loop ends at a uniform and is counted at 64 turns.";
    FrameCost frame;
    frame.gpu = "Mali-G57";
    const std::string prompt = agentPrompt(item, frame, "Level");
    for (const char* part : {"shaders/Rock", "analyze_shader", "licence", "in the scene Level", "at most 12.50 cycles per pixel on Mali-G57", "at most 42% of the frame's shading",
                             "counted at 64 turns.", "Cliff and 3 more", "Its file is shaders/Rock.frag"})
        EXPECT_NE(prompt.find(part), std::string::npos) << part << " in: " << prompt;
    EXPECT_EQ(prompt.find("of the screen"), std::string::npos) << "a number nobody has is left out";
}

}
