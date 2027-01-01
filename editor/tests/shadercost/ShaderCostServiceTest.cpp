// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Measuring (docs/specs/S108-shader-cost.md R11, R12, R18, R60, AC9, AC10): the cache, the GPUs asked for and skipped,
// an install found with no restart, cancel, and the real malioc behind JASPER_MALIOC. A fake tool counts its runs.

#include "shadercost/ShaderCostService.h"

#include "Project.h"
#include "TempDir.h"
#include "pool/ShaderPool.h"
#include "project/ProjectSettings.h"
#include "shader/ShaderBuilder.h"
#include "shader/ShaderVariantCompiler.h"
#include "shadercost/MaliocProvider.h"
#include "shadercost/ShaderCostFindings.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace ShaderCostServiceTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::shadercost;
namespace fs = std::filesystem;

namespace {

    struct FakeTool {
        std::atomic<bool> installed{true};
        std::atomic<bool> hang{false};
        std::atomic<bool> refuse{false};
        std::atomic<int> looks{0};
        std::atomic<int> runs{0};
        std::mutex mutex;
        std::string version = "2026.7.0";
        fs::path program;
        std::vector<std::string> gpus = {"Mali-G52", "Mali-G57", "Mali-G615", "Immortalis-G925"};
    };

    class FakeProvider : public ShaderCostProvider {
    public:
        explicit FakeProvider(FakeTool& tool): tool(tool) {}

        ToolDetection find(const ToolSearch&) override {
            tool.looks++;
            ToolDetection detection;
            std::lock_guard<std::mutex> lock(tool.mutex);
            if (tool.installed) detection.install = ToolInstall{tool.program, "path", tool.version, "1"};
            else detection.problem = "Mali Offline Compiler is not installed on this computer";
            return detection;
        }

        bool listGpus(const ToolInstall&, std::vector<std::string>& gpus, CostError&) override {
            gpus = tool.gpus;
            return true;
        }

        bool analyze(const ToolInstall& install, CostStage stage, const std::string& source, const std::string& gpu,
                     const jobs::CancelToken* cancel, ShaderStageCost& cost, CostError& error) override {
            tool.runs++;
            while (tool.hang && !cancel->isCancelled()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            if (cancel->isCancelled()) {
                error = {CostErrorKind::Cancelled, "cancelled"};   // as malioc's: no cost, so nothing to cache
                return false;
            }
            if (tool.refuse) {
                error = {CostErrorKind::ToolFailed, "it crashed"};
                return false;
            }
            cost.stage = stage;
            cost.gpu = gpu;
            cost.toolVersion = install.version;
            CostProgram main;
            main.name = "Main";
            HardwareUnit unit;
            unit.id = "texture";
            unit.label = "texture samples";
            unit.longest = unit.total = unit.shortest = static_cast<double>(source.size());
            main.units.push_back(unit);
            cost.programs.push_back(main);
            return true;
        }

    private:
        FakeTool& tool;
    };

    // The GLSL ES of a key is its number, so two keys differ and one key never does
    ShaderData fakeSource(ShaderKey key, Project*, const SpirvLoopReader&) {
        if (ShaderPool::getShaderTypeFromKey(key) == ShaderType::DEPTH) throw std::runtime_error("syntax error");
        ShaderData data;
        for (ShaderStageType type : {ShaderStageType::VERTEX, ShaderStageType::FRAGMENT}) {
            ShaderStage stage;
            stage.type = type;
            stage.source = type == ShaderStageType::VERTEX ? "every vertex shader" : "fragment " + std::to_string(key.properties);
            data.stages.push_back(stage);
        }
        return data;
    }

    class ShaderCostServiceTest : public ::testing::Test {
    protected:
        void SetUp() override {
            tool.program = dir.write("bin/malioc", "program");
            fs::create_directories(dir.path() / "game" / "assets");
            dir.write("game/project.yaml", "name: cost\nassetsDir: assets\n");
            project.setSkipProjectLock(true);
            ASSERT_TRUE(project.loadProject(dir.path() / "game", false));
        }

        ShaderCostReport measure(ShaderCostService& service, const ShaderCostRequest& request, Project* with) {
            const std::shared_ptr<ShaderCostJob> job = service.analyze(with, request);
            EXPECT_TRUE(job->wait(60000));
            return job->report();
        }
        ShaderCostReport measure(ShaderCostService& service, const std::vector<std::string>& specs = {"mesh:Ult"}, const std::vector<std::string>& gpus = {}) {
            ShaderCostRequest request;
            request.specs = specs;
            request.gpus = gpus;
            return measure(service, request, &project);
        }
        std::unique_ptr<ShaderCostService> service() {
            return std::make_unique<ShaderCostService>(std::make_unique<FakeProvider>(tool), fakeSource);
        }

        jasperengine::test::TempDir dir;
        FakeTool tool;
        Project project;
    };

}

// AC10
TEST_F(ShaderCostServiceTest, SameShaderRunsOnce) {
    std::unique_ptr<ShaderCostService> first = service();
    ShaderCostReport report = measure(*first);
    ASSERT_TRUE(report.complete()) << report.error.message;
    EXPECT_EQ(report.gpus, (std::vector<std::string>{"Mali-G52", "Mali-G57", "Mali-G615", "Immortalis-G925"})) << "the project's defaults";
    EXPECT_EQ(report.mainGpu, "Mali-G57");
    EXPECT_EQ(report.shaders.front().shader, "mesh:Ult");
    ASSERT_NE(report.shaders.front().cost("Mali-G57", CostStage::Vertex), nullptr);
    EXPECT_EQ(tool.runs, 8) << "two stages on four GPUs";

    report = measure(*first);
    EXPECT_TRUE(report.complete());
    EXPECT_EQ(report.toolRuns, 0u);
    EXPECT_EQ(tool.runs, 8);
    // another editor on the project, later
    EXPECT_TRUE(measure(*service()).complete());
    EXPECT_EQ(tool.runs, 8);
    // another variant with the same vertex shader: only its fragment is new
    measure(*first, {"mesh:Ult,Uv1", "mesh:Ult"}, {"Mali-G57"});
    EXPECT_EQ(tool.runs, 9);

    // an updated malioc measures again, with no restart
    {
        std::lock_guard<std::mutex> lock(tool.mutex);
        tool.version = "2026.8.0";
    }
    fs::last_write_time(tool.program, fs::last_write_time(tool.program) + std::chrono::seconds(5));
    report = measure(*first, {"mesh:Ult"}, {"Mali-G57"});
    EXPECT_EQ(tool.runs, 11);
    EXPECT_EQ(report.shaders.front().costs.front().toolVersion, "2026.8.0");
}

// The loops are of the build that asks, never of the cache: a cost kept from before they were read has them too, and
// malioc does not run for them
TEST_F(ShaderCostServiceTest, ACachedCostHasTheLoopsOfItsShader) {
    const auto findings = [this](ShaderCostService& with) {
        const ShaderCostReport report = measure(with, {"mesh:Ult"}, {"Mali-G57"});
        std::vector<std::string> codes;
        if (const ShaderStageCost* cost = report.shaders.front().cost("Mali-G57", CostStage::Fragment))
            for (const CostFinding& finding : costFindings(*cost)) codes.push_back(finding.code);
        return codes;
    };
    EXPECT_EQ(findings(*service()), (std::vector<std::string>{"limited_by_texture", "loop_count_unknown"})) << "a builder that shows no SPIR-V";
    ASSERT_EQ(tool.runs, 2);

    ShaderCostService reading(std::make_unique<FakeProvider>(tool), [](ShaderKey key, Project* project, const SpirvLoopReader& reader) {
        std::vector<uint32_t> spirv;
        std::string error, log;
        EXPECT_TRUE(ShaderVariantCompiler::compileFragmentToSpirv("#version 450\nuniform u_fs_scene { vec4 count; } scene;\nout vec4 g_finalColor;\n"
                                                                  "void main() { float sum = 0.0; for (int i = 0; i < 8; i++) { if (i >= int(scene.count.x)) break; "
                                                                  "sum += float(i); } g_finalColor = vec4(sum); }\n", spirv, &error, &log)) << error << log;
        reader(ShaderStageType::FRAGMENT, spirv);
        return fakeSource(key, project, reader);
    });
    EXPECT_EQ(findings(reading), (std::vector<std::string>{"limited_by_texture", "counted_at_maximum"}));
    EXPECT_EQ(tool.runs, 2) << "from the cache";

    // the format every version before had: a new one would measure all of a project's shaders again
    EXPECT_EQ(ShaderCostCache::key(CostStage::Fragment, "void main() {}", "Mali-G57", ToolInstall{{}, "path", "2026.7.0", "39474b"}),
              "c3c0d8bcf45ac53c430d8ac2c8566533126ccfad3888e76f426ff6ecad66db0c");
}

TEST_F(ShaderCostServiceTest, OneRunForTwoRequestsAtOnce) {
    std::unique_ptr<ShaderCostService> both = service();
    ShaderCostRequest request;
    request.specs = {"mesh:Ult", "mesh:Ult"};
    request.gpus = {"Mali-G57"};
    const std::shared_ptr<ShaderCostJob> a = both->analyze(&project, request);
    const std::shared_ptr<ShaderCostJob> b = both->analyze(&project, request);
    ASSERT_TRUE(a->wait(60000) && b->wait(60000));
    EXPECT_TRUE(a->report().complete() && b->report().complete());
    EXPECT_EQ(tool.runs, 2) << "a fragment and a vertex";
}

// R60
TEST_F(ShaderCostServiceTest, InstalledWhileTheEditorRuns) {
    tool.installed = false;
    std::unique_ptr<ShaderCostService> running = service();
    EXPECT_EQ(running->status()->state, ShaderCostStatus::State::Unknown) << "nothing looks by itself";
    EXPECT_EQ(tool.looks, 0);
    ShaderCostReport report = measure(*running);
    EXPECT_EQ(report.error.kind, CostErrorKind::ToolMissing);
    EXPECT_FALSE(report.setup.searched.empty() && report.setup.next.empty()) << "how to install it comes with the error";
    EXPECT_EQ(running->status()->state, ShaderCostStatus::State::Missing);
    tool.installed = true;
    EXPECT_TRUE(measure(*running).complete()) << "the next call finds it";
    const int looks = tool.looks;
    EXPECT_TRUE(measure(*running).complete());
    EXPECT_EQ(tool.looks, looks) << "found once, it is not looked for again";
    fs::remove(tool.program);
    tool.installed = false;
    EXPECT_EQ(measure(*running).error.kind, CostErrorKind::ToolMissing) << "removed while the editor runs";
}

// R18
TEST_F(ShaderCostServiceTest, UnsupportedGpus) {
    std::unique_ptr<ShaderCostService> measuring = service();
    project.settings().setShaderCostGpus({{"Mali-G0", false}, {"Mali-G57", true}});
    ShaderCostReport report = measure(*measuring);
    ASSERT_TRUE(report.complete()) << report.error.message;
    EXPECT_EQ(report.gpus, std::vector<std::string>{"Mali-G57"});
    EXPECT_EQ(report.skippedGpus, std::vector<std::string>{"Mali-G0"});

    project.settings().setShaderCostGpus({{"Mali-G0", true}, {"Mali-G57", false}});
    report = measure(*measuring);
    EXPECT_EQ(report.error.kind, CostErrorKind::UnsupportedGpu);
    EXPECT_NE(report.error.message.find("Project Settings > Quality > Shader Cost"), std::string::npos) << report.error.message;
    // R19: the request's own GPUs replace the project's, by any name
    report = measure(*measuring, {"mesh:Ult"}, {"mali-g615 MC6"});
    ASSERT_TRUE(report.complete()) << report.error.message;
    EXPECT_EQ(report.mainGpu, "Mali-G615");
    // the first one decides the device tier: the number shown is not another's, though the project's main one is there
    project.settings().setShaderCostGpus({{"Mali-G57", true}});
    EXPECT_EQ(measure(*measuring, {"mesh:Ult"}, {"Mali-G615", "Mali-G57"}).mainGpu, "Mali-G615");
    report = measure(*measuring, {"mesh:Ult"}, {"Mali-G59"});
    EXPECT_EQ(report.error.kind, CostErrorKind::UnsupportedGpu);
    EXPECT_NE(report.error.message.find("Mali-G57"), std::string::npos) << report.error.message;
}

TEST_F(ShaderCostServiceTest, FailuresAreReportedAndNotCached) {
    std::unique_ptr<ShaderCostService> measuring = service();
    EXPECT_EQ(measure(*measuring, {"mesh:Nope"}).error.kind, CostErrorKind::InvalidShader);
    EXPECT_EQ(measure(*measuring, std::vector<std::string>{}).error.kind, CostErrorKind::InvalidShader);
    EXPECT_EQ(tool.runs, 0);
    // one shader that does not compile leaves the others their costs
    ShaderCostReport report = measure(*measuring, {"depth", "mesh:Ult"}, {"Mali-G57"});
    EXPECT_TRUE(report.ok());
    EXPECT_FALSE(report.complete());
    ASSERT_EQ(report.shaders.size(), 2u);
    EXPECT_NE(report.shaders[0].error.message.find("syntax error"), std::string::npos) << report.shaders[0].error.message;
    EXPECT_EQ(report.shaders[1].costs.size(), 2u);

    tool.refuse = true;
    report = measure(*measuring, {"mesh:Ult,Uv1"}, {"Mali-G615"});
    EXPECT_FALSE(report.complete());
    EXPECT_EQ(report.shaders.front().failures.size(), 2u);
    EXPECT_TRUE(report.shaders.front().costs.empty());
    tool.refuse = false;
    EXPECT_TRUE(measure(*measuring, {"mesh:Ult,Uv1"}, {"Mali-G615"}).complete()) << "a failure is tried again";
}

TEST_F(ShaderCostServiceTest, CancelAndShutdown) {
    tool.hang = true;
    std::unique_ptr<ShaderCostService> measuring = service();
    ShaderCostRequest request;
    request.specs = {"mesh:Ult"};
    const std::shared_ptr<ShaderCostJob> job = measuring->analyze(&project, request);
    while (tool.runs == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    EXPECT_FALSE(job->done());
    job->cancel();
    ASSERT_TRUE(job->wait(60000));
    EXPECT_EQ(job->report().error.kind, CostErrorKind::Cancelled);
    EXPECT_TRUE(job->report().shaders.empty()) << "no half report";

    const int runs = tool.runs;
    const std::shared_ptr<ShaderCostJob> running = measuring->analyze(&project, request);
    while (tool.runs == runs && !running->done()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    EXPECT_FALSE(running->done());
    measuring->shutdown();
    EXPECT_TRUE(running->done());
    EXPECT_EQ(running->report().error.kind, CostErrorKind::Cancelled);
    const std::shared_ptr<ShaderCostJob> late = measuring->analyze(&project, request);
    EXPECT_TRUE(late->done()) << "nothing starts afterwards";
    EXPECT_EQ(late->report().error.kind, CostErrorKind::Cancelled);
}

TEST(ShaderCostCacheTest, LeastRecentlyUsedGoFirst) {
    jasperengine::test::TempDir dir;
    ShaderCostCache cache;
    ShaderStageCost cost;
    cost.gpu = "Mali-G57";
    cost.programs.push_back({"Main", {}, {}});
    const uint64_t size = toJson(cost).dump().size();
    cache.open(dir.path(), size * 4);
    const auto now = fs::file_time_type::clock::now();
    for (int i = 0; i < 4; i++) {
        cache.store(std::to_string(i), cost);
        fs::last_write_time(dir.path() / (std::to_string(i) + ".json"), now - std::chrono::hours(10 - i));
    }
    ShaderStageCost read;
    ASSERT_TRUE(cache.load("0", read)) << "used now";
    EXPECT_EQ(read, cost);
    cache.store("4", cost);
    EXPECT_TRUE(dir.exists("0.json"));
    EXPECT_FALSE(dir.exists("1.json"));
    EXPECT_TRUE(dir.exists("4.json"));
    dir.write("4.json", "{\"gpu\":");
    EXPECT_FALSE(cache.load("4", read)) << "a damaged file is measured again";
    cache.open({});
    EXPECT_FALSE(cache.load("0", read)) << "no project, no cache";
}

// Needs Arm's Mali Offline Compiler: JASPER_MALIOC=<malioc> --gtest_also_run_disabled_tests
TEST(ShaderCostRealTool, DISABLED_SpriteOnEveryDefaultGpu) {
    const char* path = std::getenv("JASPER_MALIOC");
    ASSERT_TRUE(path && *path) << "set JASPER_MALIOC to malioc";
    ShaderCostService service(std::make_unique<MaliocProvider>());
    ShaderCostRequest request;
    request.specs = {kCheckShader};
    const std::shared_ptr<ShaderCostJob> job = service.analyze(nullptr, request);
    ASSERT_TRUE(job->wait(120000));
    const ShaderCostReport& report = job->report();
    ASSERT_TRUE(report.complete()) << checkResultText(report);
    EXPECT_EQ(report.gpus.size(), 4u);
    EXPECT_GE(service.status()->gpus.size(), builtinCores().size());
    for (const std::string& gpu : report.gpus) {
        for (CostStage stage : {CostStage::Fragment, CostStage::Vertex}) {
            const ShaderStageCost* cost = report.shaders.front().cost(gpu, stage);
            ASSERT_NE(cost, nullptr) << gpu;
            EXPECT_GT(cost->cost().value_or(0.0), 0.0) << gpu;
            EXPECT_EQ(cost->basis(), CostBasis::Longest) << gpu;
        }
    }
    // the built-in table is this malioc's list
    for (const GpuCore& core : builtinCores()) {
        const std::vector<std::string>& gpus = service.status()->gpus;
        EXPECT_NE(std::find(gpus.begin(), gpus.end(), core.name), gpus.end()) << core.name;
    }
}

// The cost reads the SPIR-V of the very build an export ships: looking at it changes nothing
TEST(ShaderCostSource, ReadingAShaderLeavesItsBytes) {
    ShaderKey lit;
    std::string error;
    ASSERT_TRUE(ShaderPool::parseShaderSpec("mesh:Puc,Uv1,Nor,Txr", lit, &error)) << error;
    const auto bytes = [](const ShaderData& data) {
        std::vector<std::string> all;
        for (const ShaderStage& stage : data.stages) {
            all.push_back(stage.source);
            if (stage.bytecode.data) all.emplace_back(reinterpret_cast<const char*>(stage.bytecode.data), stage.bytecode.size);
        }
        return all;
    };
    for (ShaderBackend backend : {ShaderBackend::GLES3, ShaderBackend::GLCore, ShaderBackend::D3D11, ShaderBackend::MetalMacOS, ShaderBackend::MetalIOS, ShaderBackend::Vulkan}) {
        std::map<ShaderStageType, std::vector<uint32_t>> seen;
        ShaderBuilder builder;
        const ShaderData plain = builder.buildShaderForExport(lit, nullptr, backend);
        const ShaderData read = builder.buildShaderForExport(lit, nullptr, backend, [&seen](ShaderStageType stage, const std::vector<uint32_t>& spirv) { seen[stage] = spirv; });
        ASSERT_EQ(plain.stages.size(), 2u);
        EXPECT_EQ(bytes(read), bytes(plain)) << ShaderPool::getShaderLangStr(backend);
        ASSERT_EQ(seen.size(), 2u);
        // the lights of Lit, which the scene counts
        EXPECT_NE(shaderLoopCount(shaderLoops(seen[ShaderStageType::FRAGMENT])), LoopCount::Constant);
    }
}

}
