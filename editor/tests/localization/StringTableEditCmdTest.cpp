// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// String Table edits as undo steps (docs/specs/game-ui-localization.md R28, R41, AC6): one step per
// edit over the table and its translations, a rename that moves the translations and lists the
// references it did not rewrite, and an owner moved with its translations.

#include "Project.h"
#include "asset/AssetOps.h"
#include "command/CommandHistory.h"
#include "localization/StringTableDocument.h"
#include "localization/StringTableEditCmd.h"
#include "localization/StringTableInterchange.h"
#include "util/ProjectChecks.h"

#include "TempDir.h"
#include "support/TestTempDir.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>

namespace StringTableEditCmdTest_cpp {

using namespace jasperengine::editor;
namespace fs = std::filesystem;
namespace st = jasperengine::editor::l10n;

namespace {

    std::string fileText(const fs::path& path) {
        std::string text;
        ProjectChecks::readFile(path, text);
        return text;
    }

    // a table with a de translation, written
    st::StringTableSet makeTable(const jasperengine::test::TempDir& dir) {
        st::StringTableSet set;
        std::string error;
        EXPECT_TRUE(st::createTable(dir.path(), dir.path() / "assets" / "l10n" / "ui.stringtable", "", "en", set, error)) << error;
        EXPECT_TRUE(st::applyOps(set, st::Json::parse(R"([{"op": "set", "key": "menu.play", "text": "Play"},
            {"op": "add_language", "language": "de"}, {"op": "set", "key": "menu.play", "language": "de", "text": "Spielen"}])"), error)) << error;
        EXPECT_TRUE(st::commitSet(nullptr, nullptr, set, "Create String Table ui", &error)) << error;
        return set;
    }

}

TEST(StringTableEditCmd, EachWindowEditIsOneUndoStep) {
    jasperengine::test::TempDir dir;
    const st::StringTableSet created = makeTable(dir);
    const fs::path de = st::translationPathFor(created.owner, "de");
    ASSERT_TRUE(fs::exists(de));
    const std::string tableBefore = fileText(created.owner);
    const std::string deBefore = fileText(de);

    // a source edit changes both files (the translation turns needs_review): one command
    st::StringTableSet edited = created;
    std::string error;
    ASSERT_TRUE(st::applyOps(edited, st::Json::parse(R"([{"op": "set", "key": "menu.play", "text": "Start"}])"), error)) << error;
    std::vector<StringTableEditCmd::FileChange> changes;
    for (const auto& [path, text] : edited.files()) changes.push_back({path, fileText(path), text});
    StringTableEditCmd command(changes, "Edit String Table ui");
    ASSERT_TRUE(command.execute());
    EXPECT_NE(fileText(created.owner), tableBefore);
    EXPECT_NE(fileText(de).find("needs_review"), std::string::npos);
    command.undo();
    EXPECT_EQ(fileText(created.owner), tableBefore);
    EXPECT_EQ(fileText(de), deBefore);

    // a typing session is one step: the first befores, the last afters (the history merges the newer
    // command with the one before it)
    StringTableEditCmd first({{created.owner, tableBefore, std::string("A")}}, "Edit Cell", "cell:ui:menu.play:en");
    StringTableEditCmd second({{created.owner, std::string("A"), std::string("AB")}}, "Edit Cell", "cell:ui:menu.play:en");
    ASSERT_TRUE(first.execute());
    ASSERT_TRUE(second.execute());
    ASSERT_TRUE(second.mergeWith(&first));
    second.undo();
    EXPECT_EQ(fileText(created.owner), tableBefore);
    EXPECT_TRUE(second.execute());
    EXPECT_EQ(fileText(created.owner), "AB");
    StringTableEditCmd other({{created.owner, tableBefore, std::string("C")}}, "Edit Cell", "cell:ui:menu.quit:en");
    EXPECT_FALSE(first.mergeWith(&other));
}

// The window writes at every key: a source text's first key changes the translations too (they need a
// review), a translation's only its own file
TEST(StringTableEditCmd, TypingInACellKeepsEveryKey) {
    for (const std::string language : {"", "de"}) {
        SCOPED_TRACE(language.empty() ? "source text" : "translation");
        jasperengine::test::TempDir dir;
        st::StringTableSet table = makeTable(dir);
        const fs::path file = language.empty() ? table.owner : st::translationPathFor(table.owner, language);
        Project project;
        CommandHistory* history = project.getProjectCommandHistory();
        const std::string original = fileText(file);
        std::string error, typed;
        for (const char* text : {"S", "St", "Sta", "Star"}) {
            st::Json op = {{"op", "set"}, {"key", "menu.play"}, {"text", text}};
            if (!language.empty()) op["language"] = language;
            st::StringTableSet after = table;
            ASSERT_TRUE(st::applyOps(after, st::Json::array({op}), error)) << error;
            ASSERT_TRUE(st::commitSet(&project, &table, after, "Edit ui.menu.play", &error, "cell:ui:menu.play:1")) << error;
            table = after;
            typed = after.files().at(file);
            EXPECT_EQ(fileText(file), typed) << "after typing " << text;
        }
        ASSERT_TRUE(history->undo());
        EXPECT_EQ(fileText(file), original);
        EXPECT_FALSE(history->canUndo()) << "the typing is one step";
        ASSERT_TRUE(history->redo());
        EXPECT_EQ(fileText(file), typed);
    }
}

// #1639: the window's copy of a table is as old as its last read; another program changes the files meanwhile
TEST(StringTableEditCmd, AnEditKeepsWhatAnotherProgramChanged) {
    jasperengine::test::TempDir dir;
    st::StringTableSet shown = makeTable(dir);
    const fs::path de = st::translationPathFor(shown.owner, "de");
    const auto setText = [](const std::string& key, const std::string& language, const std::string& text) {
        return [=](st::StringTableSet& set, std::string& why) {
            st::Json op = {{"op", "set"}, {"key", key}, {"text", text}};
            if (!language.empty()) op["language"] = language;
            return st::applyOps(set, st::Json::array({op}), why);
        };
    };
    // a pull: an entry more, the translation done again and a language more
    std::string error;
    st::StringTableSet pulled = shown;
    ASSERT_TRUE(st::applyOps(pulled, st::Json::parse(R"([{"op": "set", "key": "menu.quit", "text": "Quit"},
        {"op": "set", "key": "menu.play", "language": "de", "text": "Los"}, {"op": "add_language", "language": "fr"},
        {"op": "set", "key": "menu.play", "language": "fr", "text": "Jouer"}])"), error)) << error;
    for (const auto& [path, text] : pulled.files()) jasperengine::test::TestTempDir::write(path, text);
    const std::string pulledDe = fileText(de), pulledFr = fileText(st::translationPathFor(shown.owner, "fr"));

    ASSERT_TRUE(st::editSet(nullptr, shown, setText("menu.back", "", "Back"), "Edit", &error)) << error;
    EXPECT_NE(shown.table.find("menu.back"), nullptr);
    EXPECT_NE(shown.table.find("menu.quit"), nullptr) << "the pulled entry went";
    EXPECT_EQ(fileText(de), pulledDe) << "the pulled translation went";
    EXPECT_EQ(fileText(st::translationPathFor(shown.owner, "fr")), pulledFr) << "the pulled language went";

    // a deleted table is not brought back
    fs::remove(shown.owner);
    EXPECT_FALSE(st::editSet(nullptr, shown, setText("menu.back", "", "Return"), "Edit", &error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(fs::exists(shown.owner));

    // one undo of a typing session must not take a change from between its steps along
    StringTableEditCmd first({{de, std::string("A"), std::string("B")}}, "Edit Cell", "cell:ui:menu.play:de");
    StringTableEditCmd second({{de, std::string("theirs"), std::string("BC")}}, "Edit Cell", "cell:ui:menu.play:de");
    EXPECT_FALSE(second.mergeWith(&first));
}

TEST(StringTableEditCmd, RenameMovesTranslationsAndListsReferences) {
    jasperengine::test::TempDir dir;
    const st::StringTableSet created = makeTable(dir);
    dir.write("assets/ui/menu.html", "<button data-l10n-id=\"ui.menu.play\">Play</button>\n");
    dir.write("assets/scripts/menu.lua", "local t = Localization.get(\"ui.menu.play\")\n");
    st::StringTableSet renamed = created;
    std::string error;
    ASSERT_TRUE(st::applyOps(renamed, st::Json::parse(R"([{"op": "rename", "key": "menu.play", "to": "menu.start"}])"), error)) << error;
    EXPECT_NE(renamed.table.find("menu.start"), nullptr);
    EXPECT_EQ(renamed.translations.at("de").entries.count("menu.start"), 1u);
    EXPECT_EQ(renamed.translations.at("de").entries.count("menu.play"), 0u);
    const std::vector<st::KeyReference> references = st::findReferences(dir.path(), "ui.menu.play");
    ASSERT_EQ(references.size(), 2u);
    EXPECT_EQ(references[0].line, 1);
    EXPECT_TRUE((references[0].kind == "html" && references[1].kind == "script") || (references[0].kind == "script" && references[1].kind == "html"));
}

TEST(StringTableEditCmd, MovingTheOwnerMovesItsTranslations) {
    jasperengine::test::TempDir dir;
    const st::StringTableSet created = makeTable(dir);
    const fs::path to = dir.path() / "assets" / "text" / "menu.stringtable";
    const auto pairs = AssetOps::withCompanions(created.owner, to);
    bool movesTranslation = false;
    for (const auto& [from, target] : pairs) {
        if (from == st::translationPathFor(created.owner, "de")) {
            movesTranslation = true;
            EXPECT_EQ(target, st::translationPathFor(to, "de"));
        }
    }
    EXPECT_TRUE(movesTranslation);
}

TEST(StringTableEditCmd, ExtractToTableIsOneUndoStepOverBothFiles) {
    jasperengine::test::TempDir dir;
    const st::StringTableSet created = makeTable(dir);
    const fs::path html = dir.write("assets/ui/menu.html", "<div>\n  <button id=\"options\">Options</button>\n  <p>Keyed</p>\n</div>\n");
    const std::string htmlBefore = fileText(html);
    const std::string tableBefore = fileText(created.owner);

    st::StringTableSet after = created;
    std::string edited = htmlBefore;
    std::string key;
    std::string error;
    ASSERT_TRUE(st::extractText(after, edited, "Options", key, error)) << error;
    EXPECT_EQ(key, "ui.text.options");
    EXPECT_NE(edited.find("<button id=\"options\" data-l10n-id=\"ui.text.options\">Options</button>"), std::string::npos) << edited;
    ASSERT_NE(after.table.find("text.options"), nullptr);
    EXPECT_EQ(after.table.find("text.options")->text, "Options");

    std::vector<StringTableEditCmd::FileChange> changes = {{created.owner, tableBefore, after.files().at(created.owner)}, {html, htmlBefore, edited}};
    StringTableEditCmd command(changes, "Extract to Table " + key);
    ASSERT_TRUE(command.execute());
    EXPECT_NE(fileText(created.owner).find("text.options"), std::string::npos);
    EXPECT_NE(fileText(html).find("data-l10n-id"), std::string::npos);
    command.undo();
    EXPECT_EQ(fileText(created.owner), tableBefore) << "one step: the table back";
    EXPECT_EQ(fileText(html), htmlBefore) << "and the document back";

    // text that is not the whole text of an element, and an element already keyed, are refused
    st::StringTableSet again = after;
    std::string keyed = edited;
    EXPECT_FALSE(st::extractText(again, keyed, "Options", key, error));
    EXPECT_NE(error.find("data-l10n-id"), std::string::npos) << error;
    std::string partial = htmlBefore;
    EXPECT_FALSE(st::extractText(again, partial, "Opt", key, error));
}

}  // namespace StringTableEditCmdTest_cpp
