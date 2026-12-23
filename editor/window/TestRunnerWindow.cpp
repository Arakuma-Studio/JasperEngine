// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "window/TestRunnerWindow.h"

#include "App.h"
#include "Backend.h"
#include "Out.h"
#include "Platform.h"
#include "Project.h"
#include "Theme.h"
#include "external/IconsFontAwesome6.h"
#include "mcp/McpServer.h"
#include "texture/TextureData.h"
#include "util/ExternalCodeEditor.h"
#include "util/FileUtils.h"
#include "util/ImageDiff.h"
#include "util/ProjectFileWrites.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "window/widget/FitTable.h"
#include "window/EditorModal.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

using namespace jasperengine;
using namespace jasperengine::editor;
using gametest::Json;
namespace fs = std::filesystem;

namespace {

    double runnerWindowNow() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    ImVec4 statusColor(gametest::Status status) {
        switch (status) {
            case gametest::Status::Passed: return ImVec4(0.40f, 0.80f, 0.40f, 1.0f);
            case gametest::Status::Failed: return ImVec4(0.95f, 0.35f, 0.30f, 1.0f);
            case gametest::Status::Error: return ImVec4(0.95f, 0.55f, 0.20f, 1.0f);
            case gametest::Status::Hung: return ImVec4(0.85f, 0.35f, 0.85f, 1.0f);
            case gametest::Status::Skipped: return ImVec4(0.65f, 0.65f, 0.65f, 1.0f);
        }
        return ImVec4(1, 1, 1, 1);
    }

    const char* statusIcon(gametest::Status status) {
        switch (status) {
            case gametest::Status::Passed: return ICON_FA_CIRCLE_CHECK;
            case gametest::Status::Failed: return ICON_FA_CIRCLE_XMARK;
            case gametest::Status::Error: return ICON_FA_TRIANGLE_EXCLAMATION;
            case gametest::Status::Hung: return ICON_FA_HOURGLASS;
            case gametest::Status::Skipped: return ICON_FA_FORWARD;
        }
        return ICON_FA_CIRCLE;
    }

    // a clickable message that wraps instead of running off its pane
    bool wrappedRow(const char* id, const std::string& text, const ImVec4& color) {
        const float width = std::max(1.0f, ImGui::GetContentRegionAvail().x);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float height = ImGui::CalcTextSize(text.c_str(), nullptr, false, width).y;
        const bool pressed = ImGui::Selectable(id, false, static_cast<ImGuiSelectableFlags>(ImGuiSelectableFlags_NoPadWithHalfSpacing), ImVec2(0.0f, height));
        ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize(), at, ImGui::GetColorU32(color), text.c_str(), nullptr, width);
        return pressed;
    }

    std::string modeArg(int target) {
        return target == 1 ? "desktop" : "editor";
    }

}

TestRunnerWindow& TestRunnerWindow::get() {
    static TestRunnerWindow window;
    return window;
}

void TestRunnerWindow::refresh(Project* project, bool force) {
    const double now = runnerWindowNow();
    const bool runChanged = gametests::TestRun::get().revision() != seenRun;
    // a finished run shows its first failure in the detail pane, unless a case is selected
    if (runChanged && selected.empty()) {
        if (const gametests::RunOutcome* last = gametests::TestRun::get().last()) {
            for (const gametest::CaseResult& r : last->result.cases) {
                if (r.status == gametest::Status::Failed || r.status == gametest::Status::Error || r.status == gametest::Status::Hung) {
                    selected = r.spec.id;
                    break;
                }
            }
        }
    }
    if (!force && !runChanged && now - lastScan < 2.0 && project->getProjectPath() == projectDir) return;
    lastScan = now;
    seenRun = gametests::TestRun::get().revision();
    projectDir = project->getProjectPath();
    root = gametests::findRoot(projectDir);
    files.clear();
    settingsError.clear();
    if (root.empty()) return;
    if (!gametests::loadSettings(root, settings, settingsError)) return;
    files = gametests::scan(root, settings);
    std::string note;
    gametests::readLedger(projectDir, ledger, note);
}

const gametest::CaseResult* TestRunnerWindow::resultOf(const std::string& id) const {
    const gametests::RunOutcome* last = gametests::TestRun::get().last();
    if (!last) return nullptr;
    for (const gametest::CaseResult& r : last->result.cases)
        if (r.spec.id == id) return &r;
    return nullptr;
}

bool TestRunnerWindow::passesStatusFilter(const gametest::CaseSpec& spec) const {
    if (filter[0] && !gametest::matchesFilter(spec, filter)) return false;
    const gametest::CaseResult* r = resultOf(spec.id);
    switch (statusFilter) {
        case 1: return r && (r->status == gametest::Status::Failed || r->status == gametest::Status::Error || r->status == gametest::Status::Hung);
        case 2: return r && r->status == gametest::Status::Skipped;
        case 3: {
            const gametests::RunOutcome* last = gametests::TestRun::get().last();
            return last && last->unverified.count(spec.id);
        }
        default: return true;
    }
}

void TestRunnerWindow::startRun(const std::string& runFilter, bool failedOnly, const char* mode) {
    Json args = {{"action", "run"}, {"wait", false}, {"target", modeArg(target)}};
    if (!runFilter.empty()) args["filter"] = runFilter;
    if (failedOnly) args["failed_only"] = true;
    if (mode) args["mode"] = mode;
    message.clear();
    mcp::McpServer::get().runLocal("run_tests", args, "Test Runner", [this](const mcp::ToolResult& result) {
        if (result.isError) message = result.text;
    });
}

void TestRunnerWindow::drawCreateMenu(Project* project) {
    if (!ImGui::BeginPopup("##TestRunnerCreate")) return;
    if (ImGui::MenuItem("Test Folder", nullptr, false, root.empty())) createFolder(project);
    if (ImGui::MenuItem("Test Script", nullptr, false, !root.empty())) askScriptName();
    ImGui::EndPopup();
}

void TestRunnerWindow::createFolder(Project* project) {
    std::vector<std::string> blocking;
    const std::string folder = gametests::folderToCreate(projectDir, blocking);
    std::string error;
    if (!blocking.empty()) {
        std::string list;
        for (const std::string& file : blocking) list += "\n  " + file;
        message = "Tests/ holds assets without tests.yaml:" + list + "\nThe test folder is GameTests/ instead.";
    }
    if (ProjectFileWrites::writeUndoable(project, {{projectDir / folder / gametests::MARKER, gametests::defaultTestsYaml()}}, error, nullptr,
                                         nullptr, {}, false, "Create Test Folder"))
        refresh(project, true);
    else
        message = error;
}

void TestRunnerWindow::askScriptName() {
    scriptPopup = true;
    std::strncpy(scriptName, "NewTests", sizeof(scriptName) - 1);
}

void TestRunnerWindow::drawToolbar(Project* project) {
    gametests::TestRun& run = gametests::TestRun::get();
    const bool running = run.running();
    // why nothing can run now, on the greyed-out buttons
    const char* blocked = running ? "Tests are running" : root.empty() ? "Create a test folder first" : project->isAnyScenePlaying() ? "Stop Play first" : nullptr;
    auto runButton = [&](const char* label, const char* why, const char* tip) {
        ImGui::BeginDisabled(why != nullptr);
        const bool pressed = ImGui::Button(label);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", why ? why : tip);
        return pressed;
    };
    responsive::Flow row;
    row.nextButton("Run All");
    if (runButton("Run All", blocked, "Run every test of both tabs")) startRun("", false, nullptr);
    std::string selection;
    size_t checkedCount = 0;
    for (const auto& [id, on] : checked) {
        if (!on) continue;
        selection += (selection.empty() ? "" : ",") + id;
        checkedCount++;
    }
    if (selection.empty() && !selected.empty()) selection = selected;
    row.nextButton("Run Selected");
    const std::string selectedTip = checkedCount > 0 ? "Run the " + std::to_string(checkedCount) + " checked test(s)" : std::string("Run the selected test");
    if (runButton("Run Selected", blocked ? blocked : selection.empty() ? "Check or select a test first" : nullptr, selectedTip.c_str()))
        startRun(selection, false, nullptr);
    row.nextButton("Rerun Failed");
    if (runButton("Rerun Failed", blocked, "Run the last run's failed tests again")) startRun("", true, nullptr);
    if (running) {
        row.nextButton("Cancel");
        if (ImGui::Button("Cancel")) run.cancel();
    }
    row.next(responsive::em(8.5f));
    ImGui::SetNextItemWidth(responsive::em(8.5f));
    const char* targets[] = {"Editor", "This Computer"};
    ImGui::Combo("##TestRunnerTarget", &target, targets, 2);
    ImGui::SetItemTooltip("Target: the editor's Play sessions, or a Development player of this computer built with Include Tests");
    const float filterWidth = row.fieldWidth(responsive::em(13.0f));
    row.next(filterWidth);
    ImGui::SetNextItemWidth(filterWidth);
    ImGui::InputTextWithHint("##TestRunnerFilter", "Filter (text or tag:smoke)", filter, sizeof(filter));
    row.next(responsive::em(8.5f));
    ImGui::SetNextItemWidth(responsive::em(8.5f));
    const char* statuses[] = {"All", "Failed", "Skipped", "Unverified On..."};
    ImGui::Combo("##TestRunnerStatus", &statusFilter, statuses, 4);
    ImGui::SetItemTooltip("The tests listed. Unverified On...: those with no pass yet on a target tests.yaml lists");
    row.nextButton("Create");
    if (ImGui::Button("Create")) ImGui::OpenPopup("##TestRunnerCreate");
    drawCreateMenu(project);
}

void TestRunnerWindow::drawTree(Project* project, gametest::Mode mode) {
    const ImGuiTableFlags flags = ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY;
    bool any = false;
    for (const gametest::ScannedFile& file : files) {
        for (const gametest::CaseSpec& spec : file.cases) any = any || (spec.mode == mode && passesStatusFilter(spec));
    }
    if (!any) {
        if (files.empty()) {
            if (responsive::emptyState(ICON_FA_VIAL, "No test scripts yet", "A test script is a Tests/<name>.test.lua file with its cases.", {"Create Test Script..."}) == 0)
                askScriptName();
        } else {
            textfit::wrappedDisabled(filter[0] || statusFilter ? "No test matches the filter."
                                     : mode == gametest::Mode::Edit ? "No Edit Mode test: a case with mode = \"edit\" runs without Play." : "No Play Mode test.");
        }
        return;
    }
    FitTable table("##TestRunnerTree", {{"Name", 13.0f, FitTable::MAIN}, {"Time", 6.0f, 30}, {"Last Passed On", 8.0f, 20}, {"Tags", 6.5f, 10}});
    if (!table.begin(flags)) return;
    for (const gametest::ScannedFile& file : files) {
        std::vector<const gametest::CaseSpec*> cases;
        for (const gametest::CaseSpec& spec : file.cases)
            if (spec.mode == mode && passesStatusFilter(spec)) cases.push_back(&spec);
        if (cases.empty()) continue;
        table.nextRow(nullptr);
        ImGui::TableNextColumn();
        bool fileCut = false;
        const float fileRoom = ImGui::GetContentRegionAvail().x - ImGui::GetTreeNodeToLabelSpacing();
        const std::string fileShown = responsive::middle(file.file, fileRoom, &fileCut);
        const bool open = ImGui::TreeNodeEx(file.file.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanFullWidth, "%s", fileShown.c_str());
        if (fileCut && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", file.file.c_str());
        if (!open) continue;
        // a narrow list keeps its room for the names
        const float outdent = ImGui::GetStyle().IndentSpacing * 0.7f;
        if (table.anyLeftOut()) ImGui::Unindent(outdent);
        for (const gametest::CaseSpec* spec : cases) {
            const gametest::CaseResult* r = resultOf(spec->id);
            std::string time, tags;
            if (r && r->status != gametest::Status::Skipped) {
                char text[48];
                std::snprintf(text, sizeof(text), "%.2f s (%lld)", r->gameSeconds, static_cast<long long>(r->frames));
                time = text;
            }
            for (const std::string& tag : spec->tags) tags += (tags.empty() ? "" : ", ") + tag;
            table.nextRow([&](int column) -> std::string {
                if (column == 0) return spec->name;
                if (column == 1) return time;
                if (column == 3) return tags;
                std::string targetsPassed;
                if (ledger.cases.contains(spec->id)) {
                    for (auto& [targetName, entry] : ledger.cases[spec->id].items()) {
                        if (entry.contains("last_pass")) targetsPassed += (targetsPassed.empty() ? "" : ", ") + targetName;
                    }
                }
                return targetsPassed;
            });
            ImGui::TableNextColumn();
            ImGui::PushID(spec->id.c_str());
            bool on = checked[spec->id];
            if (ImGui::Checkbox("##check", &on)) checked[spec->id] = on;
            ImGui::SameLine();
            if (r) ImGui::TextColored(statusColor(r->status), "%s", statusIcon(r->status));
            else ImGui::TextDisabled(ICON_FA_CIRCLE);
            ImGui::SameLine();
            bool cut = false;
            const std::string label = FitTable::label(spec->name, ImGui::GetContentRegionAvail().x, spec->id, false, &cut);
            if (ImGui::Selectable(label.c_str(), selected == spec->id, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap))
                selected = spec->id;
            if (cut && !table.anyLeftOut() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", spec->name.c_str());
            if (ImGui::BeginPopupContextItem("##caseMenu")) {
                if (ImGui::MenuItem("Run")) startRun(spec->id, false, nullptr);
                if (ImGui::MenuItem("Open Script")) {
                    std::string error;
                    if (!ExternalCodeEditor::open(root / FileUtils::pathFromUtf8(spec->file), spec->line, 1, true, &error)) message = error;
                }
                if (ImGui::MenuItem("Copy ID")) ImGui::SetClipboardText(spec->id.c_str());
                if (ImGui::MenuItem("Reveal Golden")) {
                    const fs::path dir = root / "Golden" / gametest::caseIdPath(spec->id);
                    std::string error;
                    if (!Platform::openWithSystemDefault(FileUtils::pathToUtf8(dir), &error)) message = "No golden folder yet: " + FileUtils::pathToGenericUtf8(dir);
                }
                ImGui::EndPopup();
            }
            if (ImGui::TableNextColumn()) table.text(time);
            const bool passedShown = ImGui::TableNextColumn();
            // Last Passed On: a chip per target with a pass, the tooltip its date, backend and revision
            if (passedShown && ledger.cases.contains(spec->id)) {
                for (auto& [targetName, entry] : ledger.cases[spec->id].items()) {
                    if (!entry.contains("last_pass")) continue;
                    ImGui::SmallButton(targetName.c_str());
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("%s\n%s\nrevision %s", entry.value("last_pass", "").c_str(), entry.value("backend", "").c_str(),
                                          entry.value("pass_revision", Json::object()).value("id", "").substr(0, 12).c_str());
                    ImGui::SameLine();
                }
                ImGui::NewLine();
            }
            if (ImGui::TableNextColumn()) table.text(tags);
            ImGui::PopID();
        }
        if (table.anyLeftOut()) ImGui::Indent(outdent);
        ImGui::TreePop();
    }
    table.end();
}

void TestRunnerWindow::preview(Preview& slot, const std::filesystem::path& file, float width) {
    const std::string key = FileUtils::pathToUtf8(file);
    if (slot.path != key) {
        if (!slot.texture.empty()) slot.texture.destroy();
        slot = Preview();
        slot.path = key;
        texsynth::Image loaded;
        std::string error;
        if (texsynth::loadImage(file, loaded, error)) {
            const texsynth::Image rgba = toRgba8Image(loaded);
            const size_t bytes = rgba.data.size();
            void* pixels = std::malloc(bytes);
            if (pixels) {
                std::memcpy(pixels, rgba.data.data(), bytes);
                static uint64_t counter = 0;
                TextureData data(rgba.width, rgba.height, static_cast<unsigned int>(bytes), ColorFormat::RGBA, 4, pixels);
                slot.texture.setData("editor:test-runner:" + std::to_string(++counter), data);
                slot.texture.getRender();
                slot.texture.releaseData();
                slot.width = rgba.width;
                slot.height = rgba.height;
            }
        }
    }
    TextureRender* render = slot.texture.empty() ? nullptr : slot.texture.getRender();
    if (!render || slot.width <= 0) {
        ImGui::TextDisabled("(no image)");
        return;
    }
    const float scale = width / static_cast<float>(slot.width);
    ImGui::Image(Backend::getImGuiTexture(render), ImVec2(width, slot.height * scale));
}

void TestRunnerWindow::releasePreviews() {
    for (Preview* slot : {&golden, &actual, &diff}) {
        if (!slot->texture.empty()) slot->texture.destroy();
        *slot = Preview();
    }
}

void TestRunnerWindow::drawDetail(Project* project) {
    const gametest::CaseResult* r = selected.empty() ? nullptr : resultOf(selected);
    if (!r) {
        textfit::wrappedDisabled(selected.empty() ? "Select a test to see its result." : "This test has not run yet.");
        return;
    }
    ImGui::TextColored(statusColor(r->status), "%s %s", statusIcon(r->status), gametest::statusName(r->status));
    ImGui::SameLine();
    ImGui::TextWrapped("%s", r->spec.id.c_str());
    if (!r->skipReason.empty()) textfit::wrappedDisabled(("Skipped: " + r->skipReason).c_str());
    for (size_t i = 0; i < r->failures.size(); i++) {
        const gametest::Failure& f = r->failures[i];
        ImGui::PushID(static_cast<int>(i));
        const std::string label = f.file + ":" + std::to_string(f.line) + ": [" + f.kind + "] " + f.message + " (frame " + std::to_string(f.frame) + ")";
        // click-to-source: the case file (or the game script a console line names) at its line
        const bool opened = wrappedRow("##failure", label, Theme::Colors::ErrorText);
        ImGui::SetItemTooltip("Click to open it at this line");
        if (opened) {
            std::error_code ec;
            fs::path file = root / FileUtils::pathFromUtf8(f.file);
            if (!fs::exists(file, ec)) file = project->getLuaPath() / FileUtils::pathFromUtf8(f.file);
            std::string error;
            if (!ExternalCodeEditor::open(file, std::max(1, f.line), 1, true, &error)) message = error;
        }
        ImGui::PopID();
    }
    for (const gametest::ConsoleLine& line : r->console)
        textfit::wrappedColored(line.level == "error" ? Theme::Colors::ErrorText : Theme::Colors::WarningText, line.message.c_str());
    for (const std::string& line : r->log) ImGui::TextWrapped("%s", line.c_str());
    const gametests::RunOutcome* last = gametests::TestRun::get().last();
    for (const Json& capture : r->captures) {
        const std::string name = capture.value("name", std::string());
        const std::string status = capture.value("status", std::string());
        ImGui::Separator();
        ImGui::TextWrapped("Capture %s: %s", name.c_str(), status.c_str());
        if (capture.contains("error")) ImGui::TextWrapped("%s", capture.value("error", "").c_str());
        // side by side while each is large enough to compare, else one under another
        const float room = ImGui::GetContentRegionAvail().x;
        const bool sideBySide = room >= responsive::em(24.0f);
        const float width = std::max(1.0f, sideBySide ? std::floor((room - 2.0f * ImGui::GetStyle().ItemSpacing.x) / 3.0f) : room);
        const fs::path resultsDir = gametests::resultsDir(projectDir);
        ImGui::BeginGroup();
        ImGui::TextUnformatted("Golden");
        if (capture.contains("golden") && status != "new") preview(golden, root / FileUtils::pathFromUtf8(capture.value("golden", "")), width);
        else ImGui::TextDisabled("(none yet)");
        ImGui::EndGroup();
        if (sideBySide) ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::TextUnformatted("Actual");
        if (capture.contains("actual")) preview(actual, resultsDir / FileUtils::pathFromUtf8(capture.value("actual", "")), width);
        ImGui::EndGroup();
        if (sideBySide) ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::TextUnformatted("Diff");
        if (capture.contains("panel")) preview(diff, resultsDir / FileUtils::pathFromUtf8(capture.value("panel", "")), width);
        else ImGui::TextDisabled("-");
        ImGui::EndGroup();
        if (status == "new" || status == "failed") {
            ImGui::PushID(name.c_str());
            std::vector<std::string> written;
            std::string error;
            responsive::Flow accept;
            accept.nextButton("Accept Image");
            if (ImGui::Button("Accept Image")) {
                if (gametests::acceptCaptures(project, {r->spec.id + "/" + name}, false, written, error)) message = "Accepted " + written[0];
                else message = error;
                releasePreviews();
            }
            accept.nextButton("Accept For This Target Only");
            if (ImGui::Button("Accept For This Target Only")) {
                if (gametests::acceptCaptures(project, {r->spec.id + "/" + name}, true, written, error)) message = "Accepted " + written[0];
                else message = error;
                releasePreviews();
            }
            ImGui::PopID();
        }
    }
    (void)last;
}

void TestRunnerWindow::show(App&, Project* project) {
    if (!windowOpen || !project) return;
    ImGui::SetNextWindowSize(ImVec2(Theme::dpi(760.0f), Theme::dpi(560.0f)), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(WINDOW_NAME, &windowOpen)) {
        ImGui::End();
        return;
    }
    refresh(project, false);
    drawToolbar(project);
    // above the tests, in view whatever their height
    if (!message.empty()) {
        if (ImGui::SmallButton(ICON_FA_XMARK "##TestRunnerMessage")) message.clear();
        ImGui::SetItemTooltip("Dismiss");
        ImGui::SameLine();
        ImGui::TextWrapped("%s", message.c_str());
    }
    if (root.empty()) {
        if (responsive::emptyState(ICON_FA_VIAL, "No tests yet", "Tests are Lua files in the project's test folder: they run in the editor and in built players.",
                                   {"Create Test Folder"}) == 0)
            createFolder(project);
    } else if (!settingsError.empty()) {
        textfit::wrappedColored(Theme::Colors::ErrorText, settingsError.c_str());
    } else {
        // counts bar: the last run, and the unverified targets
        const gametests::RunOutcome* last = gametests::TestRun::get().last();
        if (last) {
            const gametest::Counts& c = last->result.counts;
            ImGui::TextWrapped("%d passed, %d failed, %d skipped, %d error, %d hung, %zu unverified", c.passed, c.failed, c.skipped, c.error, c.hung,
                        last->unverified.size());
        }
        gametests::TestRun& run = gametests::TestRun::get();
        if (run.running()) {
            const size_t planned = std::max<size_t>(1, run.casesPlanned());
            const std::string progress = std::to_string(run.casesDone()) + " / " + std::to_string(planned) + "  " + run.currentCase();
            ImGui::ProgressBar(static_cast<float>(run.casesDone()) / static_cast<float>(planned), ImVec2(-FLT_MIN, 0),
                               textfit::line(progress, ImGui::GetContentRegionAvail().x - 2.0f * ImGui::GetStyle().FramePadding.x).c_str());
            ImGui::SetItemTooltip("%s", progress.c_str());
        }
        // the tests over the selected one's result; beside it in a window too short for both
        const bool shortWindow = ImGui::GetContentRegionAvail().y < responsive::em(19.0f);
        responsive::Split split("##TestRunnerPanes", &testsShare, &shownPane, "Tests", "Result",
                                ImVec2(shortWindow ? responsive::em(20.0f) : FLT_MAX * 0.25f, responsive::em(8.0f)),
                                ImVec2(responsive::em(20.0f), responsive::em(6.0f)), 0.0f, ImGuiChildFlags_None, 0.58f);
        const std::string before = selected;
        if (split.beginFirst() && ImGui::BeginTabBar("##TestRunnerModes")) {
            if (ImGui::BeginTabItem("Edit Mode")) {
                drawTree(project, gametest::Mode::Edit);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Play Mode")) {
                drawTree(project, gametest::Mode::Play);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        split.endFirst();
        if (split.mode() == responsive::Panes::Tabs && selected != before) shownPane = 1;
        if (split.beginSecond()) drawDetail(project);
        split.endSecond();
    }
    if (scriptPopup) {
        ImGui::OpenPopup("Create Test Script##TestRunner");
        scriptPopup = false;
    }
    if (EditorModal::begin("Create Test Script##TestRunner", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        EditorModal::message("A new Tests/<name>.test.lua from the template.");
        EditorModal::inputText("Name", "name", scriptName, sizeof(scriptName));
        if (EditorModal::button("Create", "ok")) {
            std::string start;
            if (const SceneProject* sp = project->getScene(project->getStartSceneId()))
                start = FileUtils::pathToGenericUtf8(project->normalizeToProjectRelative(sp->filepath));
            const fs::path file = root / (std::string(scriptName) + ".test.lua");
            std::string error;
            if (ProjectFileWrites::writeUndoable(project, {{file, gametests::testScriptTemplate(start)}}, error, nullptr, nullptr, {}, false,
                                                 "Create Test Script " + std::string(scriptName)))
                refresh(project, true);
            else
                message = error;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (EditorModal::button("Cancel", "cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::End();
}
