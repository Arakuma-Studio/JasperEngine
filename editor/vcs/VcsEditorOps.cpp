// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "vcs/VcsEditorOps.h"

#include "Out.h"
#include "Project.h"
#include "command/CommandHistory.h"
#include "command/type/RevertFilesCmd.h"
#include "io/watch/FileWatchService.h"

#include <algorithm>
#include <set>

namespace jasperengine::editor::vcs {

namespace fs = std::filesystem;

std::vector<RepoPath> withChangedMetas(const VcsSnapshot& snapshot, const std::vector<RepoPath>& keys) {
    std::vector<RepoPath> out;
    std::set<RepoPath, PathKeyLess> seen;
    for (const RepoPath& key : keys) {
        if (seen.insert(key).second) out.push_back(key);
        if (!metaAssetOf(key).empty()) continue;
        const std::string meta = metaOf(key);
        const VcsChange* change = snapshot.find(meta);
        if (change && change->changed() && seen.insert(meta).second) out.push_back(meta);
    }
    return out;
}

bool keysOf(const VcsService& service, const std::vector<fs::path>& paths, std::vector<RepoPath>& keys, std::string* why) {
    keys.clear();
    for (const fs::path& path : paths) {
        RepoPath key;
        if (!service.toKey(path, key) || key.empty()) {
            if (why) *why = path.string() + " is not in the repository";
            return false;
        }
        keys.push_back(key);
    }
    return true;
}

std::string revertRefusal(const VcsSnapshot& snapshot, const std::vector<RepoPath>& keys, bool unschedulesAdds) {
    for (const RepoPath& key : keys) {
        const VcsChange* change = snapshot.find(key);
        if (!change || !change->changed()) return key + " has no changes to revert";
        const bool untracked = change->index == FileState::Untracked || change->worktree == FileState::Untracked;
        if (change->newFile() && (untracked || !unschedulesAdds))
            return key + " is new: there is no committed version to revert to (Delete it instead)";
    }
    return std::string();
}

std::vector<std::string> dirtyDocumentsAmong(Project& project, const std::vector<fs::path>& files) {
    std::vector<std::string> names;
    for (SceneProject* sceneProject : project.getScenesAndPrefabStages()) {
        if (!sceneProject->isModified || sceneProject->filepath.empty()) continue;
        fs::path file = sceneProject->filepath;
        if (file.is_relative()) file = project.getProjectPath() / file;
        for (const fs::path& path : files) {
            if (file.lexically_normal() == path.lexically_normal()) names.push_back(sceneProject->name);
        }
    }
    return names;
}

void revertFiles(Project& project, const std::vector<fs::path>& files, std::function<void(const VcsResult&, const std::string&)> done) {
    VcsService& service = project.getVcs();
    auto fail = [&done](const std::string& message) {
        if (done) done(VcsResult::failure(message), std::string());
    };
    if (!service.active() || !service.snapshot()) return fail("Version control is not active: " + service.stateMessage());
    std::vector<RepoPath> keys;
    std::string why;
    if (!keysOf(service, files, keys, &why)) return fail(why);
    const VcsSnapshot& snapshot = *service.snapshot();
    const std::string refusal = revertRefusal(snapshot, keys, service.caps().provider == "svn");
    if (!refusal.empty()) return fail(refusal);
    // a rename goes back with the path it came from (a copy leaves its source alone)
    std::vector<RepoPath> targets = withChangedMetas(snapshot, keys);
    for (const RepoPath& key : keys) {
        const VcsChange* change = snapshot.find(key);
        if (change && change->renamed() && !change->oldPath.empty()) targets.push_back(change->oldPath);
    }
    std::vector<RevertBackup::File> reverting;
    for (const RepoPath& key : targets) reverting.push_back({service.toAbsolute(key), key});
    auto backup = std::make_shared<RevertBackup>(project, service.repoRoot(), std::move(reverting));
    const size_t reverted = keys.size();
    Project* owner = &project;
    service.run("Reverting " + std::to_string(reverted) + (reverted == 1 ? " file..." : " files..."),
        [backup, targets](IVcsProvider& provider, const jobs::CancelToken&) {
            // the copies first: a revert that cannot be undone never runs
            std::string error;
            if (!backup->copy(false, error)) {
                backup->remove();
                return VcsResult::failure(error + ". No file was changed.");
            }
            VcsResult result = provider.revert(targets);
            if (!result.ok) {
                // it can have reverted some of them before it failed: those go back
                std::vector<fs::path> changed;
                const std::vector<size_t> left = backup->put(false, changed, error);
                result.message += result.message.empty() || result.message.back() == '.' ? "" : ".";
                if (!left.empty()) {
                    result.message += backup->leftText(left);
                    return result;
                }
                result.message += changed.empty() ? " No file was changed." : " The files it had reverted were put back.";
                backup->remove();
            } else if (!backup->copy(true, error)) {
                return VcsResult::failure("The files are reverted, but without an undo step: " + error + "." + backup->keptText());
            }
            return result;
        },
        [owner, backup, reverted, done](const VcsResult& result) {
            if (!result.ok) {
                Out::error("Revert failed: %s", result.message.c_str());
                if (done) done(result, std::string());
                return;
            }
            // git's writes reach the watcher before the reload, so no "changed on disk" bar
            // comes after it
            FileWatchService::get().flush(std::chrono::milliseconds(1000));
            auto* command = new RevertFilesCmd(owner, *backup, reverted);
            const std::string name = command->describe();
            if (!owner->getProjectCommandHistory()->addCommand(command)) {
                const std::string message = "The files are reverted, but without an undo step: " + CommandHistory::lastBusyRefusal() + "." + backup->keptText();
                Out::warning("%s", message.c_str());
                if (done) done(VcsResult::failure(message), std::string());
                return;
            }
            Out::info("%s", name.c_str());
            if (done) done(VcsResult::success(name), name);
        });
}

void smartMerge(VcsService& service, const RepoPath& key, std::map<std::string, scene::MergeSide> resolutions,
                std::function<void(const SmartMergeOutcome&)> done) {
    auto outcome = std::make_shared<SmartMergeOutcome>();
    service.run("Merging " + key + "...", [key, outcome, resolutions = std::move(resolutions)](IVcsProvider& provider, const jobs::CancelToken&) {
        const VcsResult sides = provider.conflictSides(key, outcome->sides);
        if (!sides.ok) {
            outcome->error = sides.message;
            return sides;
        }
        outcome->merge = scene::mergeSceneTexts(outcome->sides.hasBase ? outcome->sides.base : std::string(), outcome->sides.ours,
                                                outcome->sides.theirs, resolutions);
        outcome->ok = outcome->merge.ok;
        if (!outcome->ok) outcome->error = outcome->merge.error;
        return outcome->ok ? VcsResult::success() : VcsResult::failure(outcome->error);
    }, [outcome, done](const VcsResult&) {
        if (done) done(*outcome);
    });
}

}
