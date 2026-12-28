// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "ParticleEffectAssetCmd.h"

#include "DocumentFile.h"
#include "Out.h"
#include "Project.h"
#include "asset/AssetTypes.h"
#include "command/CommandNames.h"
#include "io/AtomicFile.h"
#include "particles/ParticleEffectCodec.h"
#include "particles/ParticleEffectLibrary.h"
#include "util/AssetDatabase.h"

#include <filesystem>
#include <system_error>

using namespace jasperengine;

namespace fs = std::filesystem;

editor::ParticleEffectAssetCmd::ParticleEffectAssetCmd(Project* project, std::string path, std::string before, std::string after, Guid guid)
    : project(project), path(std::move(path)), before(std::move(before)), after(std::move(after)), guid(guid) {
}

bool editor::ParticleEffectAssetCmd::apply(const std::string& text) {
    const fs::path file = project->resolveAssetPath(path);
    if (text.empty()) {
        // undoing the creation: the file and its meta go, the asset leaves the database
        std::error_code ec;
        const fs::path relative = project->getAssetDatabase().toRelative(file);
        fs::remove(file, ec);
        fs::remove(project->getProjectPath() / AssetTypes::metaPathFor(relative.generic_string()), ec);
        project->getAssetDatabase().removeAssets(file);
        particles::ParticleEffectLibrary::reload(path);
        return true;
    }

    const bool created = !fs::exists(file);
    const io::WriteResult written = io::writeFileAtomic(file, text);
    if (!written.ok()) {
        Out::error("Could not write %s: %s", file.generic_string().c_str(), written.message.c_str());
        return false;
    }
    if (created && !guid.isNull()) {
        project->getAssetDatabase().registerAsset(file, guid.str());
    }

    particles::ParticleEffectDocument document;
    std::vector<particles::Diagnostic> diagnostics;
    if (particles::ParticleEffectCodec::read(text, document, diagnostics)) {
        particles::ParticleEffectLibrary::set(path, document);
    } else {
        particles::ParticleEffectLibrary::reload(path);
    }
    return true;
}

bool editor::ParticleEffectAssetCmd::execute() {
    // an edit is of the effect as the editor read it: a file another program changed since is read
    // again and not written over
    if (!executed && !before.empty()) {
        const auto canonical = [](const std::string& text) {
            if (text.empty()) return std::string("{}\n");   // an empty file: `before` is not empty for one that exists
            particles::ParticleEffectDocument document;
            std::vector<particles::Diagnostic> diagnostics;
            return particles::ParticleEffectCodec::read(text, document, diagnostics) ? particles::ParticleEffectCodec::write(document) : std::string();
        };
        if (!DocumentFiles::holds(project->resolveAssetPath(path), before, canonical)) {
            problem = path + " changed on disk: it was read again, make the edit again";
            Out::warning("%s", problem.c_str());
            particles::ParticleEffectLibrary::reload(path);
            return false;
        }
    }
    problem.clear();
    if (!apply(after)) return false;
    executed = true;
    return true;
}

void editor::ParticleEffectAssetCmd::undo() {
    apply(before);
}

bool editor::ParticleEffectAssetCmd::mergeWith(Command* olderCommand) {
    // the history merges a newer command into the step before it: this one takes over its state
    ParticleEffectAssetCmd* older = dynamic_cast<ParticleEffectAssetCmd*>(olderCommand);
    if (!older || older->project != project || older->path != path || older->before.empty() || before.empty()) {
        return false;
    }
    // another program changed the file between the two: undoing one step must not take that back too
    if (older->after != before) return false;
    before = older->before;
    return true;
}

std::vector<editor::StepFile> editor::ParticleEffectAssetCmd::stepFiles(bool undo) const {
    // (no text: the step made the file)
    const auto old = stepText(before, !before.empty());
    return {{project->resolveAssetPath(path), undo ? stepText(after) : old, undo ? old : stepText(after)}};
}

std::string editor::ParticleEffectAssetCmd::describe() const {
    return (before.empty() ? "Create Particle Effect " : "Edit Particle Effect ") + CommandNames::file(path);
}
