// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "save/SaveGameStore.h"

#include <algorithm>
#include <string>

namespace jasperengine::editor {

    // Project Settings > Player > Saved Data (docs/saved-data.md, docs/specs/savegame.md R34):
    // Save Location: where a desktop game keeps data://. NotChosen (projects from before the setting): a
    // prebuilt build the folder it is started in, a compiled one the user folder. UserFolder: both the user folder
    enum class SaveLocation { NotChosen, UserFolder };

    // project.yaml `saveGame:` (only the values away from the defaults), game.json `saveGame`, the
    // generated init of compiled games and the editor's Play (its next write) through
    // savegame::configure. Described by its reflection table (editor/reflect/SaveGameReflect.cpp).
    struct SaveGameSettings {
        // Players' saves move only when the developer chooses it: new projects start on newProjectLocation, the
        // others stay where they are and every desktop build says so (Exporter::saveLocationNotice)
        static constexpr SaveLocation newProjectLocation = SaveLocation::UserFolder;

        SaveLocation location = SaveLocation::NotChosen;
        int backups = 2;
        int maxSlotMiB = 8;

        bool operator==(const SaveGameSettings& other) const {
            return location == other.location && backups == other.backups && maxSlotMiB == other.maxSlotMiB;
        }
        bool operator!=(const SaveGameSettings& other) const { return !(*this == other); }

        void clamp(){
            backups = std::clamp(backups, 0, 9);
            maxSlotMiB = std::clamp(maxSlotMiB, 1, 64);
        }

        // game.json's userData.location
        const char* locationName() const {
            return location == SaveLocation::UserFolder ? "user" : "";
        }

        savegame::SaveSettings engineSettings() const {
            savegame::SaveSettings out;
            out.backups = backups;
            out.maxSlotMiB = maxSlotMiB;
            return out;
        }
    };

    // The settings key of a field of SaveGameSettings' reflection table
    inline std::string saveGameSettingKey(const std::string& field) {
        return "player.saved_data." + std::string(field == "location" ? "save_location" : field == "backups" ? "backups_kept" : "max_slot_size_mib");
    }

    // project.yaml `saveFolder` (ProjectSettings::getSaveFolderId): one folder name, which a hand edit may have broken
    inline bool isSaveFolderId(const std::string& id) {
        return id.find_first_not_of('.') != std::string::npos && std::all_of(id.begin(), id.end(), [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
        });
    }

    // The end of a webSaveFolder whose game has a place of its own in the site's storage, data:// included. The game
    // and the others of the site know it by that (engine/platform/emscripten/user_data.js)
    inline constexpr const char* WEB_OWN_PLACE_END = "._web";

    inline bool isWebOwnPlace(const std::string& webSaveFolder) {
        const std::string end = WEB_OWN_PLACE_END;
        return webSaveFolder.size() > end.size() && webSaveFolder.compare(webSaveFolder.size() - end.size(), end.size(), end) == 0;
    }

}
