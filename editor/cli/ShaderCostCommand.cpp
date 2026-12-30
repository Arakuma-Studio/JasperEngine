// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "ShaderCostCommand.h"

#include "AppSettings.h"
#include "Out.h"
#include "cli/StdoutToStderr.h"
#include "jobs/JobSystem.h"
#include "shadercost/ShaderCostService.h"
#include "util/FileUtils.h"

#include "json.hpp"

#include <atomic>
#include <csignal>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using namespace jasperengine::editor;
namespace sc = jasperengine::editor::shadercost;
using ordered_json = nlohmann::ordered_json;

namespace {

    std::atomic<bool> shaderCostInterrupted{false};

    void onShaderCostInterrupt(int) {
        shaderCostInterrupted.store(true);
    }

    void attachShaderCostConsole() {
#if defined(_WIN32)
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE* out = nullptr;
            FILE* err = nullptr;
            (void)freopen_s(&out, "CONOUT$", "w", stdout);
            (void)freopen_s(&err, "CONOUT$", "w", stderr);
        }
#endif
    }

    void printShaderCostHelp(const char* executableName) {
        std::printf("Usage: %s shader-cost setup [--package <file>] [--json]\n"
                    "Shader costs on phone GPUs need Arm's Mali Offline Compiler, which each user downloads from Arm.\n"
                    "setup says whether it works on this computer (exit 0), else how to install it here (exit 1).\n"
                    "  --package <file>  unpack it from Arm Performance Studio's downloaded .tgz; installing it means you accept\n"
                    "                    Arm's licence: %s\n"
                    "  --json            the same as data\n",
                    executableName, sc::kMaliocLicenceUrl);
    }

    // The task to its end; Ctrl+C cancels it. Never ShaderCostTask's own job on this thread: it runs processes.
    void finishTask(sc::ShaderCostTask& task) {
        std::string lastStep;
        int lastPercent = -1;
        while (!task.wait(100)) {
            if (shaderCostInterrupted.load()) task.cancel();
            const std::string step = task.step();
            const int percent = static_cast<int>(task.progress() * 10.0f) * 10;
            if (step.empty() || (step == lastStep && percent == lastPercent)) continue;
            lastStep = step;
            lastPercent = percent;
            std::fprintf(stderr, "%s: %d%%\n", step.c_str(), percent);
        }
    }

    ordered_json checkJson(const sc::ShaderCostReport& report) {
        ordered_json out = {{"ok", report.complete()}, {"message", sc::checkResultText(report)}, {"shader", sc::kCheckShader}, {"gpu", report.mainGpu}};
        if (!report.complete()) return out;
        const sc::ShaderStageCost* cost = report.shaders.front().cost(report.mainGpu, sc::CostStage::Fragment);
        if (cost && cost->cost()) {
            out["cycles"] = *cost->cost();
            out["basis"] = sc::basisName(cost->basis());
            out["limited_by"] = cost->limitingUnit()->id;
        }
        return out;
    }

    void printSetupSteps(const sc::SetupInfo& setup) {
        std::printf("%s.\n", setup.message.c_str());
        if (!setup.next.empty()) std::printf("next: %s.\n", setup.next.c_str());
        if (!setup.steps.empty()) std::printf("\nHow to install it on %s:\n", setup.platform.text().c_str());
        int number = 1;
        for (const sc::SetupStep& step : setup.steps) {
            std::printf("\n%d. %s%s\n   %s\n", number++, step.title.c_str(), step.done ? " (done)" : "", step.text.c_str());
            if (!step.url.empty()) std::printf("   page: %s\n", step.url.c_str());
            if (!step.command.empty()) std::printf("   $ %s\n", step.command.c_str());
        }
        if (setup.searched.empty()) return;
        std::printf("\nLooked in:\n");
        for (const std::string& place : setup.searched) std::printf("  %s\n", place.c_str());
    }

}

int ShaderCostCommand::run(int argc, char** argv, const char* executableName) {
    attachShaderCostConsole();
    std::string action, package;
    bool json = false;
    for (int i = 1; i < argc; i++) {
        const std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            printShaderCostHelp(executableName);
            return 0;
        } else if (arg == "--json") {
            json = true;
        } else if (arg == "--package") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "shader-cost setup: --package needs the file downloaded from Arm\n");
                return 2;
            }
            package = argv[++i];
        } else if (action.empty() && arg[0] != '-') {
            action = arg;
        } else {
            std::fprintf(stderr, "shader-cost: unknown argument %s (try --help)\n", arg.c_str());
            return 2;
        }
    }
    if (action != "setup") {
        std::fprintf(stderr, "shader-cost: setup is the only action (try --help)\n");
        return 2;
    }

    std::shared_ptr<sc::ShaderCostJob> check;
    std::shared_ptr<const sc::ShaderCostStatus> status;
    std::string packageError;
    {
        // the engine's log lines go to stderr: stdout is the answer
        const StdoutToStderr quiet;
        Out::setConsoleWindow(nullptr);
        AppSettings::initialize();
        std::signal(SIGINT, onShaderCostInterrupt);
        sc::ShaderCostService& service = sc::ShaderCostService::get();
        if (!package.empty()) {
            std::fprintf(stderr, "Installing Mali Offline Compiler means you accept Arm's licence: %s\n", sc::kMaliocLicenceUrl);
            std::error_code ec;
            const std::filesystem::path absolute = std::filesystem::absolute(FileUtils::pathFromUtf8(package), ec);
            const std::shared_ptr<sc::MaliocInstallJob> install = service.installPackage(absolute, sc::ShaderCostService::searchFor(nullptr));
            finishTask(*install);
            packageError = install->error();
        }
        // looks for it, and measures the sprite shader when it is there
        sc::ShaderCostRequest request;
        request.specs = {sc::kCheckShader};
        request.gpus = {sc::mainGpu(sc::defaultTargetGpus())};
        check = service.analyze(nullptr, request);
        finishTask(*check);
        status = service.status();
        service.shutdown();
        jasperengine::jobs::shutdown();
        std::signal(SIGINT, SIG_DFL);
    }

    const sc::ShaderCostReport& report = check->report();
    const bool ready = report.complete() && packageError.empty();
    if (json) {
        ordered_json out = {{"ready", ready}};
        if (!packageError.empty()) out["error"] = packageError;
        if (const std::optional<sc::ToolInstall>& tool = status->detection.install) {
            out["tool"] = {{"path", FileUtils::pathToUtf8(tool->executable)}, {"version", tool->version}, {"build", tool->build}, {"source", tool->source}};
            out["check"] = checkJson(report);
        }
        if (!status->detection.preferenceProblem.empty()) out["preference_problem"] = status->detection.preferenceProblem;
        if (status->state == sc::ShaderCostStatus::State::Missing) out["setup"] = sc::toJson(status->setup);
        std::printf("%s\n", out.dump(2, ' ', false, ordered_json::error_handler_t::replace).c_str());
        return ready ? 0 : 1;
    }
    if (!packageError.empty()) std::fprintf(stderr, "shader-cost setup: %s\n", packageError.c_str());
    if (const std::optional<sc::ToolInstall>& tool = status->detection.install) {
        std::printf("Mali Offline Compiler %s (%s): %s\n", tool->version.c_str(), tool->source.c_str(), FileUtils::pathToUtf8(tool->executable).c_str());
        if (!status->detection.preferenceProblem.empty()) std::printf("note: %s\n", status->detection.preferenceProblem.c_str());
        std::printf("%s: %s\n", report.complete() ? "check" : "check failed", sc::checkResultText(report).c_str());
        if (ready) std::printf("ready\n");
    } else if (status->state == sc::ShaderCostStatus::State::Missing) {
        printSetupSteps(status->setup);
    } else {
        std::printf("%s\n", sc::checkResultText(report).c_str());
    }
    return ready ? 0 : 1;
}
