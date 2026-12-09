// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// importStrings: a CSV or XLIFF file's translations into a table

#include "localization/StringTableDocument.h"
#include "localization/StringTableInterchange.h"

#include "TempDir.h"

#include <gtest/gtest.h>

#include <string>

namespace StringTableInterchangeTest_cpp {

using namespace jasperengine::editor;
namespace st = jasperengine::editor::l10n;

TEST(StringTableInterchange, ImportingANewLanguageHashesTheEntrysText) {
    // the 2026-12-09 nightly (run 48219691706): adding the language replaces the set, and the
    // import then read the entry it had looked up before (a use after free; an editor crash with
    // glibc's malloc perturb)
    jasperengine::test::TempDir dir;
    st::StringTableSet set;
    std::string error;
    ASSERT_TRUE(st::createTable(dir.path(), dir.path() / "assets" / "l10n" / "ui.stringtable", "", "en", set, error)) << error;
    ASSERT_TRUE(st::applyOps(set, st::Json::parse(R"([{"op": "set", "key": "menu.play", "text": "Play"},
        {"op": "set", "key": "menu.quit", "text": "Quit the game"}])"), error)) << error;

    StringsFile file;
    StringRow row;
    row.key = set.table.ns + ".menu.quit";
    row.source = "Quit the game";
    row.targets["fr"] = "Quitter le jeu";
    row.targets["de"] = "Spiel beenden";
    file.rows.push_back(row);

    int changed = 0;
    const std::vector<StringsNote> notes = st::importStrings(set, file, true, changed);
    EXPECT_TRUE(notes.empty()) << notes.front().message;
    EXPECT_EQ(changed, 2);
    for (const char* code : {"fr", "de"}) {
        ASSERT_TRUE(set.translations.count(code)) << code << " was added";
        const st::TranslationEntry& translation = set.translations.at(code).entries.at("menu.quit");
        EXPECT_EQ(translation.text, row.targets.at(code));
        EXPECT_EQ(translation.status, "translated");
        EXPECT_EQ(translation.sourceHash, st::sourceHash("Quit the game")) << code << ": the hash of the entry's text";
    }
}

}  // namespace StringTableInterchangeTest_cpp
