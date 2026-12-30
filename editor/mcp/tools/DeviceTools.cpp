// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Device tier tools (spec S56 R9, docs/mcp/guide/device.md): what the device is and gets (the
// GPU, the detected tier and its reason, the thermal and memory state, the overrides in effect,
// the upload queue), and the Game view's device simulation for Play testing. The tier table
// itself goes through get/set_project_settings (quality.device_tiers.<group>.<tier>, undoable).

#include "McpTools.h"

#include "mcp/McpCall.h"
#include "mcp/McpContext.h"
#include "mcp/McpRegistry.h"
#include "mcp/McpSchema.h"

#include "Engine.h"
#include "Platform.h"
#include "Project.h"
#include "device/Device.h"
#include "device/DeviceDifferences.h"
#include "device/GpuQuirks.h"
#include "device/QualityResolver.h"
#include "render/SystemRender.h"
#include "window/DevicePreviewWindow.h"
#include "window/DeviceProfiles.h"
#include "window/GameWindow.h"

#include <cmath>
#include <string>

namespace jasperengine::editor::mcp {

namespace {

using namespace schema;

Json deviceCellJson(DeviceOverride field, float value){
    const DeviceOverrideInfo& info = DeviceOverrides::info(field);
    if (info.kind == DeviceOverrideInfo::Kind::Off)
        return false;
    if (info.integer)
        return (int)std::lround(value);
    return value;
}

Json deviceSimulationJson(const GameViewSettings& settings){
    return Json{
        {"tier", settings.deviceTier >= 0 ? Json(DeviceNames::tier((DeviceTier)settings.deviceTier)) : Json("auto")},
        {"platform", settings.devicePlatform >= 0 ? Json(DeviceNames::platform((jasperengine::Platform)settings.devicePlatform)) : Json("auto")},
        {"thermal_state", settings.deviceThermal >= 0 ? Json(DeviceNames::thermal((ThermalState)settings.deviceThermal)) : Json("device")},
        {"frame_rate", settings.deviceFrameRate},
        {"graphics", settings.deviceBasicGraphics ? "basic" : "device"},
    };
}

// the device's state now, and a one-line summary of it
Json deviceInfoJson(McpContext& ctx, std::string& summary){
    const DeviceDetection& detection = Device::getDetection();
    const DeviceSimulation& simulation = Device::getSimulation();
    const bool applied = Device::isTierApplied();
    // the Game view's Tier on Auto: the project's Forced Tier of the platform, else the simulated phone's
    GameWindow* game = ctx.gameWindow();
    const bool automatic = game && game->getSettings().deviceTier < 0;
    const char* source = !applied ? "none" : simulation.tier ? (!automatic ? "simulated"
                         : QualityResolver::getSettings().forcedTier[(size_t)QualityResolver::getPlatformGroup()] ? "forced" : "simulated_phone")
                         : Device::isTierSet() ? "set" : "detected";
    const DevicePlatformGroup group = QualityResolver::getPlatformGroup();

    Json overrides = Json::array();
    for (const AppliedDeviceOverride& item : QualityResolver::getAppliedOverrides()){
        const DeviceOverrideInfo& info = DeviceOverrides::info(item.field);
        Json entry = {{"setting", info.key}, {"source", item.source}};
        // a thermal step scales the render scale, a memory warning adds mips to the drop
        if (item.source == "thermal" && item.field == DeviceOverride::RenderScale)
            entry["factor"] = item.value;
        else if (item.source == "memory")
            entry["extra_mips"] = (int)item.value;
        else
            entry["value"] = deviceCellJson(item.field, item.value);
        overrides.push_back(entry);
    }

    const DeviceSpecs& specs = detection.profile;
    Json info = {
        {"gpu", specs.gpuName},
        {"backend", specs.backend},
        {"vendor", detection.vendor},
        {"memory_mb", specs.memoryMB},
        {"cores", specs.cores},
        {"detected_tier", detection.detected ? Json(DeviceNames::tier(detection.tier)) : Json(nullptr)},
        {"rule", detection.kind},
        {"reason", detection.reason},
        {"tier", DeviceNames::tier(Device::getTier())},
        {"tier_applied", applied},
        {"tier_source", source},
        {"platform", DeviceNames::group(group)},
        {"quality_platform", DeviceNames::platform(Device::getQualityPlatform())},
        {"thermal_state", DeviceNames::thermal(Device::getThermalState())},
        {"thermal_response", DeviceNames::thermal(QualityResolver::getThermalResponse())},
        {"thermal_response_enabled", (bool)QualityResolver::getSettings().thermalResponse[(size_t)group]},
        {"recovery_seconds", QualityResolver::getRecoverySeconds()},
        {"low_memory_warnings", Device::getLowMemoryCount()},
        {"texture_mip_drop", QualityResolver::getMemoryDrop()},
        {"applied_overrides", overrides},
        {"lod_bias", QualityResolver::lodBias()},
        {"shadow_lod_bias", QualityResolver::shadowLodBias()},
        {"upload_budget_mb", (double)SystemRender::getUploadBudget() / (1024.0 * 1024.0)},
        {"deferred_uploads", SystemRender::getDeferredUploadCount()},
        {"playing", ctx.project() && ctx.project()->isAnyScenePlaying()},
    };
    // the driver and the GPU quirks it runs with (R23): how frames are made, never what they show
    info["driver"] = SystemRender::getDriverVersion();
    Json quirks = Json::array();
    for (GpuQuirk quirk : GpuQuirks::known()){
        const GpuQuirkState& state = GpuQuirks::state(quirk);
        if (state.active)
            quirks.push_back({{"name", GpuQuirks::name(quirk)}, {"reason", state.reason}, {"source", state.source}});
    }
    info["quirks"] = quirks;
    info["quirks_forced_off"] = GpuQuirks::forcedOffNames();
    if (game)
        info["simulation"] = deviceSimulationJson(game->getSettings());
    if (game && ctx.project()){
        const DeviceTarget target = DevicePreviewWindow::targetOf(*game);
        if (!target.isThisComputer()){
            Json rows = Json::array();
            for (const DeviceDifference& row : compareDevice(*ctx.project(), target)){
                if (!row.isDifferent()) continue;
                rows.push_back({{"id", row.id}, {"kind", deviceDifferenceKindName(row.kind)}, {"here", row.here}, {"there", row.there}});
                if (!row.setting.empty()) rows.back()["setting"] = row.setting;
                if (!row.notInPlay.empty()) rows.back()["not_in_play"] = row.notInPlay;
            }
            info["differences"] = std::move(rows);
        }
    }
    // what an agent testing a tier does next, where it is not obvious
    if (!applied && !info["playing"].get<bool>())
        info["next"] = "set_device_simulation {tier}, then play: the editor applies a tier only in Play";
    else if (Device::getThermalState() >= ThermalState::Serious && !QualityResolver::getSettings().thermalResponse[(size_t)group])
        info["next"] = std::string("the thermal response is off on ") + DeviceNames::group(group) +
                       ", so heat changes nothing: set_project_settings quality.thermal_response." + DeviceNames::group(group);
    else if (applied && QualityResolver::getSettings().sameQualityCuts(DeviceSettings()))
        info["next"] = "this project's tiers change nothing: set_project_settings quality.device_preset \"recommended\", or cells of "
                       "quality.device_tiers." + std::string(DeviceNames::group(group)) + "." + DeviceNames::tier(Device::getTier());

    summary = (specs.gpuName.empty() ? std::string("No GPU name") : specs.gpuName) + ": tier " + DeviceNames::tierLabel(Device::getTier()) +
              (applied ? std::string(" (") + source + ", " + std::to_string(overrides.size()) + " override(s) in effect)"
                       : std::string(" detected, none applied (the editor applies a simulated or set tier only)")) +
              "; thermal " + DeviceNames::thermalLabel(Device::getThermalState()) + "; " + DeviceNames::groupLabel(group) + " table";
    return info;
}

void getDeviceInfoTool(const CallPtr& call){
    const Json& args = call->args();
    if (args.contains("test")){
        const Json& test = args["test"];
        if (!test.is_object()){
            call->fail("test must be an object: {gpu, platform, memory_mb, cores}.");
            return;
        }
        for (const auto& [key, value] : test.items()){
            const bool number = key == "memory_mb" || key == "cores";
            if (!number && key != "gpu" && key != "platform"){
                call->fail("test." + key + " is unknown: use gpu, platform, memory_mb and cores.");
                return;
            }
            if (number ? !value.is_number_integer() || value.get<long long>() < 0 || value.get<long long>() > DeviceRules::MAX_MEMORY_MB : !value.is_string()){
                call->fail("test." + key + (number ? " must be a whole number from 0 to " + std::to_string(DeviceRules::MAX_MEMORY_MB) + "." : " must be a string."));
                return;
            }
        }
        DeviceRulePlatform platform = DeviceRulePlatform::Android;
        if (!DeviceRules::platformFromName(test.value("platform", "android"), platform) || platform == DeviceRulePlatform::Any){
            call->fail("test.platform must be android, apple, pc or web.");
            return;
        }
        const DeviceSpecs specs = Device::specsOf(test.value("gpu", ""), platform, test.value("memory_mb", 0), test.value("cores", 0));
        const DeviceDetectionSettings settings = call->ctx().project() ? projectDeviceDetection(*call->ctx().project())
                                                                       : DeviceDetectionSettings();
        const DeviceDetection detection = Device::detectTier(specs, GpuTierDatabase::builtIn(), settings);
        Json rules = Json::array();
        for (size_t i = 0; i < settings.rules.size(); i++){
            std::string error;
            if (!settings.rules[i].validate(error))
                rules.push_back({{"rule", (int)i + 1}, {"skipped", error}});
            else if (const int by = settings.shadowedBy(i); by >= 0)
                rules.push_back({{"rule", (int)i + 1}, {"never_used", "rule " + std::to_string(by + 1) + " takes every device of it"}});
        }
        Json out = {{"detected_tier", DeviceNames::tier(detection.tier)}, {"rule", detection.kind}, {"reason", detection.reason}};
        if (!rules.empty())
            out["rule_problems"] = rules;
        if (settings.rules.empty())
            out["next"] = "the project has no rules: set_project_settings quality.device_detection.rules";
        call->ok(detection.reason + ".", out);
        return;
    }
    std::string summary;
    const Json info = deviceInfoJson(call->ctx(), summary);
    call->ok(summary + ".", info);
}

void setDeviceSimulationTool(const CallPtr& call){
    const Json& args = call->args();
    McpContext& ctx = call->ctx();
    GameWindow* game = ctx.gameWindow();
    if (!game){
        call->fail("No Game view: device simulation needs the editor's Game view.");
        return;
    }
    GameViewSettings settings = game->getSettings();
    if (args.contains("tier")){
        const std::string name = args.value("tier", "auto");
        DeviceTier tier;
        if (name == "auto") settings.deviceTier = -1;
        else if (DeviceNames::tierFromName(name.c_str(), tier)) settings.deviceTier = (int)tier;
        else { call->fail("tier must be auto, low, medium, high or ultra."); return; }
    }
    if (args.contains("platform")){
        const std::string name = args.value("platform", "auto");
        const DeviceProfile* device = Platform::getSimulation().device;
        jasperengine::Platform platform;
        if (name == "auto") settings.devicePlatform = -1;
        else if (name == "desktop") settings.devicePlatform = (int)Engine::getPlatform();
        else if (name == "mobile") settings.devicePlatform = (int)(device ? profilePlatform(*device) : jasperengine::Platform::Android);
        else if (DeviceNames::platformFromName(name.c_str(), platform)) settings.devicePlatform = (int)platform;
        else { call->fail("platform must be auto, windows, macos, linux, android, ios, web, desktop (this computer) or mobile (the simulated phone's, else android)."); return; }
    }
    if (args.contains("thermal_state")){
        const std::string name = args.value("thermal_state", "device");
        ThermalState state;
        if (name == "device") settings.deviceThermal = -1;
        else if (DeviceNames::thermalFromName(name.c_str(), state)) settings.deviceThermal = (int)state;
        else { call->fail("thermal_state must be device, nominal, fair, serious or critical."); return; }
    }
    if (args.contains("frame_rate")){
        const Json& rate = args["frame_rate"];
        if (!rate.is_number_integer() || rate.get<long long>() < 0 || rate.get<long long>() > 1000){ call->fail("frame_rate must be 0 (auto: the platform's) to 1000."); return; }
        settings.deviceFrameRate = rate.get<int>();
    }
    if (args.contains("graphics")){
        const std::string name = args.value("graphics", "device");
        if (name != "device" && name != "basic"){ call->fail("graphics must be device or basic (no optional GPU features, as on the web or an old phone)."); return; }
        settings.deviceBasicGraphics = name == "basic";
    }
    game->applySettings(settings);

    const bool playing = ctx.project() && ctx.project()->isAnyScenePlaying();
    if (!playing){
        call->ok("Device simulation set; it applies when Play starts.", Json{{"simulation", deviceSimulationJson(game->getSettings())},
                 {"playing", false}, {"next", "play {action: \"start\"}, then get_device_info or screenshot"}});
        return;
    }
    // at once, then the frames that apply it (the thermal step, the resolved settings)
    ctx.project()->applyDeviceSimulation(game->getDeviceSimulation());
    call->afterFrames(2, [call](){
        std::string summary;
        const Json info = deviceInfoJson(call->ctx(), summary);
        call->ok("Device simulation applied. " + summary + ".", info);
    });
}

}

void registerDeviceTools(McpRegistry& registry){
    {
        ToolDef tool;
        tool.name = "get_device_info";
        tool.title = "Get Device Info";
        tool.description =
            "GPU, quirks, thermal, memory, Device Tier and why; with a platform or tier simulated, what differs in the game and its "
            "settings. Tier table: quality.device_tiers.* in set_project_settings. jasper://docs/device";
        tool.inputSchema = object({
            {"test", anyObject("Another device: {gpu, platform, memory_mb, cores}")},
        });
        tool.annotations.readOnly = true;
        tool.annotations.idempotent = true;
        tool.activity = ToolActivity::Read;
        tool.allowedWhilePlaying = true;
        tool.handler = getDeviceInfoTool;
        registry.addTool(std::move(tool));
    }
    {
        ToolDef tool;
        tool.name = "set_device_simulation";
        tool.title = "Set Device Simulation";
        tool.description =
            "The device Play imitates (Game view toolbar, not undoable): the platform whose quality defaults and tier table apply "
            "(auto: the simulated phone's), the tier (auto: the Forced Tier, else the phone's).";
        tool.inputSchema = object({
            {"tier", stringEnum("", {"auto", "low", "medium", "high", "ultra"})},
            {"platform", stringEnum("", {"auto", "windows", "macos", "linux", "android", "ios", "web", "desktop", "mobile"})},
            {"thermal_state", stringEnum("", {"device", "nominal", "fair", "serious", "critical"})},
            {"frame_rate", integer("cap; 0: the platform's")},
            {"graphics", stringEnum("basic: no optional GPU features", {"device", "basic"})},
        });
        tool.annotations.idempotent = true;
        tool.activity = ToolActivity::Control;
        tool.allowedWhilePlaying = true;
        tool.handler = setDeviceSimulationTool;
        registry.addTool(std::move(tool));
    }
}

}
