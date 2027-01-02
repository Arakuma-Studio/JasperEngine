// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What a developer has to be told once about their project after an upgrade: a default that changed how
// the existing game looks or runs, and one button that brings back what the project had.
//
// A feature whose default changes for existing projects describes its notice in noticeTable()
// (ProjectNotices.cpp), beside the format bump and its migration (StreamMigrations.h). A project.yaml of
// an older format raises it on load; it is then kept in project.yaml (`notices`) with what the project
// had, so a save, or a teammate's checkout, does not lose it. It is shown in a strip under the menu bar
// (App::showProjectNotice), in the log of every load, the command line's too, and in editor_status,
// open_project and get_project_summary, until:
// - its button is pressed (or MCP sets project_notices.<id> to "restore"): gone for everyone;
// - Dismiss: gone for this user (.jasperengine/user/notices.yaml);
// - nothing is left to bring back, because the project set those values itself; undoing that, or the
//   button, brings the notice back.
// A notice may have no button: it tells of a setting the developer may want, and nothing changes by itself.
// ProjectNotices::raise opens it each time the case comes up; project.yaml never holds it, or the file would
// depend on which scene was loaded at the save.

#include "mcp/McpJson.h"

#include "yaml-cpp/yaml.h"

#include <filesystem>
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace jasperengine::editor {

    class Project;

    struct ProjectNotice {
        std::string id;          // "device-quality-off": what project.yaml and notices.yaml hold
        // What raises it: a project.yaml older than this format (0: none is)...
        int format = 0;
        // ...or one that meets a condition of its own, whatever its format: an optional field came
        // without a new number, and the file has not got it. Asked at every load, of the file as it was
        // read: a new project has to be created with the field, and the button has to leave it written
        std::function<bool(const YAML::Node& root)> raisedBy;
        // No save writes that field while the notice is pending, so the file raises it by itself at every load,
        // a teammate's too: project.yaml does not store the notice
        bool raisedByEveryLoad = false;
        // ...or ProjectNotices::raise, for what only shows later (an export, Play): neither of the two above
        std::string text;        // what changed and what it means, one line
        std::string details;     // the button's tooltip, and what an agent says of it: what it does, whole sentences
        std::string button;      // "Use Recommended"; empty: only Dismiss, and no format, raisedBy, before or restore
        std::string setting;     // the SettingsRegistry key Show Setting reveals; empty: no Show Setting
        // What the project had that a save in the new format no longer says, as small as it can be: read
        // from project.yaml's node as it was loaded. Empty: nothing is stored
        std::function<mcp::Json(const YAML::Node& root)> before;
        // There is still something to bring back; false once `restore` ran, and true again when that is
        // undone. A notice without it is gone with the button, also after an undo. Asked for every frame:
        // cheap, and no file is read
        std::function<bool(const Project&, const mcp::Json& before)> pending;
        // The button: one undo step of the project history
        std::function<void(Project&, const mcp::Json& before)> restore;
    };

    class ProjectNotices {
    public:
        // Another notice beside the built-in ones; one of the same id is replaced
        static void define(ProjectNotice notice);
        static const ProjectNotice* find(const std::string& id);

        // The project's, once its settings are loaded: those project.yaml holds, and those an older format raises
        void load(const Project& project, int versionRead, const YAML::Node& root);
        // Opens one now, with what the project had when its button needs that; the next save writes it if it has a
        // button. False, and nothing happens: it is open, this user dismissed it, it is not pending, or load() has
        // not run yet. To be called as often as the case comes up, on the main thread; it needs a `pending`, or it
        // is back after its own button
        bool raise(const Project& project, const std::string& id, mcp::Json before = mcp::Json::object());
        // project.yaml's `notices`, those that are stored: a sequence, or null when there are none
        YAML::Node encode(const Project& project) const;

        // What this user has not answered, in order
        std::vector<const ProjectNotice*> unanswered(const Project& project) const;
        // False: the project has no such notice
        bool restore(Project& project, const std::string& id);
        bool dismiss(const Project& project, const std::string& id);
        // The project has it and it is still pending, also when this user dismissed it
        bool isOpen(const Project& project, const std::string& id) const;

        // What an agent is told to do with it
        static std::string agentText(const ProjectNotice& notice);
        // The user's answers
        static std::filesystem::path file(const std::filesystem::path& projectPath);

    private:
        // the id and what the project had; one this editor does not know is kept as it is
        // (one that is not pending stays, for an undo)
        std::vector<std::pair<std::string, mcp::Json>> open;
        std::set<std::string> dismissed;
        bool loaded = false;

        const std::pair<std::string, mcp::Json>* entryOf(const std::string& id) const;
        // One without a button or of `raisedByEveryLoad` is not; one this editor does not know (a newer editor's) is
        static bool isStored(const std::string& id);
        bool isPending(const Project& project, const std::pair<std::string, mcp::Json>& entry) const;
        void readAnswers(const std::filesystem::path& projectPath);
        void writeAnswers(const std::filesystem::path& projectPath) const;
    };

}
