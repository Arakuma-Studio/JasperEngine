// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "ProjectNotices.h"

#include "Generator.h"
#include "Out.h"
#include "Project.h"
#include "Workspace.h"
#include "command/CommandHistory.h"
#include "command/type/DeviceSettingsCmd.h"
#include "command/type/InputActionsCmd.h"
#include "command/type/ProjectSettingsValuesCmd.h"
#include "component/CharacterController2DComponent.h"
#include "component/CharacterControllerComponent.h"
#include "device/DeviceSettings.h"
#include "io/AtomicFile.h"
#include "mcp/McpValues.h"
#include "project/ProjectCook.h"
#include "project/ProjectSettings.h"
#include "settings/SettingsRegistry.h"
#include "util/FileUtils.h"

#include <algorithm>
#include <exception>
#include <list>
#include <optional>
#include <system_error>

namespace fs = std::filesystem;
using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    // the device settings before format 3: the recommended cuts were the defaults, less what the project
    // had taken out of them
    DeviceSettings deviceCutsBefore(const mcp::Json& before) {
        DeviceSettings settings;
        std::string error;
        if (!DeviceSettings::fromJson(before.is_object() ? before.dump() : "{}", settings, error, DeviceSettings::recommended()))
            return DeviceSettings::recommended();
        return settings;
    }

    DeviceSettings deviceCutsBack(const Project& project, const mcp::Json& before) {
        DeviceSettings settings = project.settings().getDeviceSettings();
        settings.fillQualityCuts(deviceCutsBefore(before));
        return settings;
    }

    ProjectNotice deviceQualityOff() {
        ProjectNotice notice;
        notice.id = "device-quality-off";
        notice.format = 3;
        notice.text = "The engine no longer lowers quality by itself: on weak devices and hot phones this project's game now draws at the quality the project sets.";
        notice.details = "Brings back what the engine did by itself: on weak devices a lower resolution, simpler shadows and fewer effects, on hot phones "
                         "a lower resolution and at most 30 fps, and softer textures when memory runs low. Without them the game asks more "
                         "of those devices. One undo step.";
        notice.button = "Use Recommended";
        notice.setting = "quality.device_preset";
        // a cell the project had cleared and a response it had turned off: the new format does not write them
        notice.before = [](const YAML::Node& root) {
            mcp::Json kept = mcp::Json::object();
            if (!root["device"].IsDefined()) return kept;
            const mcp::Json device = mcp::McpValues::yamlToJson(root["device"]);
            if (const auto tiers = device.find("tiers"); tiers != device.end() && tiers->is_object()) {
                for (const auto& [group, table] : tiers->items()) {
                    if (!table.is_object()) continue;
                    for (const auto& [tier, cells] : table.items()) {
                        if (!cells.is_object()) continue;
                        for (const auto& [key, value] : cells.items()) {
                            if (value.is_null()) kept["tiers"][group][tier][key] = nullptr;
                        }
                    }
                }
            }
            if (const auto response = device.find("thermal_response"); response != device.end() && response->is_object()) {
                for (const auto& [group, value] : response->items()) {
                    if (value.is_boolean() && !value.get<bool>()) kept["thermal_response"][group] = false;
                }
            }
            return kept;
        };
        notice.pending = [](const Project& project, const mcp::Json& before) {
            return deviceCutsBack(project, before) != project.settings().getDeviceSettings();
        };
        notice.restore = [](Project& project, const mcp::Json& before) {
            auto* command = new DeviceSettingsCmd(&project, deviceCutsBack(project, before));
            command->setNoMerge();
            project.getProjectCommandHistory()->addCommand(command);
        };
        return notice;
    }

    // Play loads as the exported game does since new projects have Async Loading on: one with it off had
    // its loads in the background in Play whatever the setting said
    ProjectNotice asyncLoadingOff() {
        ProjectNotice notice;
        notice.id = "async-loading-off";
        notice.raisedBy = [](const YAML::Node& root) {
            return !root["loading"].IsDefined() || !root["loading"]["asyncLoading"].IsDefined();
        };
        notice.text = "Play now loads as the exported game does. With Async Loading off, as in this project, Play can start slower and "
                      "pauses while a scene, model, texture or sound loads.";
        notice.details = "Loads them in the background, in Play and in exported games: the game keeps running and objects appear once "
                         "loaded. One undo step.";
        notice.button = "Turn On Async Loading";
        notice.setting = "player.async_loading";
        notice.pending = [](const Project& project, const mcp::Json&) { return !project.settings().getLoadingSettings().asyncLoading; };
        notice.restore = [](Project& project, const mcp::Json&) {
            auto* command = new ProjectSettingsValuesCmd(&project, {{"player.async_loading", mcp::Json(true)}}, "Turn On Async Loading");
            command->setNoMerge();
            project.getProjectCommandHistory()->addCommand(command);
        };
        return notice;
    }

    // Undoing it gives back "nobody chose", which the setting's own row cannot say
    class DragThresholdSettingsCmd: public Command{
        Project* project;
        std::optional<float> before;
        float after;

        static std::optional<float> chosen(const Project& project) {
            if (!project.settings().isDragThresholdChosen()) return std::nullopt;
            return project.settings().getDragThreshold();
        }

        bool apply(std::optional<float> millimetres) {
            // a refused save puts the previous value back, so memory and project.yaml never disagree
            const std::optional<float> previous = chosen(*project);
            project->settings().setDragThreshold(millimetres);
            if (!project->getProjectPath().empty() && !project->saveProjectFile()) {
                project->settings().setDragThreshold(previous);
                return false;
            }
            // the exported game.json carries it
            project->cook().markGeneratedSourcesDirty();
            return true;
        }

    public:
        DragThresholdSettingsCmd(Project* project, float after): project(project), before(chosen(*project)), after(after) {}

        bool execute() override { return apply(after); }
        void undo() override { apply(before); }
        std::vector<Touched> touchedPaths(bool) const override {
            if (project->getProjectPath().empty()) return {};
            return {{project->getProjectPath() / "project.yaml", false}};
        }
        bool affectsStructure() const override { return false; }
        std::string describe() const override { return "Change Drag Threshold"; }
        const char* typeName() const override { return "DragThresholdSettingsCmd"; }
    };

    // nothing changed for the project: its fingers drag after today's UI units until somebody chooses
    ProjectNotice dragThreshold() {
        ProjectNotice notice;
        notice.id = "drag-threshold";
        notice.raisedBy = [](const YAML::Node& root) { return !root["dragThreshold"].IsDefined(); };
        notice.text = "On phones a finger that trembles while it taps this project's UI drags after a fraction of a millimetre, and the button "
                      "misses its click. New projects wait for 1.3 mm.";
        notice.details = "Sets Project Settings > Input > Drag Threshold to 1.3 mm, the same distance on every touch screen. The mouse is not "
                         "affected. One undo step.";
        notice.button = "Use 1.3 mm";
        notice.setting = "input.drag_threshold";
        notice.pending = [](const Project& project, const mcp::Json&) { return !project.settings().isDragThresholdChosen(); };
        notice.restore = [](Project& project, const mcp::Json&) {
            auto* command = new DragThresholdSettingsCmd(&project, ProjectSettings::newProjectDragThreshold);
            command->setNoMerge();
            project.getProjectCommandHistory()->addCommand(command);
        };
        return notice;
    }

    // raised by the first export that serves Linux: who never ships there has nothing to choose
    ProjectNotice linuxTouch() {
        ProjectNotice notice;
        notice.id = "linux-touch";
        notice.text = "On a Linux touch screen the first finger is the mouse in this project's game and the others do nothing. New projects get "
                      "every finger.";
        notice.details = "Sets Project Settings > Input > Touch Screens on Linux to Touches, as on Windows. A game that only listens to the mouse "
                         "needs Mouse Click there instead. One undo step.";
        notice.button = "Use Touches";
        notice.setting = "input.linux_touch";
        notice.pending = [](const Project& project, const mcp::Json&) { return project.settings().getLinuxTouch() == LinuxTouch::NotChosen; };
        notice.restore = [](Project& project, const mcp::Json&) {
            auto* command = new ProjectSettingsValuesCmd(&project, {{"input.linux_touch", "touches"}}, "Change Touch Screens on Linux");
            command->setNoMerge();
            project.getProjectCommandHistory()->addCommand(command);
        };
        return notice;
    }

    // Voice Processing off, and back to never chosen: through the setting's own row an undo would choose on
    class MicrophoneProcessingOffCmd: public Command{
        Project* project;
        std::optional<bool> before;

        void apply(std::optional<bool> value) {
            project->settings().getApplicationSettings().microphoneVoiceProcessing = value;
            project->cook().markGeneratedSourcesDirty();
            project->saveProjectFile();
        }

    public:
        explicit MicrophoneProcessingOffCmd(Project* project): project(project) {}

        bool execute() override {
            before = project->settings().getApplicationSettings().microphoneVoiceProcessing;
            apply(false);
            return true;
        }
        void undo() override { apply(before); }
        bool affectsStructure() const override { return false; }
        std::string describe() const override { return "Turn Off Voice Processing"; }
        const char* typeName() const override { return "MicrophoneProcessingOffCmd"; }
    };

    // Raised by a web build (Exporter::prepareBuildProfile): only the web's microphone has it
    ProjectNotice microphoneVoiceProcessing() {
        ProjectNotice notice;
        notice.id = "microphone-voice-processing";
        notice.text = "In this project's web game the browser cancels echo, removes noise and evens the volume of the microphone, as before; "
                      "no other platform does, so Microphone.level reads differently there. New projects have this off.";
        notice.details = "Turns Player > Voice Processing off, so the web records the same unprocessed sound as the other platforms. "
                         "Check the web game's Microphone.level thresholds again afterwards. One undo step.";
        notice.button = "Turn Off Voice Processing";
        notice.setting = "player.microphone_voice_processing";
        notice.pending = [](const Project& project, const mcp::Json&) {
            const ApplicationSettings& application = project.settings().getApplicationSettings();
            return !application.microphoneVoiceProcessing && application.isMicrophoneVoiceProcessing();
        };
        notice.restore = [](Project& project, const mcp::Json&) {
            auto* command = new MicrophoneProcessingOffCmd(&project);
            command->setNoMerge();
            project.getProjectCommandHistory()->addCommand(command);
        };
        return notice;
    }

    // The button gives a web setting the project never chose the value `button`; `asBefore`: it is still what
    // an older project has without it (Exporter::webNoticesToRaise)
    ProjectNotice webSetting(const std::string& id, const std::string& key, mcp::Json button, std::function<bool(const WebProjectSettings&)> asBefore) {
        ProjectNotice notice;
        notice.id = id;
        notice.setting = key;
        notice.pending = [asBefore](const Project& project, const mcp::Json&) {
            return asBefore(project.settings().getWebProjectSettings());
        };
        notice.restore = [key, button](Project& project, const mcp::Json&) {
            const SettingRow* row = SettingsRegistry::get().find(key);
            project.getProjectCommandHistory()->addCommandNoMerge(
                new ProjectSettingsValuesCmd(&project, {{key, button}}, std::string(button.is_boolean() ? "Turn On " : "Change ") + (row ? row->label : key)));
        };
        return notice;
    }

    template <typename T>
    bool anyDrawnOnTheSteps(const Scene& scene) {
        const auto controllers = scene.getComponentArray<T>();
        for (size_t i = 0; i < controllers->size(); i++) {
            if (controllers->getComponentFromIndex(i).interpolation == RigidbodyInterpolation::NONE) return true;
        }
        return false;
    }

    // Character Controllers saved before they had an Interpolation read None and look as they did
    // (raised once a scene is loaded: Project::loadScene, and loadProject for those it opens)
    ProjectNotice characterInterpolationNone() {
        ProjectNotice notice;
        notice.id = "character-interpolation-none";
        notice.text = "Characters can judder against objects that move smoothly, at some screen refresh rates: a Character Controller here has "
                      "Interpolation None. To smooth it, set its Interpolation to Scene in the Inspector. Until then nothing changes.";
        notice.pending = [](const Project& project, const mcp::Json&) {
            for (const SceneProject& scene : project.getScenes()) {
                if (scene.scene && scene.scene->isPhysicsInterpolation() &&
                    (anyDrawnOnTheSteps<CharacterControllerComponent>(*scene.scene) || anyDrawnOnTheSteps<CharacterController2DComponent>(*scene.scene)))
                    return true;
            }
            return false;
        };
        return notice;
    }

    ProjectNotice webCanvasSolid() {
        ProjectNotice notice = webSetting("web-canvas-solid", "web.transparent_canvas", true,
                                          [](const WebProjectSettings& web) { return !web.transparentCanvas.value_or(false); });
        notice.text = "The web game is now solid, as in Play: the page no longer shows through where a scene's background colour has an alpha below 1.";
        notice.details = "Turns on Transparent Canvas: the page shows through the background again, as in this project's earlier web builds. One undo step.";
        notice.button = "Show The Page";
        return notice;
    }

    ProjectNotice webWheelStrength() {
        ProjectNotice notice = webSetting("web-wheel-strength", "web.one_step_per_wheel_notch", true,
                                          [](const WebProjectSettings& web) { return !web.oneStepPerWheelNotch.value_or(false); });
        notice.text = "The mouse wheel is four times stronger in this project's web game than on desktop and in Play. New projects get the same strength everywhere.";
        notice.details = "Turns on One Step Per Wheel Notch: the wheel scrolls and zooms as far on the web as on desktop. A web game tuned to the old "
                         "strength then scrolls four times less. One undo step.";
        notice.button = "Use Desktop Strength";
        return notice;
    }

    ProjectNotice webPixelRatio() {
        ProjectNotice notice = webSetting("web-pixel-ratio", "web.max_pixel_ratio", WebProjectSettings::NEW_PROJECT_MAX_PIXEL_RATIO,
                                          [](const WebProjectSettings& web) { return web.maxPixelRatio.value_or(1.0f) == 1.0f; });
        notice.text = "This project's web game is blurrier than its other builds on phones, Retina Macs and scaled displays: the browser enlarges a "
                      "smaller picture. New projects draw at up to 2 pixels for one of the page's.";
        notice.details = "Sets Max Pixel Ratio to 2: the web game is as sharp as the screen, and the GPU draws up to four times the pixels there. "
                         "Screen.width and UI sized in pixels then count the screen's pixels, as on a phone. One undo step.";
        notice.button = "Use Sharp Screens";
        return notice;
    }

    // raised by Play, when the game of a project older than the setting captures the mouse (PlayInput)
    ProjectNotice mouseDeltaCanvas() {
        ProjectNotice notice;
        notice.id = "mouse-delta-canvas";
        notice.text = "This game looks around with the captured mouse, and turns slower in a larger window. Mouse Delta = Raw, the setting new projects start with, turns the same in every window.";
        notice.details = "Sets Mouse Delta to Raw: Input.getMouseDelta() then gives the captured mouse's own movement, from the next Play on. The game turns at "
                         "another speed than before, so adjust its mouse sensitivity afterwards. One undo step.";
        notice.button = "Use Raw";
        notice.setting = "input.mouse_delta";
        notice.pending = [](const Project& project, const mcp::Json&) { return !project.settings().isMouseDeltaDeclared(); };
        notice.restore = [](Project& project, const mcp::Json&) {
            auto* command = new MouseDeltaCmd(&project, true);
            command->setNoMerge();
            project.getProjectCommandHistory()->addCommand(command);
        };
        return notice;
    }

    // A project made before Platform Defaults keeps its values per platform: said once, until it is equalized
    ProjectNotice platformsDiffer() {
        ProjectNotice notice;
        notice.id = "platforms-differ";
        notice.raisedBy = [](const YAML::Node& root) { return !root["platformDefaults"].IsDefined(); };
        notice.raisedByEveryLoad = true;
        notice.text = "This game looks different on phones and the web than on this computer. Window > General > Device Preview lists how.";
        notice.details = "Gives every platform the same value for each quality setting that the project has not set itself: phones and the web "
                         "draw more and work more than now, computers draw a little less. Memory limits stay per platform. One undo step.";
        notice.button = "Equalize";
        notice.setting = "quality.platform_defaults";
        notice.pending = [](const Project& project, const mcp::Json&) {
            return project.settings().getPlatformDefaults() == PlatformDefaultsMode::PER_PLATFORM;
        };
        notice.restore = [](Project& project, const mcp::Json&) {
            auto* command = new PlatformDefaultsCmd(&project, PlatformDefaultsMode::EQUAL);
            command->setNoMerge();
            project.getProjectCommandHistory()->addCommand(command);
        };
        return notice;
    }

    // (a list: find() hands out pointers)
    std::list<ProjectNotice>& noticeTable() {
        static std::list<ProjectNotice> table = {deviceQualityOff(), asyncLoadingOff(), dragThreshold(), linuxTouch(), webCanvasSolid(), webWheelStrength(),
                                                 webPixelRatio(), microphoneVoiceProcessing(), mouseDeltaCanvas(),
                                                 characterInterpolationNone(), platformsDiffer()};
        return table;
    }

}

void ProjectNotices::define(ProjectNotice notice) {
    for (ProjectNotice& known : noticeTable()) {
        if (known.id == notice.id) {
            known = std::move(notice);
            return;
        }
    }
    noticeTable().push_back(std::move(notice));
}

const ProjectNotice* ProjectNotices::find(const std::string& id) {
    for (const ProjectNotice& notice : noticeTable()) {
        if (notice.id == id) return &notice;
    }
    return nullptr;
}

void ProjectNotices::load(const Project& project, int versionRead, const YAML::Node& root) {
    open.clear();
    readAnswers(project.getProjectPath());
    loaded = true;
    if (root["notices"].IsDefined() && root["notices"].IsSequence()) {
        for (const YAML::Node& entry : root["notices"]) {
            if (!entry.IsMap() || !entry["id"].IsDefined() || !entry["id"].IsScalar()) continue;
            const std::string id = entry["id"].as<std::string>();
            if (!isStored(id)) continue;
            open.emplace_back(id,
                              entry["before"].IsDefined() ? mcp::McpValues::yamlToJson(entry["before"]) : mcp::Json::object());
        }
    }
    for (const ProjectNotice& notice : noticeTable()) {
        if (entryOf(notice.id)) continue;
        std::pair<std::string, mcp::Json> entry(notice.id, mcp::Json::object());
        bool raised = versionRead < notice.format;
        // a notice never keeps a project from opening
        try {
            if (!raised && notice.raisedBy) raised = notice.raisedBy(root);
            if (raised && notice.before) entry.second = notice.before(root);
        } catch (const std::exception& e) {
            Out::warning("project.yaml: what the notice %s needs could not be read: %s", notice.id.c_str(), e.what());
        }
        if (!raised) continue;
        if (isPending(project, entry)) open.push_back(std::move(entry));
    }
    // told, not warned: nothing is wrong with the project
    for (const ProjectNotice* notice : unanswered(project)) Out::info("%s", notice->text.c_str());
}

bool ProjectNotices::raise(const Project& project, const std::string& id, mcp::Json before) {
    const ProjectNotice* notice = find(id);
    if (!loaded || !notice || dismissed.count(id) != 0 || entryOf(id)) return false;
    std::pair<std::string, mcp::Json> entry(id, std::move(before));
    if (!isPending(project, entry)) return false;
    open.push_back(std::move(entry));
    Out::info("%s", notice->text.c_str());
    return true;
}

bool ProjectNotices::isStored(const std::string& id) {
    const ProjectNotice* notice = find(id);
    return !notice || (!notice->button.empty() && !notice->raisedByEveryLoad);
}

bool ProjectNotices::isPending(const Project& project, const std::pair<std::string, mcp::Json>& entry) const {
    const ProjectNotice* notice = find(entry.first);
    return !notice || !notice->pending || notice->pending(project, entry.second);
}

YAML::Node ProjectNotices::encode(const Project& project) const {
    YAML::Node list;
    for (const auto& entry : open) {
        if (!isStored(entry.first) || !isPending(project, entry)) continue;
        YAML::Node node;
        node["id"] = entry.first;
        if (!entry.second.empty()) node["before"] = mcp::McpValues::jsonToYaml(entry.second);
        list.push_back(node);
    }
    return list;
}

std::vector<const ProjectNotice*> ProjectNotices::unanswered(const Project& project) const {
    std::vector<const ProjectNotice*> list;
    for (const auto& entry : open) {
        const ProjectNotice* notice = find(entry.first);
        if (notice && dismissed.count(entry.first) == 0 && isPending(project, entry)) list.push_back(notice);
    }
    return list;
}

const std::pair<std::string, mcp::Json>* ProjectNotices::entryOf(const std::string& id) const {
    const auto entry = std::find_if(open.begin(), open.end(), [&id](const auto& e) { return e.first == id; });
    return entry == open.end() ? nullptr : &*entry;
}

bool ProjectNotices::isOpen(const Project& project, const std::string& id) const {
    const auto* entry = entryOf(id);
    return entry && isPending(project, *entry);
}

bool ProjectNotices::restore(Project& project, const std::string& id) {
    const ProjectNotice* notice = find(id);
    if (!notice || notice->button.empty() || !isOpen(project, id)) return false;
    const mcp::Json before = entryOf(id)->second;
    // Kept where `pending` hides it, so an undo brings it back. Without one it is answered now, before the
    // command, which may write project.yaml itself
    if (!notice->pending) open.erase(std::remove_if(open.begin(), open.end(), [&id](const auto& e) { return e.first == id; }), open.end());
    if (notice->restore) notice->restore(project, before);
    project.saveProjectFile();
    return true;
}

bool ProjectNotices::dismiss(const Project& project, const std::string& id) {
    if (!isOpen(project, id)) return false;
    dismissed.insert(id);
    writeAnswers(project.getProjectPath());
    return true;
}

std::string ProjectNotices::agentText(const ProjectNotice& notice) {
    const std::string answer = notice.text + " Tell the user: set_project_settings {\"values\": {\"project_notices." + notice.id;
    if (notice.button.empty()) return answer + "\": \"dismiss\"}} leaves the project as it is.";
    return answer +
           "\": \"restore\"}} is its button, " + notice.button + ": " + notice.details +
           " \"dismiss\" leaves the project as it is.";
}

fs::path ProjectNotices::file(const fs::path& projectPath) {
    return Workspace::getUserDirectory(projectPath) / "notices.yaml";
}

void ProjectNotices::readAnswers(const fs::path& projectPath) {
    dismissed.clear();
    std::error_code ec;
    const fs::path path = file(projectPath);
    if (!fs::exists(path, ec)) return;
    try {
        const YAML::Node root = YAML::LoadFile(path.string());
        if (!root.IsMap() || !root["dismissed"].IsDefined() || !root["dismissed"].IsSequence()) return;
        for (const YAML::Node& id : root["dismissed"]) dismissed.insert(id.as<std::string>());
    } catch (const YAML::Exception& e) {
        Out::warning("Ignoring unreadable \"%s\": %s", FileUtils::pathToGenericUtf8(path).c_str(), e.what());
    }
}

void ProjectNotices::writeAnswers(const fs::path& projectPath) const {
    YAML::Node root;
    for (const std::string& id : dismissed) root["dismissed"].push_back(id);
    YAML::Emitter out;
    out << root;
    const fs::path path = file(projectPath);
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    const io::WriteResult written = io::writeFileAtomic(path, std::string(out.c_str()) + "\n");
    if (!written.ok())
        Out::warning("Cannot write \"%s\" (%s): the notice shows again the next time the project opens",
                     FileUtils::pathToGenericUtf8(path).c_str(), written.message.c_str());
}
