// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/DeviceCompare.h"

#include "Project.h"
#include "ShippingTypes.h"
#include "input/InputScript.h"
#include "io/AtomicFile.h"
#include "platform/DeviceRunner.h"
#include "player/ContentManifest.h"
#include "player/LaunchArgsFile.h"
#include "pool/ShaderPool.h"
#include "project/ProjectSettings.h"
#include "project/ProjectSettingsTypes.h"
#include "project/ProjectShaders.h"
#include "project/SceneProject.h"
#include "recorder/RecordInput.h"
#include "shader/ShaderBuilder.h"
#include "shader/ShaderDataSerializer.h"
#include "shader/ShaderManifest.h"
#include "shader/ShaderSourceOverrides.h"
#include "shadercost/ShaderCompare.h"
#include "shadercost/ShaderCostService.h"
#include "shadercost/ShaderCostSettings.h"
#include "thread/ThreadUtil.h"
#include "util/FileUtils.h"
#include "util/SafeWrite.h"
#include "util/Sha256.h"

#include "stb_image.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iterator>
#include <map>
#include <set>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace jasperengine::editor::shadercost {

namespace {

    constexpr uint32_t kMostFrames = 600;            // a --profile-capture holds no more
    constexpr uint32_t kFewestFrames = 90;
    constexpr int kSecondsAway = 3;                  // a phone adb does not find for so long is unplugged
    constexpr uint32_t kFramesAfterCapture = 5;      // the picture's frame, once the timed ones are over
    constexpr const char* kManifestName = "content-manifest.json";
    constexpr const char* kReplayInContent = "assets/je-compare/replay.input.json";
    constexpr const char* kReplayPath = "asset://je-compare/replay.input.json";
    // in the app's own files folder
    constexpr const char* kCaptureOnPhone = "je-compare.jetrace.json";
    constexpr const char* kPictureOnPhone = "je-compare.png";

    bool readPhoneFile(const fs::path& path, std::string& bytes) {
        std::ifstream in(path, std::ios::binary);
        if (!in) return false;
        bytes.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        return true;
    }

    json phoneRounded(double value) {
        return std::round(value * 1000.0) / 1000.0;
    }

    const char* versionName(ComparePhone::Version version) {
        switch (version) {
            case ComparePhone::Version::Before: return "before";
            case ComparePhone::Version::After: return "after";
            case ComparePhone::Version::Hidden: return "hidden";
        }
        return "";
    }

}

json toJson(const DeviceCompareReport& report) {
    json data = {{"name", report.name}};
    if (!report.id.empty()) data["id"] = report.id;   // none: what was asked for is no phone it can use
    if (!report.gpu.empty())
        data["gpu"] = {{"name", report.gpu}, {"core", report.core.empty() ? json(nullptr) : json(report.core)}, {"tier", report.tier.empty() ? json(nullptr) : json(report.tier)}};
    if (!report.left.empty()) data["left_on_device"] = report.left;
    if (!report.error.empty()) {
        data["error"] = report.error;
        return data;
    }
    data["input"] = report.input.empty() ? json(nullptr) : json(report.input);
    data["frames"] = report.frames;
    if (!report.failure.empty()) {
        data["failure"] = report.failure;
        return data;
    }
    const DeviceTiming& timing = report.timing;
    json time = {{"result", timingName(timing.result)}, {"measured", timing.measured}};
    if (!timing.why.empty()) time["why"] = timing.why;
    if (timing.measured) {
        time["passes"] = timing.passes.empty() ? json("the whole frame") : json(timing.passes);
        time["before_ms"] = phoneRounded(timing.beforeMs);
        time["after_ms"] = phoneRounded(timing.afterMs);
        time["noise_ms"] = phoneRounded(timing.noiseMs);
        json runs = json::array();
        for (const TimedRun& run : timing.runs)
            runs.push_back({{"version", run.after ? "after" : "before"}, {"median_ms", phoneRounded(run.medianMs)}, {"frames", run.frames}});
        time["runs"] = std::move(runs);
    }
    data["gpu_time"] = std::move(time);
    json picture = {{"looks_the_same", report.pictureProblem.empty() ? json(report.looksTheSame) : json(nullptr)}};
    if (!report.pictureProblem.empty()) picture["why"] = report.pictureProblem;
    const ImageDifference& d = report.difference;
    if (d.comparable) picture["largest_difference_255"] = std::round(d.largest * 2550.0) / 10.0;
    if (report.noise.comparable) picture["noise_255"] = std::round(report.noise.largest * 2550.0) / 10.0;
    if (d.comparable && d.flipPeak > 0.0) picture["flip"] = {{"mean", std::round(d.flipMean * 1e4) / 1e4}, {"p99", std::round(d.flipP99 * 1e4) / 1e4}, {"peak", std::round(d.flipPeak * 1e4) / 1e4}};
    data["picture"] = std::move(picture);
    return data;
}

// ---------------------------------------------------------------- the runs

std::string shaderProblem(const std::string& line, const std::string& basename) {
    // the names ShaderPool gives a variant: mesh_shaders_water_UltUv1, or without properties mesh_shaders_water
    const std::string name = "_" + basename;
    const auto names = [&name](const std::string& text) {
        for (size_t at = text.find(name); at != std::string::npos; at = text.find(name, at + 1)) {
            const size_t end = at + name.size();
            if (end == text.size() || text[end] == '_' || text[end] == ' ' || text[end] == ',') return true;
        }
        return false;
    };
    if (const size_t at = line.find(" is not in this build"); at != std::string::npos)
        return names(line.substr(0, at)) ? "it draws with another shader there: " + line : "";
    for (const char* refused : {"failed to compile at runtime", "Shader build failed: ", "Shader resource creation failed: "})
        if (line.find(refused) != std::string::npos) return names(line) ? "the phone cannot use it: " + line : "";
    if (const size_t at = line.find(" failed: "); at != std::string::npos && line.find("[gpu] warm-up done") != std::string::npos)
        return names(line.substr(at)) ? "the phone cannot use it: " + line : "";
    return "";
}

void compareOnPhone(ComparePhone& phone, ShaderType type, ImageTolerance tolerance, const std::vector<std::string>& cores, const DeviceStep& step,
                    DeviceCompareReport& report) {
    using Version = ComparePhone::Version;
    // before, after, after, before: what changes steadily over the runs (the heat) weighs on both the same
    constexpr Version kOrder[] = {Version::Before, Version::After, Version::After, Version::Before, Version::Hidden};
    ComparePhone::Run runs[5];

    const auto everyRun = [&]() {
        for (size_t i = 0; i < 5; i++) {
            if (!step("Phone run " + std::to_string(i + 1) + " of 5: " + versionName(kOrder[i]), static_cast<float>(i) / 6.0f)) {
                report.cancelled = true;
                report.error = "cancelled";
                return false;
            }
            const bool timed = kOrder[i] != Version::Hidden;
            if (!phone.run(kOrder[i], timed, runs[i], report.error)) return false;
            if (i == 0) {
                const PhoneGpu gpu = phoneGpu(runs[0].gpu, cores);
                report.gpu = runs[0].gpu;
                report.tier = runs[0].tier;
                report.mali = gpu.mali;
                report.core = gpu.core;
            }
            if (runs[i].failure.empty()) continue;
            if (kOrder[i] == Version::After) {
                report.failure = runs[i].failure;
                return false;
            }
            // hidden: only what tells whether the shader shows is lost
            if (kOrder[i] == Version::Before) {
                report.error = "the version before does not run on " + report.name + " as it should, so there is nothing to compare to: " + runs[i].failure;
                return false;
            }
        }
        return true;
    };
    const bool complete = everyRun();
    step("Giving the phone its files back", 5.0f / 6.0f);
    std::string left;
    if (!phone.putBack(left)) report.left = left;
    if (!complete) return;

    // ---- time

    std::array<GpuCapture, 4> captures;
    std::string unreadable;
    for (size_t i = 0; i < captures.size() && unreadable.empty(); i++) readGpuCapture(runs[i].capture, captures[i], unreadable);
    if (!unreadable.empty()) report.timing.why = unreadable;
    else report.timing = compareTimes(captures, affectedPasses(type));
    if (std::any_of(std::begin(runs), std::begin(runs) + 4, [](const ComparePhone::Run& run) { return run.hot; })) {
        report.timing.result = DeviceTiming::Result::NoDifference;
        report.timing.why = "the phone got hot and lowered its quality during a run: let it cool, then compare again";
    }

    // ---- pictures

    const bool flip = tolerance == ImageTolerance::Similar;
    const ImageDifference none = compareImages(runs[0].picture, runs[0].picture, false);
    report.beforeImage = std::move(runs[0].picture);
    report.afterImage = std::move(runs[1].picture);
    const FloatImage &beforeAgain = runs[3].picture, &afterAgain = runs[2].picture;
    report.noise = compareImages(report.beforeImage, beforeAgain, flip);
    report.difference = compareImages(report.beforeImage, report.afterImage, flip);
    const ImageDifference afterNoise = compareImages(report.afterImage, afterAgain, flip);
    const auto repeats = [&](const ImageDifference& noise) { return noise.comparable && withinTolerance(noise, none, tolerance); };
    if (!repeats(report.noise)) {
        report.pictureProblem = "two runs of the version before do not draw the same frame" + std::string(report.noise.comparable ? "" : " (" + report.noise.problem + ")") +
                                ": something in the scene is random or follows the real clock";
        return;
    }
    if (!repeats(afterNoise)) {
        report.pictureProblem = "two runs of the new version do not draw the same frame" + std::string(afterNoise.comparable ? "" : " (" + afterNoise.problem + ")");
        return;
    }
    // the pair that differs least from a mistake of one run: both must be out for a real difference
    const ImageDifference second = compareImages(beforeAgain, afterAgain, flip);
    report.looksTheSame = withinTolerance(report.difference, report.noise, tolerance) && withinTolerance(second, report.noise, tolerance);
    if (!report.looksTheSame) {
        if (withinTolerance(report.difference, report.noise, tolerance)) report.difference = second;
        return;
    }
    if (!runs[4].failure.empty()) {
        report.pictureProblem = "nothing tells whether the shader shows in this frame: hiding it failed (" + runs[4].failure + ")";
        return;
    }
    const ImageDifference hidden = compareImages(report.beforeImage, runs[4].picture, false);
    if (!hidden.comparable) report.pictureProblem = "nothing tells whether the shader shows in this frame: " + hidden.problem;
    else if (hidden.largest <= std::max(kIdenticalLargest, report.noise.largest))
        report.pictureProblem = "the frame compared does not show the shader: record input that brings it on screen, or name the scene it is in";
}

std::string newerThanBuild(const std::vector<fs::path>& roots, fs::file_time_type built, const std::function<bool(const fs::path&)>& skip) {
    fs::file_time_type newest = built;
    std::string found;
    const auto look = [&](const fs::path& path) {
        std::error_code ec;
        const fs::file_time_type written = fs::last_write_time(path, ec);
        if (ec || written <= newest || skip(path)) return;
        newest = written;
        found = FileUtils::pathToGenericUtf8(path);
    };
    for (const fs::path& root : roots) {
        std::error_code ec;
        if (fs::is_regular_file(root, ec)) look(root);
        fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
        while (!ec && it != end) {
            const std::string name = FileUtils::pathToUtf8(it->path().filename());
            const bool folder = it->is_directory(ec);
            // the editor's own folders and version control's
            if (folder && (name.empty() || name[0] == '.' || skip(it->path()))) it.disable_recursion_pending();
            else if (!folder && !name.empty() && name[0] != '.') look(it->path());
            it.increment(ec);
        }
    }
    return found;
}

// ---------------------------------------------------------------- the plan

struct DeviceComparePlan {
    std::string shader, basename;
    ShaderType type = ShaderType::MESH;
    std::string device, scene, input;
    unsigned int minSdk = 0;
    uint32_t frames = 0;
    std::string replay;                              // the file's text
    fs::path projectDir, internalDir, contentDir;
    std::string manifestText;                        // of the build's content
    player::ContentManifest manifest;
    ShaderBackend backend = ShaderBackend::GLES3;
    std::map<std::string, ShaderKey> files;          // the shader's compiled files, content-relative
    std::map<std::string, std::string> sources;      // its source files the build ships (the game reads its parameters there), by content name
    std::vector<fs::path> roots;                     // of what the build was made from
    std::set<fs::path> own;                          // the shader's files
    std::vector<std::string> cores;

    std::string buildCall() const {
        return "build_project {\"mode\": \"player\", \"platform\": \"android\", \"development\": true, \"run_device\": \"" + device + "\"}";
    }
};

std::optional<CostDevice> comparedPhone(const fs::path& internalDir, const std::string& device) {
    const platform::DeviceRecords records = platform::DeviceRecords::load(internalDir);
    const platform::DeviceRecords::LastGpu& last = records.lastGpu;
    if (last.name.empty()) return std::nullopt;
    if (!device.empty() && device != "auto") {
        const platform::DeviceRecord* record = records.find(device);
        if (!record || record->name != last.device) return std::nullopt;
    }
    DeviceTier tier = DeviceTier::Medium;
    return DeviceNames::tierFromName(last.tier.c_str(), tier) ? CostDevice(last.name, tier) : CostDevice(last.name);
}

std::shared_ptr<const DeviceComparePlan> planDeviceCompare(Project* project, const std::string& shader, ShaderType type, const DeviceCompareRequest& request,
                                                           std::string& error) {
    auto plan = std::make_shared<DeviceComparePlan>();
    plan->shader = shader;
    plan->type = type;
    plan->device = request.device.empty() ? "auto" : request.device;
    plan->projectDir = project->getProjectPath();
    plan->internalDir = project->getProjectInternalPath();
    plan->contentDir = plan->internalDir / "export" / "player-android" / "content";
    plan->minSdk = std::max(project->settings().getAndroidProjectSettings().minSdk, AndroidProjectSettings::MIN_SDK_FLOOR);
    plan->cores = knownCores(ShaderCostService::get().status()->gpus);

    // ---- the replay

    std::string text;
    std::shared_ptr<input::ParsedScript> script;
    if (request.input.empty()) {
        // the game with nobody playing, the same random numbers each time
        text = json{{"format", input::SCRIPT_FORMAT}, {"version", input::SCRIPT_VERSION}, {"kind", "recording"}, {"start", "play"}, {"fixed_fps", 60},
                    {"seed", 1}, {"frames", kMostFrames + kFramesAfterCapture + 5}, {"events", json::array()}}.dump();
    } else {
        if (!recordinput::RecordInput::get().loadReplay(request.input, script, error)) return nullptr;
        const fs::path given = FileUtils::pathFromUtf8(request.input);
        if (!readPhoneFile(given.is_absolute() ? given : plan->projectDir / given, text)) {
            error = "cannot read " + request.input;
            return nullptr;
        }
        plan->input = request.input;
    }
    if (!script) {
        script = std::make_shared<input::ParsedScript>();
        if (!input::parseScript(text, *script, error)) return nullptr;
    }
    const uint32_t length = script->lastFrame();
    if (length < kFewestFrames + kFramesAfterCapture) {
        error = plan->input + " is " + std::to_string(length) + " frames long: a comparison needs " + std::to_string(kFewestFrames + kFramesAfterCapture) + " or more";
        return nullptr;
    }
    uint32_t sceneId = request.sceneId;
    if (sceneId == 0 && !script->header.scene.empty()) sceneId = project->findSceneByPath(FileUtils::pathFromUtf8(script->header.scene));
    if (sceneId != 0) {
        const SceneProject* scene = project->getScene(sceneId);
        if (!scene || !scene->inBuild) {
            error = "the scene " + (scene ? scene->name : std::to_string(sceneId)) + " is not in the build: add it to Build Settings, then build again";
            return nullptr;
        }
        plan->scene = std::to_string(sceneId);
    }
    plan->replay = text;
    plan->frames = std::min(kMostFrames, length - kFramesAfterCapture);

    // ---- the build

    if (!readPhoneFile(plan->contentDir / kManifestName, plan->manifestText) || !player::ContentManifest::parse(plan->manifestText, plan->manifest, error)) {
        error = "the project has no Android build to compare with: " + plan->buildCall() + " makes one and runs it";
        return nullptr;
    }
    if (plan->manifest.playerId.find("-development") == std::string::npos) {
        error = "the last Android build is not a Development Build, and only one runs two versions of a shader: " + plan->buildCall();
        return nullptr;
    }
    if (!plan->manifest.packs.empty()) {
        error = "the last Android build packs its content, so one shader of it cannot be replaced: " + plan->buildCall();
        return nullptr;
    }
    plan->backend = shaderBackendOf(BuildPlatform::Android, plan->manifest.backend);
    std::set<ShaderKey> keys;
    project->shaders().collectBuildShaderKeys(keys);
    const ShaderOverrides& overrides = project->shaders().getShaderOverrides();
    keys = project->shaders().finishBuildShaderKeys(keys, overrides.additions, overrides.exclusions);
    for (ShaderKey key : keys) {
        const uint16_t custom = ShaderPool::getCustomIdFromKey(key);
        if (custom == 0 || ShaderPool::getShaderTypeFromKey(key) != type || ShaderReference::getBase(ShaderPool::getCustomShaderName(custom)) != shader) continue;
        plan->basename = ShaderPool::getCustomShaderBasename(ShaderPool::registerCustomShader(shader));
        const std::string file = "assets/shaders/" + ShaderPool::getShaderFileStr(ShaderPool::getShaderStr(type, ShaderPool::getPropertiesFromKey(key), custom)) + "_" +
                                 ShaderPool::getShaderLangStr(plan->backend) + ".sdat";
        if (plan->manifest.files.count(file)) plan->files[file] = key;
    }
    if (plan->files.empty()) {
        error = "the last Android build does not have " + shader + ": use it in a scene of the build, save, then " + plan->buildCall();
        return nullptr;
    }

    // ---- what the build was made from

    for (const SceneProject& scene : project->getScenes()) {
        if (!scene.inBuild) continue;
        if (scene.scene && project->hasSceneUnsavedChanges(scene.id)) {
            error = "the scene " + scene.name + " has changes the build does not have: save it, then " + plan->buildCall();
            return nullptr;
        }
        plan->roots.push_back(scene.filepath.is_absolute() ? scene.filepath : plan->projectDir / scene.filepath);
    }
    plan->roots.push_back(plan->projectDir / "project.yaml");
    plan->roots.push_back(project->getAssetsPath());
    plan->roots.push_back(project->getLuaPath());
    ShaderVersion now;
    if (!ShaderVersions::current(project, shader, type, now, error)) return nullptr;
    for (const auto& [path, content] : now.files) {
        const fs::path file = ShaderVersions::fileOf(project, shader, path);
        plan->own.insert(file);
        for (const std::string& name : {path, FileUtils::pathToGenericUtf8(file.lexically_relative(plan->projectDir.lexically_normal()))})
            if (plan->manifest.files.count("assets/" + name)) plan->sources["assets/" + name] = path;
    }
    return plan;
}

// ---------------------------------------------------------------- a real phone

namespace {

    class AndroidPhone : public ComparePhone {
    public:
        AndroidPhone(const DeviceComparePlan& plan, const ShaderVersion& before, const ShaderVersion& after, const std::atomic<bool>& cancelled)
            : plan(plan), before(before), after(after), cancelled(cancelled), scratch(plan.internalDir / "export" / "player-android" / "device-compare") {}

        ~AndroidPhone() override {
            std::error_code ec;
            fs::remove_all(scratch, ec);
        }

        // The device, and that it runs this build and nothing newer or older
        bool prepare(DeviceCompareReport& report) {
            std::string& error = report.error;
            const std::vector<platform::RunDevice> devices = platform::devicesOf(BuildPlatform::Android, plan.minSdk);
            const platform::RunDevice* picked = platform::pickDevice(devices, BuildPlatform::Android, plan.device, error);
            if (!picked) return false;
            device = *picked;
            report.id = device.id;
            report.name = device.name;
            const platform::DeviceRecords records = platform::DeviceRecords::load(plan.internalDir);
            const platform::DeviceRecord* record = records.find(device.id);
            if (!record || !record->development || !record->debuggable || record->playerId != plan.manifest.playerId) {
                error = device.name + " does not have the project's last Development Build: " + plan.buildCall();
                return false;
            }
            if (!sameFiles(record->content, plan.manifest.files)) {
                error = device.name + " runs other content than the last build: run_build {\"device\": \"" + device.id + "\"} brings it, then compare again";
                return false;
            }
            std::error_code ec;
            const std::string newer = newerThanBuild(plan.roots, fs::last_write_time(plan.contentDir / kManifestName, ec), [this](const fs::path& path) {
                return plan.own.count(path.lexically_normal()) > 0;
            });
            if (!newer.empty()) {
                error = "the build is older than " + newer + ", so the phone would show another game than the project: " + plan.buildCall();
                return false;
            }
            original = *record;
            safewrite::EditorInternal own(scratch);
            fs::remove_all(scratch, ec);
            for (Version version : {Version::Before, Version::After, Version::Hidden})
                if (!makeContent(version, error)) return false;
            return true;
        }

        bool run(Version version, bool timed, Run& out, std::string& error) override {
            std::string text;
            if (!readPhoneFile(plan.contentDir / kManifestName, text) || text != plan.manifestText) {
                error = "the project was built while it was compared: compare again";
                return false;
            }
            auto watch = std::make_shared<Watch>();
            watch->basename = plan.basename;
            watch->timed = timed;
            platform::DeployRequest request;
            request.internalDir = plan.internalDir;
            request.run = runRequest();
            request.run.patch = true;
            request.run.overlayDir = folderOf(version);
            request.run.onLine = [watch](const std::string& line) { watch->read(line); };
            const std::string files = "/data/data/" + original.package + "/files/";
            request.run.playerArgs = {"--input-script", kReplayPath, "--screenshot", files + kPictureOnPhone, "--screenshot-frame",
                                      std::to_string(plan.frames + kFramesAfterCapture)};
            if (timed)
                request.run.playerArgs.insert(request.run.playerArgs.end(), {"--profile-capture", files + kCaptureOnPhone, "--profile-frames", std::to_string(plan.frames)});
            if (!plan.scene.empty()) request.run.playerArgs.insert(request.run.playerArgs.end(), {"--scene", plan.scene});
            touched = true;
            const platform::DeployResult deployed = platform::DeviceRuns::get().deploy(request);
            if (!deployed.ok) {
                error = deployed.error;
                return false;
            }

            // the replay at 5 frames a second is a run nobody compares
            const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(90 + plan.frames / 5);
            std::optional<platform::DeviceRunState> state;
            while (true) {
                state = platform::DeviceRuns::get().state(device.id);
                if (watch->over() || !state || !state->running || state->secondsAway >= kSecondsAway || cancelled || std::chrono::steady_clock::now() > until) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            const bool ended = !state || !state->running, away = state && state->secondsAway >= kSecondsAway;
            platform::DeviceRuns::get().stop(device.id);
            if (cancelled) {
                error = "cancelled";
                return false;
            }
            std::lock_guard<std::mutex> lock(watch->mutex);
            if (state) {
                out.gpu = state->gpu.name();
                out.tier = state->gpu.tier();
            }
            out.hot = watch->hot;
            out.failure = watch->shaderProblem;
            if (out.failure.empty() && state && state->crashed) out.failure = "the game crashed: " + (state->fatalLines.empty() ? std::string("no reason in its log") : state->fatalLines.front());
            if (!out.failure.empty()) return true;
            if (!watch->failed.empty()) {
                error = "the run on " + device.name + " failed: " + watch->failed;
                return false;
            }
            if (!watch->picture || (timed && !watch->captured)) {
                if (away) error = device.name + " was disconnected";
                else if (ended) error = "the game was stopped on " + device.name + " before its replay ended";
                else if ((state->ready && !watch->replay) || watch->withoutFrames()) error = "the player on " + device.name + (watch->replay ? " did not record its frames" : " did not take the replay") + ": its Android player runtime is older than this editor. Update it, then " + plan.buildCall();
                else error = "the replay did not end on " + device.name + " in time" + std::string(state->ready ? "" : ": the game never got ready");
                return false;
            }
            const fs::path local = scratch / "fetched";
            const auto fetch = [&](const char* name, std::string& bytes) {
                return platform::DeviceRuns::get().fetch(device.id, original.package, name, local, error) && readPhoneFile(local, bytes);
            };
            std::string png;
            if (!fetch(kPictureOnPhone, png) || (timed && !fetch(kCaptureOnPhone, out.capture))) {
                if (error.empty()) error = "the run's files could not be read from " + device.name;
                return false;
            }
            int width = 0, height = 0, channels = 0;
            unsigned char* pixels = stbi_load_from_memory(reinterpret_cast<const unsigned char*>(png.data()), static_cast<int>(png.size()), &width, &height, &channels, 4);
            if (!pixels) {
                error = "the picture of " + device.name + " is no PNG";
                return false;
            }
            out.picture.width = width;
            out.picture.height = height;
            out.picture.rgba.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
            for (size_t i = 0; i < out.picture.rgba.size(); i++) out.picture.rgba[i] = static_cast<float>(pixels[i]) / 255.0f;
            stbi_image_free(pixels);
            return true;
        }

        bool putBack(std::string& error) override {
            if (!touched) return true;
            // somebody built and ran the game there meanwhile: what it has is theirs
            const platform::DeviceRecords records = platform::DeviceRecords::load(plan.internalDir);
            const platform::DeviceRecord* now = records.find(device.id);
            const bool ours = now && (sameFiles(now->content, original.content) || std::any_of(contents.begin(), contents.end(), [now](const auto& version) {
                                          return sameFiles(now->content, version.second);
                                      }));
            if (!ours) return true;
            const std::unique_ptr<platform::DeviceRunner> runner = platform::makeRunner(device);
            std::string why, files;
            std::vector<std::string> changed = {kReplayInContent};
            for (const auto& [name, key] : plan.files) changed.push_back(name);
            for (const auto& [name, path] : plan.sources) changed.push_back(name);
            const bool restored = platform::DeviceRuns::get().putBack(runRequest(), plan.internalDir, original, changed, why);
            const bool cleaned = runner->discard(original.package, {kCaptureOnPhone, kPictureOnPhone, player::LAUNCH_ARGS_FILE}, files);
            if (restored && cleaned) return true;
            if (!restored)
                error = device.name + " still has a version of " + plan.shader + " from this comparison (" + why + "). Connect it, then run_build {\"device\": \"" + device.id +
                        "\"} gives it the build's own again.";
            else
                error = "The comparison's capture and picture are still in the game's files on " + device.name + " (" + files + "): they do nothing, and uninstalling the game removes them.";
            return false;
        }

    private:
        // What a run's log said, read on the log's own thread
        struct Watch {
            std::mutex mutex;
            std::string basename;
            bool timed = false;
            bool replay = false, capturing = false, captured = false, picture = false, hot = false;
            std::string shaderProblem, failed;

            void read(const std::string& line) {
                std::lock_guard<std::mutex> lock(mutex);
                const auto has = [&line](const char* text) { return line.find(text) != std::string::npos; };
                if (shaderProblem.empty()) shaderProblem = shadercost::shaderProblem(line, basename);
                if (has("[input] begin ")) replay = true;
                else if (has("Profiler capture started: ")) capturing = true;
                else if (has("Profiler capture written: ")) captured = true;
                else if (has("Screenshot: ") && has(kPictureOnPhone)) picture = true;
                else if (has("Thermal response: ") && !has("apply again")) hot = true;
                else if (failed.empty() && (has("[input] failed ") || has("Profiler capture not written") || has("Launch arguments ignored: ") ||
                                            (has("Screenshot ") && has(kPictureOnPhone) && (has(" failed: ") || has(" not taken: ")))))
                    failed = line;
            }
            // the picture comes after the timed frames: a capture that has not begun by then never will (its mutex held)
            bool withoutFrames() const { return timed && picture && !capturing && !captured; }
            bool over() {
                std::lock_guard<std::mutex> lock(mutex);
                return !shaderProblem.empty() || !failed.empty() || (picture && (captured || !timed)) || withoutFrames();
            }
        };

        static bool sameFiles(const std::map<std::string, player::ManifestFile>& a, const std::map<std::string, player::ManifestFile>& b) {
            return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const auto& x, const auto& y) {
                       return x.first == y.first && x.second.sha256 == y.second.sha256 && x.second.size == y.second.size;
                   });
        }

        fs::path folderOf(Version version) const { return scratch / versionName(version); }

        platform::DeviceRunRequest runRequest() const {
            platform::DeviceRunRequest run;
            run.device = device;
            run.contentDir = plan.contentDir;
            run.appId = original.package;
            run.development = true;
            run.headless = true;
            return run;
        }

        // The files of one version that take the place of the build's, and the manifest of both
        bool makeContent(Version version, std::string& error) {
            const fs::path folder = folderOf(version);
            std::map<std::string, player::ManifestFile> own;
            const auto put = [&](const std::string& name, std::string_view bytes) {
                const fs::path path = folder / FileUtils::pathFromUtf8(name);
                const io::WriteResult written = io::writeFileAtomic(path, bytes);
                if (!written.ok()) error = "cannot write " + FileUtils::pathToGenericUtf8(path) + ": " + written.message;
                own[name] = {sha256Hex(bytes), bytes.size()};
                return written.ok();
            };
            const ShaderVersion& written = version == Version::After ? after : before;
            const std::shared_ptr<ShaderSourceOverride> sources = ShaderVersions::as(written, plan.shader);
            if (version == Version::Hidden)
                sources->filter = [](ShaderStageType, std::vector<uint32_t>& spirv, std::string& why) {
                    if (drawNothing(spirv)) return true;
                    why = "it could not be hidden";
                    return false;
                };
            for (const auto& [name, key] : plan.files) {
                try {
                    ShaderBuilder builder;
                    const ShaderData data = builder.buildShaderFrom(key, plan.backend, sources);
                    std::vector<unsigned char> bytes;
                    if (!ShaderDataSerializer::writeToBytes(bytes, ShaderPool::getStorageKey(key), data, &error) ||
                        !put(name, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size())))
                        return false;
                } catch (const std::exception& e) {
                    error = std::string("the version ") + versionName(version) + " does not compile for the phone: " + e.what();
                    return false;
                }
            }
            for (const auto& [name, path] : plan.sources)
                if (const auto source = written.files.find(path); source != written.files.end() && !put(name, source->second)) return false;
            if (!put(kReplayInContent, plan.replay)) return false;
            player::ContentManifest manifest = plan.manifest;
            for (const auto& [name, file] : own) manifest.files[name] = file;
            contents[version] = manifest.files;
            const std::string text = manifest.toJson().dump(2) + "\n";
            const io::WriteResult saved = io::writeFileAtomic(folder / kManifestName, text);
            if (!saved.ok()) error = "cannot write the comparison's content: " + saved.message;
            return saved.ok();
        }

        const DeviceComparePlan& plan;
        const ShaderVersion& before;
        const ShaderVersion& after;
        const std::atomic<bool>& cancelled;
        const fs::path scratch;
        platform::RunDevice device;
        platform::DeviceRecord original;                                          // what the phone ran
        std::map<Version, std::map<std::string, player::ManifestFile>> contents;
        bool touched = false;
    };

}

std::shared_ptr<DeviceComparison> DeviceComparison::start(std::shared_ptr<const DeviceComparePlan> plan, const ShaderVersion& before, const ShaderVersion& after,
                                                          ImageTolerance tolerance) {
    const std::shared_ptr<DeviceComparison> comparison(new DeviceComparison());
    DeviceComparison* self = comparison.get();   // its destructor waits for the thread
    comparison->thread = jasperengine::thread::spawnNamed("je-shader-phone", [self, plan, before, after, tolerance]() {
        const DeviceStep step = [self](const std::string& text, float progress) {
            {
                std::lock_guard<std::mutex> lock(self->mutex);
                self->stepText = text;
            }
            self->fraction.store(progress);
            return !self->cancelled.load();
        };
        DeviceCompareReport& report = self->result;
        report.name = plan->device;
        report.input = plan->input;
        report.frames = plan->frames;
        step("Building both versions for the phone", 0.0f);
        {
            AndroidPhone phone(*plan, before, after, self->cancelled);
            if (phone.prepare(report)) compareOnPhone(phone, plan->type, tolerance, plan->cores, step, report);
        }
        if (self->cancelled.load() && !report.error.empty()) report.cancelled = true;
        self->fraction.store(1.0f);
        self->finished.store(true);
    });
    return comparison;
}

DeviceComparison::~DeviceComparison() {
    cancel();
    if (thread.joinable()) thread.join();
}

std::string DeviceComparison::step() const {
    std::lock_guard<std::mutex> lock(mutex);
    return stepText;
}

}
