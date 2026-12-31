// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// Project Settings > Debug (feature debug-overlay, spec 7): the debug: node of project.yaml (none
// for the defaults, read back as written, bad values warned and dropped, older projects get the
// defaults), the mode resolved per build type, the generated init of exports, and the undoable
// command the dialog and MCP use.

#include <gtest/gtest.h>

#include "AppSettings.h"
#include "DebugSettings.h"
#include "debug/DebugDraw.h"
#include "log/Logger.h"
#include "Generator.h"
#include "Project.h"
#include "Stream.h"
#include "Workspace.h"
#include "command/type/DebugSettingsCmd.h"
#include "player/PlayerConfig.h"

#include "yaml-cpp/yaml.h"
#include "project/ProjectSettings.h"

#include <cstdio>
#include <string>

namespace DebugSettingsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    DebugSettings customSettings() {
        DebugSettings debug;
        debug.overlay = DebugSettings::Mode::AllBuilds;
        debug.toggleKey = "f12";
        debug.statsKey = "";
        debug.gesture = DebugOverlaySettings::Gesture::FourFingerTap;
        debug.popup = DebugOverlaySettings::Popup::AllDevices;
        debug.openOnError = true;
        debug.stats = DebugOverlaySettings::Stats::Full;
        debug.statsCorner = DebugOverlaySettings::Corner::BottomRight;
        debug.allowLua = DebugSettings::AllowLua::Never;
        debug.consoleCommands = DebugSettings::AllowLua::AllBuilds;
        debug.logBufferSize = 2000;
        debug.logStackTraces = LogStackTraces::All;
        return debug;
    }

}

// the logging preferences apply at every editor start and settings reload: they never turn the
// opt-in events trace on (they did, so every editor traced its Lua events and a traced
// Log.onMessageReceived took the place of Log.getEntries' newest entry), never undo a level set for
// it at run time (set_log_level, the Console's Events button), and a level they give it applies
TEST(DebugSettingsTest, LoggingPreferencesLeaveTheEventsTraceAlone) {
    Logger::setCategoryLevel(logCategoryEvents(), LogLevel::Warn);
    Logger::setCategoryLevel(logCategoryLua(), LogLevel::Error);
    AppSettings::setLoggingSettings(LoggingSettings{});
    EXPECT_EQ(Logger::categoryLevel(logCategoryEvents()), LogLevel::Warn);
    EXPECT_FALSE(Logger::shouldLog(LogLevel::Info, logCategoryEvents()));
    EXPECT_EQ(Logger::categoryLevel(logCategoryLua()), LogLevel::Info);

    Logger::setCategoryLevel(logCategoryEvents(), LogLevel::Info);
    AppSettings::setLoggingSettings(LoggingSettings{});
    EXPECT_EQ(Logger::categoryLevel(logCategoryEvents()), LogLevel::Info) << "a run-time level survives a reload";

    LoggingSettings quiet;
    quiet.categoryLevels["events"] = "warn";
    AppSettings::setLoggingSettings(quiet);
    EXPECT_EQ(Logger::categoryLevel(logCategoryEvents()), LogLevel::Warn);
    AppSettings::setLoggingSettings(LoggingSettings{});
}

TEST(DebugSettingsTest, DefaultsWriteNoNode) {
    Project project;
    EXPECT_EQ(project.settings().getDebugSettings(), DebugSettings());
    EXPECT_FALSE(Stream::encodeProject(&project)["debug"]);
}

TEST(DebugSettingsTest, TheDebugNodeRoundTrips) {
    Project project;
    project.settings().setDebugSettings(customSettings());
    const YAML::Node node = Stream::encodeProject(&project);
    ASSERT_TRUE(node["debug"]);
    EXPECT_EQ(node["debug"]["overlay"].as<std::string>(), "always");
    EXPECT_EQ(node["debug"]["gesture"].as<std::string>(), "four_finger_tap");
    EXPECT_EQ(node["debug"]["statsKey"].as<std::string>(), "");
    const std::string yaml = YAML::Dump(node);

    Project loaded;
    Stream::decodeProject(&loaded, YAML::Load(yaml), Workspace());
    EXPECT_EQ(loaded.settings().getDebugSettings(), customSettings()) << yaml;
}

TEST(DebugSettingsTest, OldProjectsAndBadValues) {
    Project loaded;
    loaded.settings().setDebugSettings(customSettings());
    Stream::decodeProject(&loaded, YAML::Load("name: old\n"), Workspace());
    EXPECT_EQ(loaded.settings().getDebugSettings(), DebugSettings());

    testing::internal::CaptureStdout();
    testing::internal::CaptureStderr();
    Stream::decodeProject(&loaded, YAML::Load("name: typo\ndebug:\n  overlay: sometimes\n  toggleKey: notakey\n  stats: fps\n  logBufferSize: 999999999\n"), Workspace());
    fflush(stdout);
    testing::internal::GetCapturedStderr();
    testing::internal::GetCapturedStdout();
    EXPECT_EQ(loaded.settings().getDebugSettings().overlay, DebugSettings::Mode::Development);
    EXPECT_EQ(loaded.settings().getDebugSettings().toggleKey, "backquote");
    EXPECT_EQ(loaded.settings().getDebugSettings().stats, DebugOverlaySettings::Stats::Fps);
    EXPECT_EQ(loaded.settings().getDebugSettings().logBufferSize, DebugSettings::maxLogBufferSize);
}

TEST(DebugSettingsTest, ModesResolvePerBuildType) {
    DebugSettings debug;
    EXPECT_TRUE(debug.toOverlaySettings(true).enabled);
    EXPECT_FALSE(debug.toOverlaySettings(false).enabled);
    EXPECT_TRUE(debug.toOverlaySettings(true).allowLua);
    EXPECT_FALSE(debug.toOverlaySettings(false).allowLua);
    debug.overlay = DebugSettings::Mode::AllBuilds;
    debug.allowLua = DebugSettings::AllowLua::AllBuilds;
    EXPECT_TRUE(debug.toOverlaySettings(false).enabled);
    EXPECT_TRUE(debug.toOverlaySettings(false).allowLua);
    debug.overlay = DebugSettings::Mode::Never;
    debug.allowLua = DebugSettings::AllowLua::Never;
    EXPECT_FALSE(debug.toOverlaySettings(true).enabled);
    EXPECT_FALSE(debug.toOverlaySettings(true).allowLua);
}

TEST(DebugSettingsTest, Names) {
    DebugOverlaySettings::Gesture gesture;
    EXPECT_TRUE(DebugSettingsNames::parse("Three-Finger Hold", gesture));
    EXPECT_EQ(gesture, DebugOverlaySettings::Gesture::ThreeFingerHold);
    LogStackTraces traces;
    EXPECT_TRUE(DebugSettingsNames::parse("errors", traces));
    EXPECT_EQ(traces, LogStackTraces::Errors);
    EXPECT_FALSE(DebugSettingsNames::parse("sometimes", traces));
    EXPECT_EQ(DebugSettingsNames::name(DebugOverlaySettings::Corner::TopRight), "top_right");
    EXPECT_TRUE(DebugSettingsNames::isKeyName("`"));
    EXPECT_TRUE(DebugSettingsNames::isKeyName("F3"));
    EXPECT_TRUE(DebugSettingsNames::isKeyName(""));
    EXPECT_FALSE(DebugSettingsNames::isKeyName("notakey"));
}

// Console Commands (dev-console-for-agents R32): game.json carries the gate (every build reads it,
// player::applySettings), "development" omitted, and an older game.json reads as development
TEST(DebugSettingsTest, GameJsonCarriesConsoleCommands) {
    player::PlayerConfig game;
    EXPECT_FALSE(game.toJson().contains("consoleCommands")) << "omitted at development";
    game.consoleCommands = "never";
    player::PlayerConfig read;
    std::string error;
    nlohmann::json json = game.toJson();
    ASSERT_TRUE(player::PlayerConfig::fromJson(json, read, error)) << error;
    EXPECT_EQ(read.consoleCommands, "never");
    json.erase("consoleCommands");
    ASSERT_TRUE(player::PlayerConfig::fromJson(json, read, error)) << error;
    EXPECT_EQ(read.consoleCommands, "development") << "an older game.json";
}

// the dialog's OK and MCP: one undoable step
TEST(DebugSettingsTest, CommandUndoes) {
    Project project;
    DebugSettingsCmd command(&project, project.settings().getDebugSettings(), customSettings());
    EXPECT_TRUE(command.execute());
    EXPECT_EQ(project.settings().getDebugSettings(), customSettings());
    command.undo();
    EXPECT_EQ(project.settings().getDebugSettings(), DebugSettings());
}

// the editor's Play: a development build, the overlay of development mode on
TEST(DebugSettingsTest, PlayApplies) {
    Project project;
    DebugSettings debug;
    debug.logBufferSize = 123;
    project.settings().setDebugSettings(debug);
    project.applyDebugSettingsForPlay();
    EXPECT_TRUE(Engine::isDevelopmentBuild());
    EXPECT_TRUE(DebugOverlay::isEnabled());
    EXPECT_TRUE(DebugOverlay::getSettings().allowLua);
    EXPECT_TRUE(console::commandsEnabled()) << "Console Commands: development builds, and Play is one";
    EXPECT_EQ(Log::getBufferSize(), 123u);
    DebugOverlay::shutdown();
    Log::setBufferSize(500);
    EXPECT_FALSE(DebugOverlay::isEnabled());
}

// Game view > Play as Release: what Project Settings > Debug leaves to development builds is off, what it
// gives to all builds stays, and a change during Play keeps to it
TEST(DebugSettingsTest, PlayAsReleaseIsNoDevelopmentBuild) {
    const GameViewSettings before = AppSettings::getGameViewSettings();
    GameViewSettings release = before;
    release.playAsRelease = true;
    AppSettings::setGameViewSettings(release);
    Project project;
    project.applyDebugSettingsForPlay();
    EXPECT_FALSE(Engine::isDevelopmentBuild());
    EXPECT_TRUE(Engine::isPlayAsRelease()) << "binary chunks are refused";
    EXPECT_FALSE(DebugOverlay::isEnabled());
    EXPECT_FALSE(DebugOverlay::getSettings().allowLua);
    EXPECT_FALSE(console::commandsEnabled());
    EXPECT_FALSE(DebugDraw::isActive());

    DebugSettings changed = project.settings().getDebugSettings();
    changed.openOnError = true;
    project.settings().setDebugSettings(changed);
    EXPECT_FALSE(DebugOverlay::isEnabled());
    changed.overlay = DebugSettings::Mode::AllBuilds;
    changed.draw = DebugSettings::Mode::AllBuilds;
    project.settings().setDebugSettings(changed);
    EXPECT_TRUE(DebugOverlay::isEnabled());
    EXPECT_TRUE(DebugDraw::isActive());
    DebugOverlay::shutdown();

    AppSettings::setGameViewSettings(before);
    project.applyDebugSettingsForPlay();
    EXPECT_TRUE(Engine::isDevelopmentBuild());
    EXPECT_FALSE(Engine::isPlayAsRelease());
    DebugOverlay::shutdown();
    DebugDraw::setActive(false);
}

// changed during the editor's Play (the dialog's OK, its undo): the running game takes them at
// once, the console stays open, a stats mode picked stays unless the setting changed
TEST(DebugSettingsTest, ChangesApplyDuringPlay) {
    Project project;
    project.applyDebugSettingsForPlay();
    DebugOverlay::showConsole();
    DebugOverlay::setStatsMode(DebugOverlaySettings::Stats::Fps);

    DebugSettings changed = project.settings().getDebugSettings();
    changed.logBufferSize = 300;
    changed.logStackTraces = LogStackTraces::All;
    changed.openOnError = true;
    DebugSettingsCmd command(&project, project.settings().getDebugSettings(), changed);
    EXPECT_TRUE(command.execute());
    EXPECT_EQ(Log::getBufferSize(), 300u);
    EXPECT_EQ(Log::getStackTraces(), LogStackTraces::All);
    EXPECT_TRUE(DebugOverlay::getSettings().openOnError);
    EXPECT_TRUE(DebugOverlay::isConsoleVisible());
    EXPECT_EQ(DebugOverlay::getStatsMode(), DebugOverlaySettings::Stats::Fps);

    DebugSettings full = changed;
    full.stats = DebugOverlaySettings::Stats::Full;
    project.settings().setDebugSettings(full);
    EXPECT_EQ(DebugOverlay::getStatsMode(), DebugOverlaySettings::Stats::Full);
    DebugSettings never = full;
    never.overlay = DebugSettings::Mode::Never;
    project.settings().setDebugSettings(never);
    EXPECT_FALSE(DebugOverlay::isEnabled());

    command.undo();
    EXPECT_EQ(Log::getBufferSize(), 500u);
    EXPECT_TRUE(DebugOverlay::isEnabled());
    EXPECT_FALSE(DebugOverlay::isConsoleVisible()) << "turned off and on: closed";
    DebugOverlay::shutdown();
    Log::setBufferSize(500);
    Log::setStackTraces(LogStackTraces::Warnings);

    // what the game set itself stays when another setting changes
    project.applyDebugSettingsForPlay();
    Log::setBufferSize(42);   // Log.bufferSize = 42 in a script
    DebugSettings popup = project.settings().getDebugSettings();
    popup.popup = DebugOverlaySettings::Popup::AllDevices;
    project.settings().setDebugSettings(popup);
    EXPECT_EQ(Log::getBufferSize(), 42u);
    EXPECT_EQ(DebugOverlay::getSettings().popup, DebugOverlaySettings::Popup::AllDevices);
    DebugOverlay::shutdown();
    Log::setBufferSize(500);

    // not playing: the engine keeps what it has
    Project idle;
    idle.settings().setDebugSettings(changed);
    EXPECT_EQ(Log::getBufferSize(), 500u);
}

}  // namespace DebugSettingsTest_cpp
