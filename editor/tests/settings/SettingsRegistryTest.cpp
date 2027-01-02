// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The settings registry (S25 R29, R30; AC21, AC22): every MCP key from before S25 is a wired row
// with a label and a page, an unwired row is refused, and the row-level search filters pages
// and rows.

#include "Project.h"
#include "settings/SettingsRegistry.h"
#include "settings/SettingsSearch.h"
#include "window/dialog/EditorSettingsWindow.h"
#include "window/dialog/ProjectSettingsWindow.h"
#include "window/dialog/SettingsCategoryList.h"
#include "window/EditorModal.h"
#include "texture/MaterialPbr.h"
#include "project/PlatformDefaultValues.h"
#include "terrain/TerrainQuality.h"
#include "imgui.h"

#include "support/EditorTestSupport.h"

#include <gtest/gtest.h>

#include <functional>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace jasperengine::editor {

    // the rows of the open window, as a combo writes them
    struct ProjectSettingsWindowTestAccess {
        static int& shadowTier(ProjectSettingsWindow& window, int platform) { return window.m_shadowTiers[platform]; }
        static int& atmosphere(ProjectSettingsWindow& window, int group) { return window.m_atmosphereQuality[group]; }
        static int& foliage(ProjectSettingsWindow& window, int group) { return window.m_foliageQuality[group]; }
        static int& terrainTier(ProjectSettingsWindow& window, int platform) { return window.m_terrainTiers[platform]; }
        static TitleArtProjectSettings& titleArt(ProjectSettingsWindow& window) { return window.m_titleArt; }
    };

}

namespace SettingsRegistryTest_cpp {

using namespace jasperengine::editor;
using namespace jasperengine::editor::test;

namespace {

    std::vector<std::string> fixtureKeys() {
        std::istringstream in(readText(fixture("settings/mcp-keys-before-s25.txt")));
        std::vector<std::string> keys;
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line[0] != '#') keys.push_back(line);
        }
        return keys;
    }

}

TEST(SettingsRegistry, CoversMcpKeys) {
    const SettingsRegistry& registry = SettingsRegistry::get();
    const std::vector<std::string> keys = fixtureKeys();
    ASSERT_GE(keys.size(), 100u);
    for (const std::string& key : keys) {
        const SettingRow* row = registry.find(key);
        ASSERT_NE(row, nullptr) << key;
        EXPECT_TRUE(row->mcp) << key;
        EXPECT_FALSE(row->label.empty()) << key;
        EXPECT_FALSE(row->type.empty()) << key;
        EXPECT_FALSE(row->description.empty()) << key;
        EXPECT_TRUE(row->get) << key;
        EXPECT_TRUE(row->set) << key;
        const SettingsPage* page = registry.findPage(row->page);
        ASSERT_NE(page, nullptr) << key << " on page " << row->page;
        EXPECT_EQ(page->scope, row->scope) << key;
        EXPECT_EQ(row->scope == SettingsScope::Preference, key.starts_with("preferences.")) << key;
    }
    // every row is wired, every page has rows
    std::set<std::string> pagesWithRows;
    for (const SettingRow& row : registry.rows()) {
        EXPECT_FALSE(row.label.empty()) << row.key;
        EXPECT_TRUE(row.get || row.draw || !row.mcp) << row.key;
        pagesWithRows.insert(row.page);
    }
    for (SettingsScope scope : {SettingsScope::Project, SettingsScope::Preference}) {
        for (const SettingsPage* page : registry.pages(scope)) {
            EXPECT_TRUE(pagesWithRows.count(page->name)) << page->name << " has no rows";
        }
    }
    const SettingRow* gravity = registry.find("physics.gravity");
    if (gravity) {
        EXPECT_EQ(registry.location(*gravity).rfind("Project Settings > ", 0), 0u);
    }
}

// The Preferences window draws page i with its PreferencesCategory i (EditorSettingsWindow.cpp):
// a category without its page draws its rows under the next page's title
TEST(SettingsRegistry, PreferencePagesFollowTheWindowsCategories) {
    const SettingsRegistry& registry = SettingsRegistry::get();
    std::vector<std::string> titles;
    for (const SettingsPage* page : registry.pages(SettingsScope::Preference)) titles.push_back(page->displayName());
    EXPECT_EQ(titles, (std::vector<std::string>{"General", "Code Editor", "Asset Pipeline", "Scripting", "Undo", "Lattice", "Scene View",
                                                "External Tools", "Logging", "Pixel Art", "Diagnostics", "Shader Cache", "Version Control",
                                                "Play Mode"}));
    const SettingRow* highlight = registry.find("preferences.pixel_art.agent_edit_highlight");
    ASSERT_NE(highlight, nullptr);
    EXPECT_TRUE(highlight->mcp);
    EXPECT_EQ(highlight->label, "Highlight Agent Edits");
    const SettingsPage* page = registry.findPage(highlight->page);
    ASSERT_NE(page, nullptr) << highlight->page;
    EXPECT_EQ(page->scope, SettingsScope::Preference);
    EXPECT_EQ(page->displayName(), "Pixel Art");
}

TEST(SettingsRegistry, RefusesUnwiredRows) {
    SettingsRegistry registry;
    std::string why;
    ASSERT_TRUE(registry.addPage({"Test", SettingsScope::Project, 0, "", ""}, &why)) << why;
    EXPECT_FALSE(registry.addPage({"Test", SettingsScope::Project, 1, "", ""}, &why));   // a duplicate
    EXPECT_FALSE(registry.addPage({"", SettingsScope::Project, 1, "", ""}, &why));

    SettingRow unwired;
    unwired.key = "test.unwired";
    unwired.page = "Test";
    unwired.label = "Unwired";
    EXPECT_FALSE(registry.addRow(unwired, &why));   // neither get nor draw
    EXPECT_FALSE(why.empty());

    SettingRow wired = unwired;
    wired.key = "test.wired";
    wired.get = [](SettingsContext&) { return jasperengine::editor::mcp::Json(true); };
    SettingRow noLabel = wired;
    noLabel.label.clear();
    EXPECT_FALSE(registry.addRow(noLabel, &why));
    SettingRow noPage = wired;
    noPage.page = "Nowhere";
    EXPECT_FALSE(registry.addRow(noPage, &why));
    SettingRow mcpWithoutSet = wired;
    mcpWithoutSet.mcp = true;
    EXPECT_FALSE(registry.addRow(mcpWithoutSet, &why));
    EXPECT_TRUE(registry.addRow(wired, &why)) << why;
    EXPECT_FALSE(registry.addRow(wired, &why));     // the same key twice
    EXPECT_EQ(registry.rows().size(), 1u);
}

TEST(SettingsSearch, FiltersRows) {
    const SettingsRegistry& registry = SettingsRegistry::get();
    std::set<std::string> pages;
    std::vector<const SettingRow*> rows = registry.search("vsync");
    ASSERT_FALSE(rows.empty());
    for (const SettingRow* row : rows) {
        pages.insert(row->page);
        EXPECT_NE(row->label.find("VSync"), std::string::npos) << row->key << ": " << row->label << " on " << row->page;
    }
    // Quality (Project Settings) and General (Preferences)
    ASSERT_EQ(pages.size(), 2u);
    const std::vector<const SettingsPage*> projectPages = registry.pages(SettingsScope::Project);
    const std::vector<const SettingsPage*> preferencePages = registry.pages(SettingsScope::Preference);
    std::vector<std::string> matching;
    const std::string query = "vsync";
    for (const auto* list : {&projectPages, &preferencePages}) {
        for (const SettingsPage* page : *list) {
            if (registry.pageMatches(*page, query)) matching.push_back(page->displayName());
        }
    }
    EXPECT_EQ(matching, (std::vector<std::string>{"Quality", "General"}));

    // on a page, only the matching rows are drawn; with no search, every row
    settingsui::beginPage("Quality", "vsync");
    EXPECT_TRUE(settingsui::searching());
    EXPECT_TRUE(settingsui::beginRow("quality.vsync"));
    EXPECT_FALSE(settingsui::beginRow("quality.atmosphere_quality_desktop"));
    EXPECT_TRUE(settingsui::beginRow({"quality.atmosphere_quality_desktop", "quality.vsync"}));
    settingsui::endPage();
    settingsui::beginPage("Quality", "");
    EXPECT_FALSE(settingsui::searching());
    EXPECT_TRUE(settingsui::beginRow("quality.atmosphere_quality_desktop"));
    settingsui::endPage();
    // a query naming the page itself shows all of it
    settingsui::beginPage("Quality", "quality");
    EXPECT_TRUE(settingsui::beginRow("quality.atmosphere_quality_desktop"));
    settingsui::endPage();
    // typos are forgiven in Filter mode, bare subsequences are not
    EXPECT_FALSE(registry.search("vsnyc").empty());
    EXPECT_TRUE(registry.search("qzx").empty());
}

// S98 REQ-44: each new setting is found by its Unity name, on the page that draws it
TEST(SettingsSearch, FindsTheS98Settings) {
    const SettingsRegistry& registry = SettingsRegistry::get();
    const std::vector<std::pair<std::string, std::string>> settings = {
        {"Asset Stripping", "player.asset_stripping"}, {"Always Include", "player.always_include"},
        {"Exclude From Build", "player.exclude_from_build"}, {"Debug Package Suffix", "android.debug_package_suffix"},
        {"Material Creation Mode", "mesh.material_creation_mode"},
        // S94 F51: Unity's Preserve Hierarchy (off) finds the Collapse Single Root default
        {"Collapse Single Root", "mesh.collapse_single_root"}, {"preserve hierarchy unity", "mesh.collapse_single_root"}};
    for (const auto& [label, key] : settings) {
        bool found = false;
        for (const SettingRow* row : registry.search(label)) found = found || row->key == key;
        EXPECT_TRUE(found) << label << " does not find " << key;
    }
    const SettingRow* materials = registry.find("mesh.material_creation_mode");
    ASSERT_NE(materials, nullptr);
    EXPECT_EQ(materials->page, "Mesh");
    EXPECT_EQ(materials->label, "Material Creation Mode");
    EXPECT_TRUE(materials->mcp && materials->get && materials->set);
}

// Preferences > Scene View > Two-Finger Drag: found by the words a trackpad user types, set over MCP
TEST(SettingsSearch, FindsTheTwoFingerDragPreference) {
    const SettingsRegistry& registry = SettingsRegistry::get();
    for (const char* query : {"trackpad", "Two-Finger Drag", "pinch"}) {
        bool found = false;
        for (const SettingRow* row : registry.search(query)) found = found || row->key == "preferences.scene_view.two_finger_drag";
        EXPECT_TRUE(found) << query;
    }
    const SettingRow* row = registry.find("preferences.scene_view.two_finger_drag");
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->page, "Scene View");
    EXPECT_EQ(row->scope, SettingsScope::Preference);
    EXPECT_TRUE(row->mcp && row->get && row->set);
    EXPECT_EQ(row->values, (std::vector<std::string>{"pan", "zoom"}));
    SettingsContext context;
    EXPECT_EQ(row->get(context), mcp::Json("pan")) << "the default pans";
    std::string error;
    EXPECT_TRUE(row->set(context, mcp::Json("zoom"), false, error)) << error;
    EXPECT_FALSE(row->set(context, mcp::Json("orbit"), false, error));
    EXPECT_NE(error.find("pan or zoom"), std::string::npos) << error;
}


namespace {

    // The two windows on an ImGui context of their own, without a display or a GPU
    struct SettingsUi {
        ImGuiContext* previous = ImGui::GetCurrentContext();
        ImGuiContext* context = ImGui::CreateContext();
        std::set<std::string> unregistered;  // rows drawn without a beginRow of their own: Debug builds assert on them

        explicit SettingsUi(ImVec2 screen) {
            ImGui::SetCurrentContext(context);
            ImGuiIO& io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.DisplaySize = screen;
            io.DeltaTime = 1.0f / 60.0f;
            unsigned char* pixels;
            int width, height;
            io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
            EditorModal::reset();
        }
        ~SettingsUi() {
            settingsui::recordRows(nullptr);
            ImGui::DestroyContext(context);
            ImGui::SetCurrentContext(previous);
            EditorModal::reset();
        }
        void frame(const std::function<void()>& draw) {
            ImGui::NewFrame();
            draw();
            EditorModal::endFrame();
            ImGui::EndFrame();
        }
        // the keys of the rows drawn while `draw` runs a few frames (a tab shows the frame after it is chosen)
        std::set<std::string> rows(const std::function<void()>& draw) {
            std::set<std::string> drawn;
            settingsui::recordRows(&drawn, &unregistered);
            for (int i = 0; i < 3; i++) frame(draw);
            settingsui::recordRows(nullptr);
            return drawn;
        }
    };

}

// Every registered setting is on its page: a search for it, as the Search palette and the windows'
// field do, never opens a page without it (the Voxels page and six Preferences were empty)
TEST(SettingsRegistry, EveryRowIsDrawnOnItsPage) {
    ensureEngine();
    for (const ImVec2 screen : {ImVec2(1280, 720), ImVec2(420, 640)}) {
        SettingsUi ui(screen);
        Project project;
        ProjectSettingsWindow projectSettings;
        EditorSettingsWindow preferences;
        projectSettings.open(&project);
        preferences.open(&project);
        std::vector<std::string> missing;
        for (const SettingRow& row : SettingsRegistry::get().rows()) {
            const bool preference = row.scope == SettingsScope::Preference;
            const std::set<std::string> drawn = ui.rows([&]() {
                if (preference) {
                    preferences.showPage(row.page, row.key.c_str());
                    preferences.show();
                } else {
                    projectSettings.showPage(row.page, row.key.c_str());
                    projectSettings.show();
                }
            });
            if (!drawn.count(row.key)) missing.push_back(row.key + " (" + SettingsRegistry::get().location(row) + ")");
        }
        std::string list;
        for (const std::string& row : missing) list += "\n  " + row;
        EXPECT_TRUE(missing.empty()) << missing.size() << " settings are registered on a page that does not draw them:" << list;
        std::string without;
        for (const std::string& row : ui.unregistered) without += "\n  " + row;
        EXPECT_TRUE(ui.unregistered.empty()) << ui.unregistered.size() << " rows are drawn without a settingsui::beginRow of their own:" << without;
    }
}

// The per-platform rows show one platform's tab at a time, and a search looks in all of them
TEST(SettingsRegistry, PlatformRowsFollowTheirTab) {
    ensureEngine();
    SettingsUi ui(ImVec2(1280, 720));
    Project project;
    ProjectSettingsWindow window;
    window.open(&project);
    auto drawn = [&](const char* page, const char* search) {
        return ui.rows([&]() {
            window.showPage(page, search);
            window.show();
        });
    };
    std::set<std::string> rows = drawn("Mesh", "");
    int platforms = 0;
    for (const char* platform : {"desktop", "mobile", "web"}) platforms += (int)rows.count(std::string("mesh.defaults.") + platform + ".optimize_mesh");
    EXPECT_EQ(platforms, 1);
    EXPECT_TRUE(rows.count("mesh.cache_size_mb")) << "a row of no platform always shows";
    rows = drawn("Mesh", "optimize mesh");
    for (const char* platform : {"desktop", "mobile", "web"})
        EXPECT_TRUE(rows.count(std::string("mesh.defaults.") + platform + ".optimize_mesh")) << platform;
    // the Search palette's jump picks the tab
    settingsui::requestReveal("mesh.defaults.web.optimize_mesh");
    rows = drawn("Mesh", "");
    EXPECT_TRUE(rows.count("mesh.defaults.web.optimize_mesh"));
}

// Show Setting of a notice and the Search palette open the window at the row, wherever on its page it is
TEST(SettingsRegistry, ARevealedRowIsInViewAsTheWindowOpens) {
    ensureEngine();
    for (const char* key : {"player.product_name", "player.async_loading", "player.crash.log_tail",
                            "graphics.canvas_width", "graphics.dynamic_batching", "materials.qa.dielectric_outside_percent"}) {
        SCOPED_TRACE(key);
        const SettingRow* row = SettingsRegistry::get().find(key);
        ASSERT_NE(row, nullptr);
        // a window nobody opened before: its first frames lay the page out
        SettingsUi ui(ImVec2(1600, 900));
        Project project;
        ProjectSettingsWindow window;
        window.open(&project, row->page.c_str());
        settingsui::requestReveal(key);
        for (int i = 0; i < 6; i++) ui.frame([&]() { window.show(); });
        const std::optional<float> at = settingsui::revealedRowAt();
        ASSERT_TRUE(at.has_value());
        EXPECT_GE(*at, 0.0f);
        EXPECT_LT(*at, 0.95f);
    }
}

// The page list needs room beside the page and lines under it
TEST(SettingsRegistry, TheWindowDropsItsPageListWithoutRoom) {
    using settingsui::Frame;
    const float em = 15.0f;
    EXPECT_EQ(settingsui::frameFor(ImVec2(950, 600), em), Frame::List);
    EXPECT_EQ(settingsui::frameFor(ImVec2(600, 600), em), Frame::Compact) << "half a screen";
    EXPECT_EQ(settingsui::frameFor(ImVec2(950, 300), em), Frame::Compact) << "a short one";
    EXPECT_EQ(settingsui::frameFor(ImVec2(1250, 650), em * 2.0f), Frame::Compact) << "1280x720 at 200%";
}

// Mobile PBR Tier is what a phone or browser simulated in Play draws with, not only an export's
TEST(SettingsRegistry, MobilePbrTierReachesTheEditorsMaterials) {
    using jasperengine::MaterialPbr;
    using jasperengine::PbrTier;
    const SettingRow* row = SettingsRegistry::get().find("graphics.mobile_pbr_tier");
    ASSERT_NE(row, nullptr);
    Project project;
    SettingsContext ctx;
    ctx.projectPtr = &project;
    std::string error;
    ASSERT_TRUE(row->set(ctx, mcp::Json("full"), true, error)) << error;
    EXPECT_EQ(MaterialPbr::getMobileTier(), PbrTier::FULL);
    ASSERT_TRUE(row->set(ctx, mcp::Json("reduced"), true, error)) << error;
    EXPECT_EQ(MaterialPbr::getMobileTier(), PbrTier::REDUCED);
}

// Platform Defaults moves the quality rows at once, also of the open window: a row edited there and not applied yet
// keeps its edit (red before: every row was read again, and the edit was gone without a word)
TEST(SettingsRegistry, PlatformDefaultsKeepTheRowsBeingEdited) {
    using namespace jasperengine;
    using Rows = ProjectSettingsWindowTestAccess;
    ensureEngine();
    SettingsUi ui(ImVec2(1280, 720));
    Project project;
    PlatformDefaultValues::defaults(PlatformDefaultsMode::PER_PLATFORM).apply(project);
    ProjectSettingsWindow window;
    window.open(&project);
    const int web = static_cast<int>(Platform::Web), android = static_cast<int>(Platform::Android);
    Rows::shadowTier(window, web) = static_cast<int>(ShadowTier::ULTRA);
    Rows::atmosphere(window, 0) = static_cast<int>(AtmosphereQuality::OFF);
    Rows::foliage(window, 1) = static_cast<int>(FoliageQuality::LOW);
    Rows::terrainTier(window, web) = static_cast<int>(terraincore::TerrainQuality::LOW);
    *Rows::titleArt(window).realtime3DQuality.find("linux") = "low";

    const PlatformDefaultValues equal = PlatformDefaultValues::defaults(PlatformDefaultsMode::EQUAL);
    equal.apply(project);
    const auto show = [&]() {
        ui.frame([&]() {
            window.showPage("Quality");
            window.show();
        });
    };
    show();
    EXPECT_EQ(Rows::shadowTier(window, web), static_cast<int>(ShadowTier::ULTRA));
    EXPECT_EQ(Rows::atmosphere(window, 0), static_cast<int>(AtmosphereQuality::OFF));
    EXPECT_EQ(Rows::foliage(window, 1), static_cast<int>(FoliageQuality::LOW));
    EXPECT_EQ(Rows::terrainTier(window, web), static_cast<int>(terraincore::TerrainQuality::LOW));
    EXPECT_EQ(Rows::titleArt(window).realtime3DQuality.of("linux"), "low");
    // the others show what the project has now: OK writes no old value back
    EXPECT_EQ(Rows::shadowTier(window, android), static_cast<int>(equal.shadowTiers[android]));
    EXPECT_EQ(Rows::atmosphere(window, 1), static_cast<int>(equal.atmosphereQuality[1]));
    EXPECT_EQ(Rows::foliage(window, 2), static_cast<int>(equal.foliageQuality[2]));
    EXPECT_EQ(Rows::terrainTier(window, android), static_cast<int>(equal.terrainQuality[android]));
    EXPECT_EQ(Rows::titleArt(window).realtime3DQuality.of("android"), equal.realtime3DQuality.of("android"));

    // opened again, it shows the project's
    window.open(&project);
    EXPECT_EQ(Rows::shadowTier(window, web), static_cast<int>(equal.shadowTiers[web]));
}

}  // namespace SettingsRegistryTest_cpp
