// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Contract (docs/localization.md, Fonts and Export)
// - Which characters of a language's texts no font of the game draws, as the export's warning
//   W-L10N-MISSING-GLYPHS (one per language, never blocking): each is an empty box in the game.
// - A language's fonts, as a Text and an HTML document find them: its Language Fonts, the Default
//   Font and the fonts compiled into the engine. A character those lack is looked up in the fonts
//   the project's scenes, documents, styles and scripts name (a Text's own font), read only then.
// - Thread-safety: reads files; no editor state but the arguments.

#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace jasperengine::editor::l10n {

    // a language's characters, each with the first key whose text has it
    using LanguageCharacters = std::map<uint32_t, std::string>;

    void addCharacters(LanguageCharacters& characters, const std::string& text, const std::string& key);

    // `fonts`: localization.fonts (assets-relative paths per language); `defaultFont`: ui.default_font
    // (assets-relative, "" none). One line per language with a character no font has
    std::vector<std::string> languageFontWarnings(const std::filesystem::path& projectPath, const std::map<std::string, std::vector<std::string>>& fonts,
                                                  const std::string& defaultFont, const std::map<std::string, LanguageCharacters>& characters);

}
