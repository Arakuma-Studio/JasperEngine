// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "Device.h"

#include "Engine.h"
#include "Log.h"
#include "System.h"
#include "device/QualityResolver.h"
#include "diag/Journal.h"
#include "render/SystemRender.h"

#include <atomic>

using namespace jasperengine;

FunctionSubscribe<void(int)> Device::onThermalStateChanged;
FunctionSubscribe<void()> Device::onLowMemory;

namespace {

    struct DeviceRunState {
        DeviceDetection detection;
        // the project's rules and thresholds it was detected with
        DeviceDetectionSettings detectionSettings;
        bool configured = false;
        std::optional<DeviceTier> setTier;
        DeviceSimulation simulation;
        ThermalState thermal = ThermalState::Nominal;
        ThermalState response = ThermalState::Nominal;
        int lowMemoryCount = 0;
    };

    DeviceRunState& deviceRunState(){
        static DeviceRunState* s = new DeviceRunState();
        return *s;
    }

    // written by the platform layers on their threads, read once a frame
    std::atomic<int> devicePlatformThermal{(int)ThermalState::Nominal};
    std::atomic<int> devicePendingLowMemory{0};

    const char* deviceDatabasePlatform(Platform platform){
        switch (platform){
            case Platform::Android: return "android";
            case Platform::iOS:
            case Platform::MacOS: return "apple";
            case Platform::Web: return "web";
            default: return "pc";
        }
    }

    const char* devicePlatformLabel(Platform platform){
        switch (platform){
            case Platform::Android: return "Android";
            case Platform::iOS: return "iOS";
            case Platform::MacOS: return "macOS";
            case Platform::Web: return "the web";
            case Platform::Linux: return "Linux";
            case Platform::Windows: return "Windows";
        }
        return "desktop";
    }

    // R2: a GPU neither the project nor the database knows
    DeviceTier deviceHeuristicTier(const DeviceSpecs& profile, const DeviceTierThresholds& at, std::string& why){
        const Platform platform = (Platform)profile.platform;
        const int mb = profile.memoryMB;
        why = std::string(devicePlatformLabel(platform)) + " with " + (mb > 0 ? std::to_string(mb) + " MB" : std::string("unknown memory")) +
              " and " + std::to_string(profile.cores) + " cores";
        switch (platform){
            case Platform::Android:
            case Platform::iOS:
                if (mb <= 0) return at.mobileUnknown;
                if (mb < at.mobileLowMB) return DeviceTier::Low;
                if (mb < at.mobileMediumMB) return DeviceTier::Medium;
                return DeviceTier::High;
            case Platform::Web:
                // navigator.deviceMemory (rounded, at most 8 GB; absent in Firefox and Safari)
                return (mb > 0 && mb < at.webLowMB) ? DeviceTier::Low : DeviceTier::Medium;
            default:
                return (profile.cores > 0 && profile.cores <= at.desktopMediumCores) ? DeviceTier::Medium : DeviceTier::High;
        }
    }

    void logThermalResponse(ThermalState response){
        switch (response){
            case ThermalState::Nominal:
            case ThermalState::Fair:
                Log::print("Thermal response: %s, the device tier's settings apply again", DeviceNames::thermalLabel(response));
                break;
            case ThermalState::Serious:
            case ThermalState::Critical: {
                const DeviceSettings& settings = QualityResolver::getSettings();
                const DeviceThermalStep& step = response == ThermalState::Critical ? settings.thermalCritical : settings.thermalSerious;
                std::string what;
                if (step.renderScale > 0)
                    what += ", render scale " + std::to_string(step.renderScale) + "%";
                if (step.maxFrameRate > 0)
                    what += ", at most " + std::to_string(step.maxFrameRate) + " fps";
                if (step.lowerTier)
                    what += ", the tier below's shadows and post-processing";
                Log::warn("Thermal response: %s%s", DeviceNames::thermalLabel(response), what.empty() ? ", nothing changes" : what.c_str());
                break;
            }
        }
    }

}

// ---------------------------------------------------------------- detection

DeviceSpecs Device::specsOf(const std::string& gpuName, DeviceRulePlatform platform, int memoryMB, int cores){
    DeviceSpecs specs;
    specs.gpuName = gpuName;
    switch (platform){
        case DeviceRulePlatform::Android: specs.platform = (int)Platform::Android; break;
        case DeviceRulePlatform::Apple: specs.platform = (int)Platform::iOS; break;
        case DeviceRulePlatform::Web: specs.platform = (int)Platform::Web; break;
        default: specs.platform = (int)Platform::Windows; break;
    }
    specs.memoryMB = memoryMB;
    specs.cores = cores;
    return specs;
}

const char* Device::databasePlatform(int platform){
    return deviceDatabasePlatform((Platform)platform);
}

DeviceDetection Device::detectTier(const DeviceSpecs& profile, const GpuTierDatabase& database, const DeviceDetectionSettings& settings){
    DeviceDetection detection;
    detection.detected = true;
    detection.profile = profile;

    GpuQuery query;
    query.renderer = profile.gpuName;
    query.platform = deviceDatabasePlatform((Platform)profile.platform);
    const GpuMatch match = database.match(query);
    detection.vendor = match.vendor;
    const std::string gpu = profile.gpuName.empty() ? std::string("No GPU name") : profile.gpuName;
    const int own = settings.find(profile, query.platform, match.vendor);
    if (own >= 0){
        const DeviceTierRule& rule = settings.rules[(size_t)own];
        detection.tier = rule.tier;
        detection.kind = "project";
        detection.rule = rule.describe();
        detection.reason = gpu + ", project rule " + std::to_string(own + 1) + " (" + detection.rule + "), tier " + DeviceNames::tierLabel(rule.tier);
    }else if (match.matched){
        detection.tier = match.tier;
        detection.kind = match.kind;
        detection.rule = match.rule;
        detection.reason = gpu + ", rule " + match.kind + " (" + match.rule + "), tier " + DeviceNames::tierLabel(match.tier);
    }else{
        std::string why;
        detection.tier = deviceHeuristicTier(profile, settings.thresholds, why);
        detection.kind = "heuristic";
        detection.rule = why;
        detection.reason = gpu + ", unknown GPU" + (match.vendor.empty() ? std::string() : " (" + match.vendor + ")") +
                           ", heuristic: " + why + ", tier " + DeviceNames::tierLabel(detection.tier);
    }
    return detection;
}

void Device::detect(){
    DeviceSpecs profile;
    profile.platform = (int)Engine::getPlatform();
    profile.backend = SystemRender::getBackendName();
    if (System::hasInstance()){
        System& system = System::instance();
        // the web's unmasked WebGL renderer (GL_RENDERER is the browser's generic one)
        profile.gpuName = system.getGpuRendererName();
        profile.memoryMB = system.getSystemMemorySize();
        profile.cores = system.getProcessorCount();
    }
    if (profile.gpuName.empty())
        profile.gpuName = SystemRender::getDeviceName();
    setDetection(detectTier(profile, GpuTierDatabase::builtIn(), deviceRunState().detectionSettings));
    const DeviceRunState& s = deviceRunState();
    const std::string forced = isTierForced() ? std::string("; not applied, the project forces ") + DeviceNames::tierLabel(getTier()) : std::string();
    Log::print("Device tier: %s (%s)%s", s.detection.reason.c_str(), profile.backend.c_str(),
               s.configured ? forced.c_str() : "; not applied (the editor applies a simulated or set tier only)");
}

void Device::setDetection(const DeviceDetection& detection){
    deviceRunState().detection = detection;
    applyTier();
}

const DeviceDetection& Device::getDetection(){
    return deviceRunState().detection;
}

void Device::applyDetectionSettings(const DeviceDetectionSettings& settings){
    DeviceRunState& s = deviceRunState();
    if (settings == s.detectionSettings)
        return;
    s.detectionSettings = settings;
    std::string error;
    for (size_t i = 0; i < settings.rules.size(); i++)
        if (!settings.rules[i].validate(error))
            Log::error("Device Detection: rule %d is skipped: %s", (int)i + 1, error.c_str());
    if (!s.detection.detected)
        return;
    const std::string before = s.detection.reason;
    setDetection(detectTier(s.detection.profile, GpuTierDatabase::builtIn(), settings));
    if (s.detection.reason != before)
        Log::print("Device tier: %s (Project Settings > Quality > Device Detection)", s.detection.reason.c_str());
}

void Device::configure(const DeviceSettings& settings){
    deviceRunState().configured = true;
    applyDetectionSettings(settings.detection);
    QualityResolver::setSettings(settings);
    applyTier();
    if (isTierForced())
        Log::print("Device tier: %s (forced by Project Settings > Quality > Forced Tier)", DeviceNames::tierLabel(getTier()));
}

void Device::configure(const char* settingsJson){
    DeviceSettings settings;
    std::string error;
    if (settingsJson && !DeviceSettings::fromJson(settingsJson, settings, error)){
        Log::error("Device settings: %s; the defaults apply", error.c_str());
        settings = DeviceSettings();
    }
    configure(settings);
}

bool Device::isConfigured(){
    return deviceRunState().configured;
}

void Device::setProjectSettings(const DeviceSettings& settings){
    applyDetectionSettings(settings.detection);
    QualityResolver::setSettings(settings);
}

// ---------------------------------------------------------------- the tier

std::optional<DeviceTier> Device::pickTier(std::optional<DeviceTier> simulated, std::optional<DeviceTier> set, bool configured,
                                          std::optional<DeviceTier> forced, const DeviceDetection& detection){
    if (simulated)
        return simulated;
    if (set)
        return set;
    if (!configured)
        return std::nullopt;
    if (forced)
        return forced;
    if (detection.detected)
        return detection.tier;
    return std::nullopt;
}

void Device::applyTier(){
    const DeviceRunState& s = deviceRunState();
    const DevicePlatformGroup group = QualityResolver::platformGroupOf((int)getQualityPlatform());
    QualityResolver::setTier(pickTier(s.simulation.tier, s.setTier, s.configured, QualityResolver::getSettings().forcedTier[(size_t)group], s.detection));
    QualityResolver::setPlatformGroup(group);
}

bool Device::isTierForced(){
    const DeviceRunState& s = deviceRunState();
    return s.configured && !s.simulation.tier && !s.setTier &&
           QualityResolver::getSettings().forcedTier[(size_t)QualityResolver::getPlatformGroup()].has_value();
}

DeviceTier Device::getTier(){
    const std::optional<DeviceTier> tier = QualityResolver::getTier();
    return tier ? *tier : deviceRunState().detection.tier;
}

bool Device::isTierApplied(){
    return QualityResolver::getTier().has_value();
}

void Device::setTier(DeviceTier tier){
    if (deviceRunState().setTier == tier)
        return;
    deviceRunState().setTier = tier;
    Log::print("Device tier: %s (Device.setTier or --device-tier)", DeviceNames::tierLabel(tier));
    applyTier();
    const diag::journal::Field fields[] = {{"source", std::string_view("set")}, {"tier", std::string_view(DeviceNames::tier(tier))}};
    diag::journal::logEngine("engine.tier", fields);
}

void Device::resetTier(){
    const bool wasSet = deviceRunState().setTier.has_value();
    deviceRunState().setTier.reset();
    applyTier();
    if (wasSet){
        const diag::journal::Field fields[] = {{"source", std::string_view("reset")}, {"tier", std::string_view(DeviceNames::tier(getTier()))}};
        diag::journal::logEngine("engine.tier", fields);
    }
}

void Device::setFixedResolution(int width, int height){
    FixedResolution resolution = QualityResolver::getSettings().fixedResolution;
    resolution.width = std::max(width, 0);
    resolution.height = std::max(height, 0);
    QualityResolver::setScriptResolution(resolution);
}

void Device::resetFixedResolution(){
    QualityResolver::setScriptResolution(std::nullopt);
}

bool Device::isTierSet(){
    return deviceRunState().setTier.has_value();
}

std::string Device::getGpuName(){
    return deviceRunState().detection.profile.gpuName;
}

// ---------------------------------------------------------------- signals

void Device::reportThermalState(ThermalState thermal){
    devicePlatformThermal.store((int)thermal, std::memory_order_relaxed);
}

void Device::reportLowMemory(){
    devicePendingLowMemory.fetch_add(1, std::memory_order_relaxed);
}

ThermalState Device::getThermalState(){
    return deviceRunState().thermal;
}

int Device::getLowMemoryCount(){
    return deviceRunState().lowMemoryCount;
}

void Device::update(double seconds){
    DeviceRunState& s = deviceRunState();

    const ThermalState platform = (ThermalState)devicePlatformThermal.load(std::memory_order_relaxed);
    const ThermalState thermal = s.simulation.thermal ? *s.simulation.thermal : platform;
    if (thermal != s.thermal){
        Log::print("Thermal state: %s (was %s)%s", DeviceNames::thermalLabel(thermal), DeviceNames::thermalLabel(s.thermal),
                   s.simulation.thermal ? ", simulated" : "");
        s.thermal = thermal;
        QualityResolver::setThermalState(thermal);
        const diag::journal::Field fields[] = {{"state", std::string_view(DeviceNames::thermal(thermal))}};
        diag::journal::logEngine("engine.thermal", fields);
        onThermalStateChanged.call((int)thermal);
    }

    if (devicePendingLowMemory.exchange(0, std::memory_order_relaxed) > 0){
        s.lowMemoryCount++;
        QualityResolver::addMemoryPressure();
        // the CPU copies the pools can load again, and the pools' unused entries
        Engine::clearUnusedPools();
        const int mips = QualityResolver::getMemoryDrop();
        Log::warn("Low memory (warning %d): cleared the unused pool entries%s", s.lowMemoryCount,
                  mips > 0 ? ("; streamed textures keep " + std::to_string(mips) + " more mip(s) off").c_str() : "");
        diag::journal::logEngine("engine.low_memory");
        onLowMemory.call();
    }

    QualityResolver::update(seconds);
    const ThermalState response = QualityResolver::getThermalResponse();
    if (response != s.response){
        s.response = response;
        logThermalResponse(response);
    }
}

// ---------------------------------------------------------------- the editor

void Device::setSimulation(const DeviceSimulation& simulation){
    const DeviceSimulation previous = deviceRunState().simulation;
    if (simulation == previous)
        return;
    deviceRunState().simulation = simulation;
    SystemRender::simulateBasicFeatures(simulation.basicGraphics);
    applyTier();
    // the frame pacing follows both, also between two platforms of one tier table
    if (simulation.platform != previous.platform || simulation.frameRate != previous.frameRate)
        QualityResolver::changed();
}

const DeviceSimulation& Device::getSimulation(){
    return deviceRunState().simulation;
}

Platform Device::getQualityPlatform(){
#if defined(JASPERENGINE_EDITOR) || defined(JASPERENGINE_QUALITY_TARGET)
    if (const std::optional<Platform> target = QualityTargetScope::currentPlatform())
        return *target;
#endif
    const std::optional<Platform>& simulated = deviceRunState().simulation.platform;
    return simulated ? *simulated : Engine::getPlatform();
}

DeviceQualityScope::DeviceQualityScope(const DeviceSimulation& simulation):
    previous(deviceRunState().simulation), revision(QualityResolver::getRevision()){
    QualityResolver::pushState();
    deviceRunState().simulation = simulation;
    Device::applyTier();
}

DeviceQualityScope::~DeviceQualityScope(){
    deviceRunState().simulation = previous;
    QualityResolver::popState();
    QualityResolver::revision.store(revision, std::memory_order_release);
}

void Device::resetSession(){
    DeviceRunState& s = deviceRunState();
    s.setTier.reset();
    s.simulation = DeviceSimulation();
    SystemRender::simulateBasicFeatures(false);
    s.thermal = (ThermalState)devicePlatformThermal.load(std::memory_order_relaxed);
    s.response = ThermalState::Nominal;
    s.lowMemoryCount = 0;
    devicePendingLowMemory.store(0, std::memory_order_relaxed);
    QualityResolver::setScriptResolution(std::nullopt);
    QualityResolver::resetResponse();
    QualityResolver::setThermalState(s.thermal);
    applyTier();
}
