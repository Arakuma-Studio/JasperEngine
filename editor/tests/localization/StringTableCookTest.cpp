// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The export's cooked String Tables (docs/specs/game-ui-localization.md R6, R21, R27, D5, AC10,
// AC14): one .strbin per namespace and shipped language plus the manifest, the lookups of the
// cooked files matching the JSON, the export warnings, and nothing written without tables.

#include "Project.h"
#include "localization/Localization.h"
#include "localization/StringTableCook.h"
#include "localization/StringTableDocument.h"
#include "localization/StringTableEditCmd.h"
#include "localization/StringTableRuntime.h"
#include "util/ProjectChecks.h"
#include "util/TitleArtLanguage.h"

#include "TempDir.h"
#include "project/ProjectSettingsTypes.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <string>

namespace StringTableCookTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;
namespace st = jasperengine::editor::l10n;

namespace {

    bool hasWarning(const st::CookResult& result, const std::string& code) {
        return std::any_of(result.warnings.begin(), result.warnings.end(), [&](const std::string& w) { return w.rfind(code, 0) == 0; });
    }

    void makeProject(const jasperengine::test::TempDir& dir) {
        st::StringTableSet set;
        std::string error;
        ASSERT_TRUE(st::createTable(dir.path(), dir.path() / "assets" / "l10n" / "ui.stringtable", "", "en", set, error)) << error;
        ASSERT_TRUE(st::applyOps(set, st::Json::parse(R"([
            {"op": "set", "key": "menu.play", "text": "Play"},
            {"op": "set", "key": "menu.quit", "text": "Quit"},
            {"op": "set", "key": "shop.coins", "text": "{n, plural, one {# coin} other {# coins}}"},
            {"op": "add_language", "language": "de"},
            {"op": "add_language", "language": "fr"},
            {"op": "set", "key": "menu.play", "language": "de", "text": "Spielen"},
            {"op": "set", "key": "shop.coins", "language": "de", "text": "{n, plural, one {# Münze} other {# Münzen}}"},
            {"op": "set", "key": "menu.play", "language": "fr", "text": "Jouer"}])"), error)) << error;
        ASSERT_TRUE(st::commitSet(nullptr, nullptr, set, "Create", &error)) << error;
        dir.write("assets/ui/menu.html", "<button data-l10n-id=\"ui.menu.play\">Play</button><p data-l10n-id=\"ui.menu.gone\">x</p>\n");
    }

}

TEST(StringTableCook, CookedLookupMatchesJson) {
    jasperengine::test::TempDir dir;
    makeProject(dir);
    LocalizationSettings settings;
    const fs::path out = dir.path() / "export" / "assets";
    const st::CookResult result = st::cookLocalization(dir.path(), settings, out);
    ASSERT_TRUE(result.ok) << result.error;
    for (const char* file : {"l10n/manifest.json", "l10n/ui.en.strbin", "l10n/ui.de.strbin", "l10n/ui.fr.strbin"}) {
        EXPECT_TRUE(fs::exists(out / file)) << file;
    }
    EXPECT_TRUE(hasWarning(result, "W-L10N-UNTRANSLATED")) << "fr lacks two entries, de one";
    EXPECT_TRUE(hasWarning(result, "W-L10N-UNKNOWN-KEY")) << "ui.menu.gone";
    EXPECT_FALSE(hasWarning(result, "W-L10N-LANGUAGE-DROPPED"));

    // the game's lookups on the cooked files equal the editor's on the JSON, key by key
    std::string text;
    ASSERT_TRUE(ProjectChecks::readFile(out / "l10n" / "manifest.json", text));
    LocalizationManifest cooked;
    ASSERT_TRUE(LocalizationManifest::fromJson(text, cooked));
    for (auto& ns : cooked.namespaces) for (auto& [code, path] : ns.files) path = (out / path).generic_string();
    const LocalizationManifest json = st::editorManifest(settings, st::loadProjectTables(dir.path()));
    EXPECT_EQ(cooked.languages, json.languages);
    for (const char* language : {"en", "de", "fr"}) {
        for (const char* key : {"ui.menu.play", "ui.menu.quit", "ui.shop.coins"}) {
            TitleArtLanguage::resetForTesting();
            Localization::resetForTesting();
            Localization::setManifest(cooked);
            Localization::setLanguage(language);
            const std::string fromCooked = Localization::get(key, {{"n", int64_t(2)}});
            Localization::setManifest(json);
            Localization::setLanguage(language);
            EXPECT_EQ(fromCooked, Localization::get(key, {{"n", int64_t(2)}})) << language << " " << key;
        }
    }
    Localization::resetForTesting();
    TitleArtLanguage::resetForTesting();

    // a non-empty language list leaves the others out
    settings.languages = {"en", "de"};
    fs::remove_all(out);
    const st::CookResult narrowed = st::cookLocalization(dir.path(), settings, out);
    ASSERT_TRUE(narrowed.ok) << narrowed.error;
    EXPECT_FALSE(fs::exists(out / "l10n" / "ui.fr.strbin"));
    EXPECT_TRUE(hasWarning(narrowed, "W-L10N-LANGUAGE-DROPPED"));
}

// A character of a shipped language's texts that no font of the game has is an empty box: one
// warning per language, until a font with it is a Language Font, the Default Font or a font a
// scene names
TEST(StringTableCook, CharactersNoFontHasAreAWarning) {
    const auto japanese = [](const jasperengine::test::TempDir& dir) {
        dir.write("assets/l10n/ui.stringtable",
            R"({"format": "jasperengine.stringtable", "version": 1, "guid": "1", "namespace": "ui", "source_language": "en",)"
            R"( "entries": [{"key": "play", "text": "Play\u200b"}]})");
        st::StringTableSet set;
        std::string error;
        ASSERT_TRUE(st::loadSet(dir.path(), dir.path() / "assets" / "l10n" / "ui.stringtable", set, error)) << error;
        // U+3042 U+3044: hiragana, in the fixture font
        ASSERT_TRUE(st::applyOps(set, st::Json::parse(R"([{"op": "add_language", "language": "ja"},
            {"op": "set", "key": "play", "language": "ja", "text": "\u3042\u3044"}])"), error)) << error;
        ASSERT_TRUE(st::commitSet(nullptr, nullptr, set, "Translate", &error)) << error;
    };
    const auto lines = [](const st::CookResult& result) {
        std::vector<std::string> out;
        for (const std::string& w : result.warnings) if (w.rfind("W-L10N-MISSING-GLYPHS", 0) == 0) out.push_back(w);
        return out;
    };
    jasperengine::test::TempDir dir;
    ASSERT_NO_FATAL_FAILURE(japanese(dir));
    const fs::path out = dir.path() / "export" / "assets";
    LocalizationSettings settings;
    std::vector<std::string> found = lines(st::cookLocalization(dir.path(), settings, out));
    ASSERT_EQ(found.size(), 1u) << "ja alone: the engine font has the English texts\n" << ::testing::PrintToString(found);
    EXPECT_NE(found[0].find("ja: "), std::string::npos) << found[0];
    EXPECT_NE(found[0].find("(U+3042), "), std::string::npos) << found[0];
    EXPECT_NE(found[0].find("(first in \"ui.play\")"), std::string::npos) << found[0];

    // a font file nothing names is no font of the game
    fs::create_directories(dir.path() / "assets" / "fonts");
    fs::copy_file(fs::path(JASPER_TEST_REPO_DIR) / "engine" / "tests" / "core" / "titleart" / "fonts" / "Stick-Regular.ttf",
                  dir.path() / "assets" / "fonts" / "My Kana.ttf");
    EXPECT_EQ(lines(st::cookLocalization(dir.path(), settings, out)).size(), 1u);

    settings.fonts["ja"] = {"fonts/My Kana.ttf"};
    EXPECT_TRUE(lines(st::cookLocalization(dir.path(), settings, out)).empty()) << "a Language Font";
    settings.fonts.clear();
    settings.fonts["ko"] = {"fonts/My Kana.ttf"};
    EXPECT_EQ(lines(st::cookLocalization(dir.path(), settings, out)).size(), 1u) << "another language's font";
    settings.fonts.clear();
    EXPECT_TRUE(lines(st::cookLocalization(dir.path(), settings, out, 0, nullptr, "fonts/My Kana.ttf")).empty()) << "the Default Font";
    dir.write("assets/ui/menu.css", "@font-face { font-family: Kana; src: url(\"../fonts/My%20Kana.ttf\"); }\n");
    EXPECT_TRUE(lines(st::cookLocalization(dir.path(), settings, out)).empty()) << "a font a style names";
}

TEST(StringTableCook, HashCollisionIsAnExportError) {
    // two keys of one table with one hash: an export error naming both (forced: one key twice)
    jasperengine::test::TempDir dir;
    dir.write("assets/l10n/ui.stringtable",
        R"({"format": "jasperengine.stringtable", "version": 1, "guid": "1", "namespace": "ui", "source_language": "en",)"
        R"( "entries": [{"key": "a", "text": "A"}, {"key": "a", "text": "B"}]})");
    const st::CookResult result = st::cookLocalization(dir.path(), LocalizationSettings(), dir.path() / "out");
    EXPECT_FALSE(result.ok);
    EXPECT_NE(result.error.find("\"a\" and \"a\""), std::string::npos) << result.error;
}

TEST(StringTableCook, ProjectWithoutTablesWritesNothing) {
    jasperengine::test::TempDir dir;
    dir.write("assets/ui/menu.html", "<p>Hello</p>\n");
    const st::CookResult result = st::cookLocalization(dir.path(), LocalizationSettings(), dir.path() / "out");
    EXPECT_TRUE(result.ok);
    EXPECT_TRUE(result.written.empty());
    EXPECT_FALSE(fs::exists(dir.path() / "out" / "l10n"));
}

// D-15: the manifest's Default Table is the setting, else the project's only String Table (a
// dialogue's texts are a namespace too, and do not count), else none
TEST(StringTableCook, DefaultTableIsTheSettingElseTheOnlyStringTable) {
    st::ProjectTables tables;
    auto add = [&](const std::string& owner, const std::string& ns) {
        st::StringTableSet set;
        set.owner = fs::path("assets") / owner;
        set.table.ns = ns;
        set.table.sourceLanguage = "en";
        set.dialogue = fs::path(owner).extension() == ".dialogue";
        tables.sets.push_back(set);
    };
    LocalizationSettings settings;
    add("ui.stringtable", "ui");
    add("guard.dialogue", "guard");
    EXPECT_EQ(st::defaultTableOf(settings, tables), "ui");
    EXPECT_EQ(st::editorManifest(settings, tables).defaultTable, "ui");
    add("hud.stringtable", "hud");
    EXPECT_EQ(st::defaultTableOf(settings, tables), "");
    settings.defaultTable = "hud";
    EXPECT_EQ(st::editorManifest(settings, tables).defaultTable, "hud");
}

// R21a, D-15 (from S95): `check`'s tool strings finds what the export would warn about, plus the
// errors a game cannot run right with (a key twice, a bad message, a Default Table naming nothing),
// and keys Lua literals name; a bare key resolves through the Default Table as the game does
TEST(StringTableCook, CheckStringsReportsTablesAndKeys) {
    jasperengine::test::TempDir dir;
    makeProject(dir);
    dir.write("scripts/menu.lua", "local a = Localization.get(\"menu.play\")\nlocal b = Localization.has('ui.shop.nope')\n"
                                  "label:setLocalized(\"menu.missing\")\nlocal c = Localization.get(\"ui.menu.quit\")\n");
    auto codes = [](const st::StringsCheck& check, const std::string& code) {
        std::vector<std::string> out;
        for (const ProjectChecks::Finding& f : check.findings) if (f.code == code) out.push_back(f.message);
        return out;
    };
    LocalizationSettings settings;
    st::StringsCheck check = st::checkStrings(dir.path(), settings);
    EXPECT_EQ(check.tables, 1u);
    const std::vector<std::string> unknown = codes(check, "W-L10N-UNKNOWN-KEY");
    // ui.menu.gone (HTML), ui.shop.nope and menu.missing (Lua); menu.play reads the only table
    EXPECT_EQ(unknown.size(), 3u) << ::testing::PrintToString(unknown);
    EXPECT_TRUE(codes(check, "L10N-DUPLICATE-KEY").empty());

    settings.defaultTable = "nope";
    check = st::checkStrings(dir.path(), settings);
    EXPECT_EQ(codes(check, "L10N-DEFAULT-TABLE").size(), 1u);

    // a key twice and a message that does not parse, written by hand
    std::string text;
    ASSERT_TRUE(ProjectChecks::readFile(dir.path() / "assets" / "l10n" / "ui.stringtable", text));
    const size_t at = text.find("\"entries\": [");
    ASSERT_NE(at, std::string::npos);
    text.insert(at + 12, "{\"key\": \"menu.play\", \"text\": \"Again\"}, {\"key\": \"bad\", \"text\": \"{n, plural, one {x}\"}, ");
    dir.write("assets/l10n/ui.stringtable", text);
    check = st::checkStrings(dir.path(), LocalizationSettings());
    EXPECT_EQ(codes(check, "L10N-DUPLICATE-KEY").size(), 1u);
    EXPECT_EQ(codes(check, "L10N-BAD-MESSAGE").size(), 1u);
    for (const ProjectChecks::Finding& f : check.findings) EXPECT_EQ(f.tool, "strings");
}

}  // namespace StringTableCookTest_cpp
