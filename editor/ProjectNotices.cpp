// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "ProjectNotices.h"

#include "Out.h"
#include "Project.h"
#include "Workspace.h"
#include "command/CommandHistory.h"
#include "command/type/DeviceSettingsCmd.h"
#include "command/type/DragThresholdSettingsCmd.h"
#include "command/type/ProjectSettingsValuesCmd.h"
#include "device/DeviceSettings.h"
#include "io/AtomicFile.h"
#include "mcp/McpValues.h"
#include "project/ProjectSettings.h"
#include "util/FileUtils.h"

#include <algorithm>
#include <exception>
#include <list>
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

    // (a list: find() hands out pointers)
    std::list<ProjectNotice>& noticeTable() {
        static std::list<ProjectNotice> table = {deviceQualityOff(), dragThreshold(), linuxTouch()};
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
    if (root["notices"].IsDefined() && root["notices"].IsSequence()) {
        for (const YAML::Node& entry : root["notices"]) {
            if (!entry.IsMap() || !entry["id"].IsDefined() || !entry["id"].IsScalar()) continue;
            open.emplace_back(entry["id"].as<std::string>(),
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
    if (!notice || dismissed.count(id) != 0 || entryOf(id)) return false;
    std::pair<std::string, mcp::Json> entry(id, std::move(before));
    if (!isPending(project, entry)) return false;
    open.push_back(std::move(entry));
    Out::info("%s", notice->text.c_str());
    return true;
}

bool ProjectNotices::isPending(const Project& project, const std::pair<std::string, mcp::Json>& entry) const {
    const ProjectNotice* notice = find(entry.first);
    return !notice || !notice->pending || notice->pending(project, entry.second);
}

YAML::Node ProjectNotices::encode(const Project& project) const {
    YAML::Node list;
    for (const auto& entry : open) {
        if (!isPending(project, entry)) continue;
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
    if (!notice || !isOpen(project, id)) return false;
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
    return notice.text + " Tell the user: set_project_settings {\"values\": {\"project_notices." + notice.id +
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
