// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Reading malioc's answers (docs/specs/S108-shader-cost.md R8-R10, R13, AC7, AC8): saved reports of the engine's sprite
// and Lit shaders for each GPU generation, and every way a run can go wrong. None gives a cost of zero.

#include "shadercost/MaliocProvider.h"

#include "shadercost/ShaderCostSettings.h"
#include "vcs/ProcessExec.h"

#include "json.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

namespace MaliocProviderTest_cpp {

using namespace jasperengine::editor;
using namespace jasperengine::editor::shadercost;
using nlohmann::json;

namespace {

    std::string saved(const std::string& name) {
        std::ifstream in(std::filesystem::path(JASPER_TEST_FIXTURES_DIR) / "shadercost" / name, std::ios::binary);
        EXPECT_TRUE(in) << name;
        return std::string(std::istreambuf_iterator<char>(in), {});
    }

    vcs::ProcessResult answered(int exitCode, const std::string& out, const std::string& err = "") {
        vcs::ProcessResult result;
        result.exitCode = exitCode;
        result.out = out;
        result.err = err;
        return result;
    }

    ShaderStageCost costOf(const std::string& file, CostStage stage, const std::string& gpu) {
        ShaderStageCost cost;
        CostError error;
        EXPECT_TRUE(readMaliocResult(answered(0, saved(file)), stage, gpu, cost, error)) << file << ": " << error.message;
        return cost;
    }

    // the error of a run that must give no cost
    CostError failureOf(const vcs::ProcessResult& result, CostStage stage = CostStage::Fragment, const std::string& gpu = "Mali-G57") {
        ShaderStageCost cost;
        cost.programs.resize(1);
        CostError error;
        EXPECT_FALSE(readMaliocResult(result, stage, gpu, cost, error));
        EXPECT_TRUE(cost.programs.empty()) << "nothing half read is left";
        EXPECT_FALSE(cost.cost());
        EXPECT_FALSE(error.message.empty());
        return error;
    }

    CostError failureOf(const std::function<void(json&)>& change) {
        json report = json::parse(saved("sprite.fragment.Mali-G57.json"));
        change(report);
        return failureOf(answered(0, report.dump()));
    }

}

TEST(MaliocProvider, EveryGeneration) {
    // Valhall: the aggregate and the unit that fills it tie, and the specific one is named
    const ShaderStageCost valhall = costOf("sprite.fragment.Mali-G57.json", CostStage::Fragment, "Mali-G57");
    EXPECT_DOUBLE_EQ(valhall.cost().value_or(-1), 1.5);
    EXPECT_EQ(valhall.basis(), CostBasis::Longest);
    ASSERT_NE(valhall.limitingUnit(), nullptr);
    EXPECT_EQ(valhall.limitingUnit()->id, "arith_sfu");
    EXPECT_EQ(costText(valhall), "1.50 cycles, limited by special functions (pow, sqrt, sin...)");
    EXPECT_EQ(valhall.architecture, "Valhall");
    EXPECT_EQ(valhall.toolVersion, "2026.7.0");
    EXPECT_EQ(valhall.toolBuild, "39474b");
    EXPECT_EQ(valhall.driver, "r51p0-00rel0");
    EXPECT_EQ(valhall.statistic(kWorkRegisters), 25.0);
    EXPECT_EQ(valhall.statistic(kThreadOccupancy), 100.0);
    EXPECT_EQ(valhall.statistic(kFp16Share), 0.0);
    EXPECT_EQ(valhall.flag(kChangesCoverage), false);

    const ShaderStageCost bifrost = costOf("sprite.fragment.Mali-G52.json", CostStage::Fragment, "Mali-G52");
    EXPECT_NEAR(bifrost.cost().value_or(-1), 1.4583, 0.0001);
    EXPECT_EQ(bifrost.limitingUnit()->id, "arithmetic");
    const ShaderStageCost fifth = costOf("sprite.fragment.Immortalis-G925.json", CostStage::Fragment, "Immortalis-G925");
    EXPECT_DOUBLE_EQ(fifth.cost().value_or(-1), 0.75);

    // a vertex runs Position, then Varying; the 5th generation has one program
    const ShaderStageCost vertex = costOf("sprite.vertex.Mali-G57.json", CostStage::Vertex, "Mali-G57");
    ASSERT_EQ(vertex.programs.size(), 2u);
    EXPECT_DOUBLE_EQ(vertex.cost().value_or(-1), 3.0 + 5.0);
    EXPECT_EQ(vertex.limitingUnit()->id, "load_store");
    EXPECT_EQ(vertex.statistic(kWorkRegisters), 17.0) << "the worst of both programs";
    EXPECT_DOUBLE_EQ(costOf("sprite.vertex.Mali-G52.json", CostStage::Vertex, "Mali-G52").cost().value_or(-1), 7.0);
    EXPECT_EQ(costOf("sprite.vertex.Immortalis-G925.json", CostStage::Vertex, "Immortalis-G925").programs.size(), 1u);

    for (const ShaderStageCost& cost : {valhall, bifrost, fifth, vertex}) {
        ShaderStageCost back;
        ASSERT_TRUE(fromJson(json::parse(toJson(cost).dump()), back));
        EXPECT_EQ(back, cost) << cost.gpu;
    }
}

TEST(MaliocProvider, UnknownLongestPath) {
    const ShaderStageCost cost = costOf("lit_shadows.fragment.Mali-G57.json", CostStage::Fragment, "Mali-G57");
    EXPECT_FALSE(cost.cost(CostBasis::Longest)) << "unknown, not zero";
    EXPECT_EQ(cost.limitingUnit(CostBasis::Longest), nullptr);
    EXPECT_EQ(cost.basis(), CostBasis::Total);
    EXPECT_DOUBLE_EQ(cost.cost().value_or(-1), 109.0);
    EXPECT_EQ(cost.limitingUnit()->id, "load_store");
    EXPECT_EQ(cost.statistic(kSpillBytes), 116.0);
    EXPECT_EQ(cost.flag(kUniformComputation), true);
    EXPECT_EQ(cyclesText(cost.cost(CostBasis::Longest)), "unknown");
    const json written = toJson(cost);
    EXPECT_EQ(written["basis"], "total");
    EXPECT_TRUE(written["programs"][0]["units"][0]["longest"].is_null());
    ShaderStageCost back;
    ASSERT_TRUE(fromJson(written, back));
    EXPECT_EQ(back, cost);

    // null and -1 of a statistic are "not known"
    json report = json::parse(saved("sprite.fragment.Mali-G57.json"));
    for (json& property : report["shaders"][0]["variants"][0]["properties"]) {
        if (property["name"] == "fp16_arithmetic") property["value"] = -1;
        if (property["name"] == "work_registers_used") property["value"] = nullptr;
    }
    ShaderStageCost unknown;
    CostError error;
    ASSERT_TRUE(readMaliocResult(answered(0, report.dump()), CostStage::Fragment, "Mali-G57", unknown, error)) << error.message;
    EXPECT_FALSE(unknown.statistic(kFp16Share));
    EXPECT_FALSE(unknown.statistic(kWorkRegisters));
}

TEST(MaliocProvider, FailuresAreNeverACost) {
    // exit 1: the shader does not compile, in JSON
    CostError error = failureOf(answered(1, R"({"producer":{"build":"39474b","name":"Mali Offline Compiler","version":[2026,7,0]},
        "schema":{"name":"error","version":0},"shaders":[{"errors":["0:5: L0002: Undeclared variable 'y'"],"filename":"STDIN",
        "hardware":{"core":"Mali-G57"},"shader":{"api":"OpenGL ES","type":"Fragment"},"warnings":[]}]})"));
    EXPECT_EQ(error.kind, CostErrorKind::CompileFailed);
    EXPECT_NE(error.message.find("Undeclared variable 'y'"), std::string::npos) << error.message;
    // exit 2: a usage error, as text
    error = failureOf(answered(2, "", "Mali Offline Compiler v2026.7.0 (Build 39474b)\n\nERROR:  \n   Mali-G59 is an invalid target core.\n\nUsage: \n   malioc [--vertex"));
    EXPECT_EQ(error.kind, CostErrorKind::ToolFailed);
    EXPECT_NE(error.message.find("Mali-G59 is an invalid target core."), std::string::npos) << error.message;
    EXPECT_EQ(error.message.find("Usage"), std::string::npos) << error.message;
    // a crash, with a whole report before it
    error = failureOf(answered(139, saved("sprite.fragment.Mali-G57.json")));
    EXPECT_NE(error.message.find("139"), std::string::npos) << error.message;
    vcs::ProcessResult result;
    result.timedOut = true;
    EXPECT_EQ(failureOf(result).kind, CostErrorKind::Timeout);
    result = {};
    result.cancelled = true;
    EXPECT_EQ(failureOf(result).kind, CostErrorKind::Cancelled);
    result = {};
    result.spawnFailed = true;
    result.spawnError = "Permission denied";
    EXPECT_NE(failureOf(result).message.find("Permission denied"), std::string::npos);
    result = answered(0, saved("sprite.fragment.Mali-G57.json"));
    result.truncated = true;
    EXPECT_EQ(failureOf(result).kind, CostErrorKind::ToolFailed);

    const std::string whole = saved("sprite.fragment.Mali-G57.json");
    failureOf(answered(0, whole.substr(0, whole.size() / 2)));
    failureOf(answered(0, ""));
    failureOf(answered(0, "[]"));
    failureOf(answered(0, "Segmentation fault"));
    failureOf(answered(0, whole), CostStage::Vertex);
    failureOf(answered(0, whole), CostStage::Fragment, "Mali-G52");

    EXPECT_NE(failureOf([](json& r) { r["schema"]["version"] = 3; }).message.find("reads version 2"), std::string::npos) << "an unknown schema names the known one";
    failureOf([](json& r) { r["shaders"] = json::array(); });
    failureOf([](json& r) { r["shaders"][0]["variants"] = json::array(); });
    failureOf([](json& r) { r["shaders"][0].erase("variants"); });
    failureOf([](json& r) { r["shaders"][0]["variants"][0]["performance"]["pipelines"] = json::array(); });
    failureOf([](json& r) { r["shaders"][0]["variants"][0]["performance"]["total_cycles"]["cycle_count"].erase(0); });
    failureOf([](json& r) { r["shaders"][0]["variants"][0]["performance"]["longest_path_cycles"]["cycle_count"][0] = "1.5"; });
    failureOf([](json& r) { r["shaders"][0]["variants"][0]["performance"]["longest_path_cycles"]["cycle_count"][0] = -1; });
    failureOf([](json& r) {
        for (const char* path : {"longest_path_cycles", "total_cycles"})
            for (json& cycles : r["shaders"][0]["variants"][0]["performance"][path]["cycle_count"]) cycles = nullptr;
    });
}

// AC8: the arguments are the engine's, with a core malioc listed: nothing a tool call says becomes an option
TEST(MaliocProvider, NoHostileTextInACommandLine) {
    EXPECT_EQ(maliocArguments(CostStage::Fragment, "Mali G1"), (std::vector<std::string>{"--format", "json", "--fragment", "-c", "Mali G1", "-"}));
    std::vector<std::string> gpus;
    std::string error;
    ASSERT_TRUE(readMaliocList(R"list({"producer":{},"schema":{"name":"list","version":0},"cores":[
        {"core":"Mali G1","apis":["OpenGL ES","Vulkan"]},{"core":"--vulkan","apis":["OpenGL ES"]},{"core":"-D X=$(reboot)","apis":["OpenGL ES"]},
        {"core":"Mali-G57; rm -rf ~","apis":["OpenGL ES"]},{"core":"Mali-CL","apis":["OpenCL"]},{"core":"Mali-G57","apis":["OpenGL ES"]}]})list", gpus, error)) << error;
    EXPECT_EQ(gpus, (std::vector<std::string>{"Mali G1", "Mali-G57"}));
    for (const char* name : {"--vulkan", "-D X=1", "Mali-G57; reboot", "$(reboot)", "Mali-G57\n--vulkan", "../../malioc"})
        EXPECT_EQ(coreFromName(name, gpus), "") << name;
    EXPECT_FALSE(readMaliocList("malioc: no licence", gpus, error));
    EXPECT_FALSE(readMaliocList(R"({"schema":{"name":"list","version":1},"cores":[]})", gpus, error));
    EXPECT_FALSE(readMaliocList(R"({"schema":{"name":"list","version":0},"cores":[]})", gpus, error));
}

// R10: derived, only where the core's width is known
TEST(MaliocProvider, DerivedOperations) {
    EXPECT_DOUBLE_EQ(derivedOperations("Mali-G57", "arith_sfu", 1.5).value().count, 12.0);
    EXPECT_DOUBLE_EQ(derivedOperations("Mali-G57", "arith_fma", 1.0).value().count, 32.0);
    EXPECT_DOUBLE_EQ(derivedOperations("Mali G1", "arith_fma", 1.0).value().count, 128.0);
    EXPECT_FALSE(derivedOperations("Mali-G52", "arithmetic", 1.0));
    EXPECT_FALSE(derivedOperations("Mali-G9999", "arith_sfu", 1.0));
    EXPECT_FALSE(derivedOperations("Mali-G57", "texture", 1.0));
    EXPECT_FALSE(derivedOperations("Mali-G57", "arith_sfu", std::nullopt));
}

}
