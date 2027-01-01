// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The Inspector's cost line (docs/specs/S108-shader-cost.md R21): nothing while malioc is missing, one measurement per
// variant however many frames ask, and a new one when the fork, the GPUs or malioc change. A fake tool counts its runs.

#include "shadercost/ShaderCostRows.h"

#include "Project.h"
#include "TempDir.h"
#include "pool/ShaderPool.h"
#include "device/DeviceSettings.h"
#include "project/ProjectSettings.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace ShaderCostRowsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::shadercost;
namespace fs = std::filesystem;

namespace {

    struct RowTool {
        std::atomic<bool> installed{true};
        std::atomic<int> looks{0};
        std::atomic<int> runs{0};
        std::atomic<int> cycles{3};
        std::mutex mutex;
        std::string version = "2026.7.0";
        fs::path program;
    };

    class RowProvider : public ShaderCostProvider {
    public:
        explicit RowProvider(RowTool& tool): tool(tool) {}

        ToolDetection find(const ToolSearch&) override {
            tool.looks++;
            ToolDetection detection;
            std::lock_guard<std::mutex> lock(tool.mutex);
            if (tool.installed) detection.install = ToolInstall{tool.program, "path", tool.version, "1"};
            else detection.problem = "not installed";
            return detection;
        }
        bool listGpus(const ToolInstall&, std::vector<std::string>& gpus, CostError&) override {
            gpus = {"Mali-G52", "Mali-G57", "Mali-G615", "Immortalis-G925"};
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
            unit.longest = unit.total = unit.shortest = static_cast<double>(tool.cycles);
            CostProgram program;
            program.name = "Main";
            program.units.push_back(unit);
            cost.programs.push_back(program);
            return true;
        }

    private:
        RowTool& tool;
    };

    class ShaderCostRowsTest : public ::testing::Test {
    protected:
        void SetUp() override {
            tool.program = dir.write("bin/malioc", "program");
            fs::create_directories(dir.path() / "game" / "assets");
            dir.write("game/project.yaml", "name: rows\nassetsDir: assets\n");
            project.setSkipProjectLock(true);
            ASSERT_TRUE(project.loadProject(dir.path() / "game", false));
            service = std::make_unique<ShaderCostService>(std::make_unique<RowProvider>(tool), [this](ShaderKey, Project*, const SpirvLoopReader&) {
                ShaderData data;
                for (ShaderStageType type : {ShaderStageType::VERTEX, ShaderStageType::FRAGMENT}) {
                    ShaderStage stage;
                    stage.type = type;
                    stage.source = "source " + std::to_string(source);
                    data.stages.push_back(stage);
                }
                return data;
            });
            rows = std::make_unique<ShaderCostRows>(*service);
        }

        // what the Inspector shows once nothing is being measured, frame after frame
        std::optional<ShaderCostRow> settled(uint32_t revision = 0) {
            for (int frame = 0; frame < 20000; frame++) {
                const std::optional<ShaderCostRow> row = rows->row(&project, key, revision);
                if (row && row->text.find("measuring") == std::string::npos) return row;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return std::nullopt;
        }

        const ShaderKey key = ShaderPool::getShaderKey(ShaderType::MESH, 0);
        jasperengine::test::TempDir dir;
        RowTool tool;
        std::atomic<int> source{1};   // before the service, whose worker reads it
        Project project;
        std::unique_ptr<ShaderCostService> service;
        std::unique_ptr<ShaderCostRows> rows;
    };

}

TEST_F(ShaderCostRowsTest, OneMeasurementHoweverManyFrames) {
    EXPECT_FALSE(rows->row(&project, key, 0)) << "the first measurement has not ended";
    std::optional<ShaderCostRow> row = settled();
    ASSERT_TRUE(row);
    EXPECT_EQ(row->text, "Mali-G57: 3.00 cycles, limited by texture samples");
    for (const char* part : {"2026.7.0", "Not a frame time", "Mali-G52: 3.00", "Immortalis-G925: 3.00", "Work registers: unknown",
                             "as an Android Low device draws it (Mali-G57)", "Mali-G615 is a Medium device and Immortalis-G925 a High one"})
        EXPECT_NE(row->details.find(part), std::string::npos) << part << " in: " << row->details;
    const int runs = tool.runs;
    for (int frame = 0; frame < 100; frame++) EXPECT_TRUE(rows->row(&project, key, 0));
    EXPECT_EQ(tool.runs, runs);
    EXPECT_EQ(tool.looks, 1);
}

TEST_F(ShaderCostRowsTest, MeasuresAgainWhenSomethingChanged) {
    ASSERT_TRUE(settled());
    // the fork's file was saved: the last answer stays, marked, until the new one is there
    source = 2;
    tool.cycles = 5;
    std::optional<ShaderCostRow> row = rows->row(&project, key, 1);
    ASSERT_TRUE(row);
    EXPECT_EQ(row->text, "Mali-G57: 3.00 cycles, limited by texture samples (measuring again)");
    row = settled(1);
    ASSERT_TRUE(row);
    EXPECT_EQ(row->text, "Mali-G57: 5.00 cycles, limited by texture samples");

    project.settings().setShaderCostGpus({{"Mali-G615", true}});
    row = settled(1);
    ASSERT_TRUE(row);
    EXPECT_EQ(row->text, "Mali-G615: 5.00 cycles, limited by texture samples");
    EXPECT_EQ(row->details.find("Mali-G57"), std::string::npos) << row->details;
    EXPECT_NE(row->details.find("as an Android Medium device draws it (Mali-G615)"), std::string::npos) << row->details;

    // the same GPU with a Forced Tier
    DeviceSettings settings = project.settings().getDeviceSettings();
    settings.forcedTier[static_cast<size_t>(DevicePlatformGroup::Mobile)] = DeviceTier::High;
    project.settings().setDeviceSettings(settings);
    rows->row(&project, key, 1);
    row = settled(1);
    ASSERT_TRUE(row);
    EXPECT_NE(row->details.find("as an Android High device draws it (the project's Forced Tier)"), std::string::npos) << row->details;
}

// R21: absent, with no text, and nothing runs
TEST_F(ShaderCostRowsTest, AbsentWhileMaliocIsMissing) {
    tool.installed = false;
    for (int frame = 0; frame < 20000 && !rows->toolMissing(&project); frame++) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    EXPECT_TRUE(rows->toolMissing(&project));
    for (int frame = 0; frame < 50; frame++) {
        EXPECT_FALSE(rows->row(&project, key, 0));
        EXPECT_FALSE(rows->ready(&project));
    }
    EXPECT_EQ(tool.looks, 1) << "looked for once, not every frame";
    EXPECT_EQ(tool.runs, 0);
}

TEST(ShaderCostRow, FailuresAreNotAZero) {
    const CostTier tier{DeviceTier::Low, CostTier::Source::Gpu, "Mali-G57"};
    const DeviceSettings settings;
    ShaderCostReport report;
    report.error = {CostErrorKind::ToolMissing, "not installed"};
    EXPECT_FALSE(costRow(report, tier, settings));
    report.error = {CostErrorKind::UnsupportedGpu, "no such GPU"};
    ASSERT_TRUE(costRow(report, tier, settings));
    EXPECT_EQ(costRow(report, tier, settings)->text, "Shader cost: not measured");
    EXPECT_EQ(costRow(report, tier, settings)->details, "no such GPU");
    report.error = {};
    report.mainGpu = "Mali-G57";
    report.gpus = {"Mali-G57"};
    ShaderCostEntry entry;
    entry.error = {CostErrorKind::InvalidShader, "line 3: syntax error"};
    report.shaders.push_back(entry);
    ASSERT_TRUE(costRow(report, tier, settings));
    EXPECT_EQ(costRow(report, tier, settings)->text, "Mali-G57: not measured");
    EXPECT_EQ(costRow(report, tier, settings)->details, "line 3: syntax error");
}

}
