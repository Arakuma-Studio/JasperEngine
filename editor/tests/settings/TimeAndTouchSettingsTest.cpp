// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// S95 REQ-12, REQ-13: Project Settings > Time (time.fixed_timestep, time.maximum_delta_time, and
// #574's time.smooth_start_frames) and
// Input > Simulate Touch From Mouse (input.simulate_touch_from_mouse) as rows, in project.yaml
// (omitted at their defaults, so old projects load as before) and in every build's game.json, which
// player::runGame applies before the first scene. Scripting > Shared Script Modules (#565) goes the
// same way, and so does Input > Mouse Delta, whose missing field keeps an old project as it was.

#include "cook/GameConfig.h"
#include "Project.h"
#include "Stream.h"
#include "Workspace.h"
#include "player/PlayerConfig.h"
#include "settings/SettingsRegistry.h"
#include "project/ProjectSettings.h"

#include <gtest/gtest.h>

#include <string>

namespace TimeAndTouchSettingsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

TEST(TimeAndTouchSettings, RowsValidateAndSet){
    Project project;
    SettingsContext ctx;
    ctx.projectPtr = &project;
    std::string error;

    const SettingRow* fixed = SettingsRegistry::get().find("time.fixed_timestep");
    const SettingRow* maximum = SettingsRegistry::get().find("time.maximum_delta_time");
    const SettingRow* touch = SettingsRegistry::get().find("input.simulate_touch_from_mouse");
    ASSERT_NE(fixed, nullptr);
    ASSERT_NE(maximum, nullptr);
    ASSERT_NE(touch, nullptr);

    EXPECT_EQ(fixed->get(ctx), mcp::Json(1.0 / 60.0));
    EXPECT_EQ(maximum->get(ctx), mcp::Json(0.25));
    EXPECT_EQ(touch->get(ctx), mcp::Json(false));

    ASSERT_TRUE(fixed->set(ctx, mcp::Json(0.02), true, error)) << error;
    ASSERT_TRUE(maximum->set(ctx, mcp::Json(0.1), true, error)) << error;
    ASSERT_TRUE(touch->set(ctx, mcp::Json(true), true, error)) << error;
    EXPECT_EQ(project.settings().getFixedTimestep(), 0.02);
    EXPECT_EQ(project.settings().getMaximumDeltaTime(), 0.1);
    EXPECT_TRUE(project.settings().isSimulateTouchFromMouse());

    EXPECT_FALSE(fixed->set(ctx, mcp::Json(0), true, error)) << "a zero step";
    EXPECT_FALSE(fixed->set(ctx, mcp::Json("fast"), true, error));
    EXPECT_FALSE(maximum->set(ctx, mcp::Json(-1), true, error));
    EXPECT_EQ(project.settings().getFixedTimestep(), 0.02) << "a refused value changes nothing";

    const SettingRow* smooth = SettingsRegistry::get().find("time.smooth_start_frames");
    ASSERT_NE(smooth, nullptr);
    EXPECT_EQ(smooth->get(ctx), mcp::Json(0)) << "off by default";
    ASSERT_TRUE(smooth->set(ctx, mcp::Json(5), true, error)) << error;
    EXPECT_EQ(project.settings().getSmoothStartFrames(), 5);
    EXPECT_FALSE(smooth->set(ctx, mcp::Json(-1), true, error));
    EXPECT_FALSE(smooth->set(ctx, mcp::Json(2.5), true, error)) << "whole frames";
    EXPECT_FALSE(smooth->set(ctx, mcp::Json(ProjectSettings::maxSmoothStartFrames + 1), true, error));
    EXPECT_EQ(project.settings().getSmoothStartFrames(), 5);

    const SettingRow* drag = SettingsRegistry::get().find("input.drag_threshold");
    ASSERT_NE(drag, nullptr);
    EXPECT_EQ(drag->get(ctx), mcp::Json(0.0)) << "a project without the key measures in UI units";
    ASSERT_TRUE(drag->set(ctx, mcp::Json(1.3), true, error)) << error;
    EXPECT_EQ(drag->get(ctx), mcp::Json(1.3)) << "read back as written";
    EXPECT_FALSE(drag->set(ctx, mcp::Json(-1), true, error));
    EXPECT_FALSE(drag->set(ctx, mcp::Json(21), true, error));
    const SettingRow* linuxTouch = SettingsRegistry::get().find("input.linux_touch");
    ASSERT_NE(linuxTouch, nullptr);
    EXPECT_EQ(linuxTouch->get(ctx), mcp::Json("not_chosen"));
    ASSERT_TRUE(linuxTouch->set(ctx, mcp::Json("touches"), true, error)) << error;
    EXPECT_EQ(linuxTouch->get(ctx), mcp::Json("touches"));
    EXPECT_FALSE(linuxTouch->set(ctx, mcp::Json(true), true, error));
}

TEST(TimeAndTouchSettings, RoundTripAndOldProjectsKeepTheDefaults){
    Project project;
    const YAML::Node defaults = Stream::encodeProject(&project);
    EXPECT_FALSE(defaults["time"]) << "a default writes nothing: old files stay as they were";
    EXPECT_FALSE(defaults["simulateTouchFromMouse"]);
    EXPECT_FALSE(defaults["dragThreshold"]);
    EXPECT_FALSE(defaults["linuxTouch"]);

    project.settings().setFixedTimestep(1.0 / 120.0);
    project.settings().setMaximumDeltaTime(0.1);
    project.settings().setSimulateTouchFromMouse(true);
    project.settings().setSmoothStartFrames(4);
    project.settings().setDragThreshold(1.3f);
    project.settings().setLinuxTouch(LinuxTouch::MouseClick);
    const std::string yaml = YAML::Dump(Stream::encodeProject(&project));

    Project loaded;
    Stream::decodeProject(&loaded, YAML::Load(yaml), Workspace());
    EXPECT_EQ(loaded.settings().getFixedTimestep(), 1.0 / 120.0) << yaml;
    EXPECT_EQ(loaded.settings().getMaximumDeltaTime(), 0.1);
    EXPECT_TRUE(loaded.settings().isSimulateTouchFromMouse());
    EXPECT_EQ(loaded.settings().getSmoothStartFrames(), 4);
    EXPECT_EQ(loaded.settings().getDragThreshold(), 1.3f) << yaml;
    EXPECT_EQ(loaded.settings().getLinuxTouch(), LinuxTouch::MouseClick) << yaml;

    Project old;
    Stream::decodeProject(&old, YAML::Load("name: Old\n"), Workspace());
    EXPECT_EQ(old.settings().getFixedTimestep(), ProjectSettings::defaultFixedTimestep);
    EXPECT_EQ(old.settings().getMaximumDeltaTime(), ProjectSettings::defaultMaximumDeltaTime);
    EXPECT_FALSE(old.settings().isSimulateTouchFromMouse());
    EXPECT_EQ(old.settings().getDragThreshold(), 0.0f) << "an old project's fingers keep their numbers";
    EXPECT_FALSE(old.settings().isDragThresholdChosen());
    old.settings().setDragThreshold(0.0f);
    Project off;
    Stream::decodeProject(&off, Stream::encodeProject(&old), Workspace());
    EXPECT_TRUE(off.settings().isDragThresholdChosen()) << "Off that somebody chose is told from a project that never chose";
    EXPECT_EQ(off.settings().getDragThreshold(), 0.0f);
    EXPECT_EQ(old.settings().getLinuxTouch(), LinuxTouch::NotChosen) << "an old project's fingers stay mouse clicks";
    EXPECT_EQ(old.settings().getSmoothStartFrames(), 0) << "an old project has no smooth start";

    // a hand-edited step the engine refuses: the default
    Project bad;
    Stream::decodeProject(&bad, YAML::Load("name: Bad\ntime:\n  fixedTimestep: 0\n"), Workspace());
    EXPECT_EQ(bad.settings().getFixedTimestep(), ProjectSettings::defaultFixedTimestep);
    Project badFrames;
    Stream::decodeProject(&badFrames, YAML::Load("name: Bad\ntime:\n  smoothStartFrames: -3\n"), Workspace());
    EXPECT_EQ(badFrames.settings().getSmoothStartFrames(), 0);
}

TEST(TimeAndTouchSettings, ReachTheGames){
    // a prebuilt player reads them from game.json
    player::PlayerConfig game;
    EXPECT_FALSE(game.toJson().contains("time")) << "a game at the defaults keeps its file";
    game.fixedTimestep = 1.0 / 50.0;
    game.maximumDeltaTime = 0.1;
    game.simulateTouchFromMouse = true;
    game.smoothStartFrames = 6;
    game.dragThreshold = 1.3f;
    player::PlayerConfig read;
    std::string error;
    ASSERT_TRUE(player::PlayerConfig::fromJson(game.toJson(), read, error)) << error;
    EXPECT_EQ(read.fixedTimestep, 1.0 / 50.0);
    EXPECT_EQ(read.maximumDeltaTime, 0.1);
    EXPECT_TRUE(read.simulateTouchFromMouse);
    EXPECT_EQ(read.smoothStartFrames, 6);
    EXPECT_EQ(read.dragThreshold, 1.3f);
    player::PlayerConfig onlySmooth;
    onlySmooth.smoothStartFrames = 2;
    EXPECT_TRUE(onlySmooth.toJson().contains("time")) << "the smooth start alone is written";
    ASSERT_TRUE(player::PlayerConfig::fromJson(player::PlayerConfig().toJson(), read, error)) << error;
    EXPECT_EQ(read.smoothStartFrames, 0);
    EXPECT_EQ(read.fixedTimestep, 1.0 / 60.0);
    EXPECT_FALSE(read.simulateTouchFromMouse);

    // every build's game.json carries them (S98: a Compile build's runGame reads it too and
    // applies them before the first scene); at the defaults it writes nothing
    Project project;
    editor::cook::GameConfigTarget target;
    target.fallbackName = "game";
    EXPECT_FALSE(editor::cook::makeGameConfig(project, target).toJson().contains("time"));
    EXPECT_FALSE(editor::cook::makeGameConfig(project, target).linuxTouch) << "chosen by nobody";
    project.settings().setLinuxTouch(LinuxTouch::MouseClick);
    EXPECT_FALSE(editor::cook::makeGameConfig(project, target).linuxTouch);
    project.settings().setLinuxTouch(LinuxTouch::Touches);
    project.settings().setFixedTimestep(1.0 / 120.0);
    project.settings().setMaximumDeltaTime(0.1);
    project.settings().setSimulateTouchFromMouse(true);
    project.settings().setSmoothStartFrames(3);
    project.settings().setDragThreshold(2.0f);
    const player::PlayerConfig built = editor::cook::makeGameConfig(project, target);
    ASSERT_TRUE(player::PlayerConfig::fromJson(built.toJson(), read, error)) << error;
    EXPECT_EQ(read.fixedTimestep, 1.0 / 120.0) << "every digit of the double";
    EXPECT_EQ(read.maximumDeltaTime, 0.1);
    EXPECT_TRUE(read.simulateTouchFromMouse);
    EXPECT_EQ(read.smoothStartFrames, 3);
    EXPECT_EQ(read.dragThreshold, 2.0f);
    EXPECT_TRUE(read.linuxTouch);
}

TEST(TimeAndTouchSettings, MouseDeltaRowFileAndGames){
    Project project;
    SettingsContext ctx;
    ctx.projectPtr = &project;
    std::string error;
    const SettingRow* row = SettingsRegistry::get().find("input.mouse_delta");
    ASSERT_NE(row, nullptr);

    // a file without the field is older than it: Canvas Units, and saving it adds nothing
    Project old;
    Stream::decodeProject(&old, YAML::Load("name: Old\n"), Workspace());
    EXPECT_FALSE(old.settings().isRawMouseDelta());
    EXPECT_FALSE(old.settings().isMouseDeltaDeclared());
    EXPECT_FALSE(Stream::encodeProject(&old)["mouseDelta"]);
    editor::cook::GameConfigTarget target;
    target.fallbackName = "game";
    EXPECT_FALSE(editor::cook::makeGameConfig(old, target).toJson()["input"].contains("mouseDelta")) << "its games keep their file";

    // both choices are written once made, and reach the games
    for (const bool raw : {true, false}){
        ASSERT_TRUE(row->set(ctx, mcp::Json(raw ? "raw" : "canvas"), true, error)) << error;
        EXPECT_EQ(row->get(ctx), mcp::Json(raw ? "raw" : "canvas"));
        Project loaded;
        Stream::decodeProject(&loaded, YAML::Load(YAML::Dump(Stream::encodeProject(&project))), Workspace());
        EXPECT_EQ(loaded.settings().isRawMouseDelta(), raw);
        EXPECT_TRUE(loaded.settings().isMouseDeltaDeclared());
        player::PlayerConfig read;
        ASSERT_TRUE(player::PlayerConfig::fromJson(editor::cook::makeGameConfig(project, target).toJson(), read, error)) << error;
        EXPECT_EQ(read.rawMouseDelta, raw);
    }
    EXPECT_FALSE(row->set(ctx, mcp::Json("pixels"), true, error));
}

// Input > Android Mouse Events: a project from before it keeps the finger's touches (off, and nothing is written
// for it); a choice, either one, is saved and reaches the game
TEST(TimeAndTouchSettings, AndroidMouseEventsAreAChoiceOfEachProject){
    Project old;
    Stream::decodeProject(&old, YAML::Load("name: Old\n"), Workspace());
    EXPECT_FALSE(old.settings().isAndroidMouseEvents());
    EXPECT_FALSE(old.settings().isAndroidMouseEventsSet());
    EXPECT_FALSE(Stream::encodeProject(&old)["androidMouseEvents"].IsDefined());

    const SettingRow* row = SettingsRegistry::get().find("input.android_mouse_events");
    ASSERT_NE(row, nullptr);
    SettingsContext ctx;
    ctx.projectPtr = &old;
    std::string error;
    editor::cook::GameConfigTarget target;
    target.fallbackName = "game";
    for (const bool chosen : {true, false}){
        ASSERT_TRUE(row->set(ctx, mcp::Json(chosen), true, error)) << error;
        Project loaded;
        Stream::decodeProject(&loaded, Stream::encodeProject(&old), Workspace());
        EXPECT_TRUE(loaded.settings().isAndroidMouseEventsSet());
        EXPECT_EQ(loaded.settings().isAndroidMouseEvents(), chosen);
        player::PlayerConfig read;
        ASSERT_TRUE(player::PlayerConfig::fromJson(editor::cook::makeGameConfig(loaded, target).toJson(), read, error)) << error;
        EXPECT_EQ(read.androidMouseEvents, chosen);
    }
}

TEST(TimeAndTouchSettings, SharedScriptModulesRowFileAndGames){
    Project project;
    SettingsContext ctx;
    ctx.projectPtr = &project;
    std::string error;
    const SettingRow* row = SettingsRegistry::get().find("scripting.shared_script_modules");
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->get(ctx), mcp::Json(false)) << "off unless a project turns it on";
    EXPECT_FALSE(row->set(ctx, mcp::Json("yes"), true, error));
    EXPECT_FALSE(Stream::encodeProject(&project)["sharedScriptModules"]) << "off writes nothing";
    ASSERT_TRUE(row->set(ctx, mcp::Json(true), true, error)) << error;
    EXPECT_TRUE(project.settings().isSharedScriptModules());

    Project loaded;
    Stream::decodeProject(&loaded, YAML::Load(YAML::Dump(Stream::encodeProject(&project))), Workspace());
    EXPECT_TRUE(loaded.settings().isSharedScriptModules());
    Project old;
    Stream::decodeProject(&old, YAML::Load("name: Old\n"), Workspace());
    EXPECT_FALSE(old.settings().isSharedScriptModules());

    editor::cook::GameConfigTarget target;
    target.fallbackName = "game";
    EXPECT_FALSE(editor::cook::makeGameConfig(old, target).toJson().contains("scripting")) << "a game with it off keeps its file";
    player::PlayerConfig read;
    ASSERT_TRUE(player::PlayerConfig::fromJson(editor::cook::makeGameConfig(project, target).toJson(), read, error)) << error;
    EXPECT_TRUE(read.sharedScriptModules) << "every build's game.json carries it to runGame";
    ASSERT_TRUE(player::PlayerConfig::fromJson(player::PlayerConfig().toJson(), read, error)) << error;
    EXPECT_FALSE(read.sharedScriptModules);
}

}  // namespace TimeAndTouchSettingsTest_cpp
