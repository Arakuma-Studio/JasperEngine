// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "LanguageFontCheck.h"

#include "pixelart/BitmapFont.h"
#include "util/FileUtils.h"
#include "util/FontFace.h"
#include "util/FontRegistry.h"
#include "util/ProjectChecks.h"
#include "util/StringUtils.h"
#include "util/TextShaper.h"
#include "util/TitleArtLanguage.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <utility>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    struct CheckedFont {
        std::shared_ptr<FontFace> face;
        std::shared_ptr<jasperengine::pixelart::BitmapFont> bitmap;

        bool has(uint32_t c) const { return (face && face->hasCodepoint(c)) || (bitmap && bitmap->hasGlyph(c)); }
    };

    CheckedFont openCheckedFont(const fs::path& file) {
        CheckedFont font;
        const std::string path = FileUtils::pathToGenericUtf8(file);
        if (jasperengine::pixelart::isBitmapFontPath(path)) font.bitmap = jasperengine::pixelart::BitmapFont::load(path);
        else font.face = FontFace::loadFile(path, 0, nullptr, FontFaceRasterizer::Optional);
        return font;
    }

    // the fonts a scene, a document, a style or a script names by its file name
    std::vector<CheckedFont> namedFonts(const fs::path& projectPath) {
        std::vector<std::pair<fs::path, std::string>> unnamed;
        for (const fs::path& file : ProjectChecks::findProjectFiles(projectPath, {".ttf", ".otf", ".ttc", ".woff", ".woff2", ".bitmapfont", ".fnt"}))
            unnamed.emplace_back(file, FileUtils::pathToUtf8(file.filename()));
        std::vector<CheckedFont> out;
        if (unnamed.empty()) return out;
        for (const fs::path& file : ProjectChecks::findProjectFiles(projectPath, {".scene", ".prefab", ".html", ".htm", ".rml", ".css", ".rcss", ".lua"})) {
            std::string text;
            if (!ProjectChecks::readFile(file, text)) continue;
            // a URL writes a space as %20
            for (size_t at = text.find("%20"); at != std::string::npos; at = text.find("%20", at + 1)) text.replace(at, 3, " ");
            for (size_t i = unnamed.size(); i-- > 0;) {
                if (text.find(unnamed[i].second) == std::string::npos) continue;
                out.push_back(openCheckedFont(unnamed[i].first));
                unnamed.erase(unnamed.begin() + static_cast<std::ptrdiff_t>(i));
            }
        }
        return out;
    }

}

void editor::l10n::addCharacters(LanguageCharacters& characters, const std::string& text, const std::string& key) {
    bool invalid = false;
    for (const uint32_t c : StringUtils::decodeUtf8ToCodepoints(text, invalid)) {
        if (c > 0x20 && !TextShaper::isDefaultIgnorable(c)) characters.emplace(c, key);
    }
}

std::vector<std::string> editor::l10n::languageFontWarnings(const fs::path& projectPath, const std::map<std::string, std::vector<std::string>>& fonts,
                                                            const std::string& defaultFont, const std::map<std::string, LanguageCharacters>& characters) {
    std::vector<std::string> warnings;
    const fs::path assets = projectPath / "assets";
    std::map<std::string, CheckedFont> opened;
    auto open = [&](const std::string& path) -> const CheckedFont& {
        const auto found = opened.find(path);
        return found != opened.end() ? found->second : opened.emplace(path, openCheckedFont(assets / FileUtils::pathFromUtf8(path))).first->second;
    };
    std::vector<std::string> fontLanguages;
    for (const auto& entry : fonts) fontLanguages.push_back(entry.first);
    std::vector<CheckedFont> named;
    bool namedRead = false;
    for (const auto& [language, used] : characters) {
        std::vector<CheckedFont> chain;
        // as the game picks them (Localization::getLanguageFonts)
        const std::string match = TitleArtLanguage::match(language, fontLanguages);
        if (!match.empty()) for (const std::string& path : fonts.at(match)) chain.push_back(open(path));
        if (!defaultFont.empty()) chain.push_back(open(defaultFont));
        chain.push_back({FontRegistry::getBuiltInLatin(), nullptr});
        chain.push_back({FontRegistry::getBuiltInArabic(), nullptr});
        std::vector<uint32_t> missing;
        auto lackedBy = [](const std::vector<CheckedFont>& list, uint32_t c) {
            return std::none_of(list.begin(), list.end(), [c](const CheckedFont& font) { return font.has(c); });
        };
        for (const auto& entry : used) if (lackedBy(chain, entry.first)) missing.push_back(entry.first);
        if (missing.empty()) continue;
        if (!namedRead) {
            named = namedFonts(projectPath);
            namedRead = true;
        }
        missing.erase(std::remove_if(missing.begin(), missing.end(), [&](uint32_t c) { return !lackedBy(named, c); }), missing.end());
        if (missing.empty()) continue;
        const bool one = missing.size() == 1;
        warnings.push_back("W-L10N-MISSING-GLYPHS: " + language + ": " + TextShaper::describeCodepoints(missing, 8) + (one ? " is" : " are") +
                           " in no font of the game and " + (one ? "draws as an empty box" : "draw as empty boxes") + " (first in \"" +
                           used.at(missing.front()) + "\"); add a font that has " + (one ? "it" : "them") +
                           " to Project Settings > Localization > Language Fonts for " + language);
    }
    return warnings;
}
