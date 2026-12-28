// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "LocalizationTablesWindow.h"
#include "Theme.h"
#include "util/Responsive.h"
#include "util/TextFit.h"

#include "Out.h"
#include "Project.h"
#include "command/CommandHistory.h"
#include "external/IconsFontAwesome6.h"
#include "localization/Localization.h"
#include "localization/MessageFormat.h"
#include "localization/StringTableCook.h"
#include "localization/StringTableEditCmd.h"
#include "localization/StringTableInterchange.h"
#include "component/UIDocumentComponent.h"
#include "htmlui/HtmlL10n.h"
#include "htmlui/HtmlUIInspector.h"
#include "io/AtomicFile.h"
#include "util/FileDialogs.h"
#include "util/ProjectChecks.h"
#include "util/TitleArtLanguage.h"

#include "imgui.h"
#include "project/ProjectSettings.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <cstdio>
#include <cstring>
#include <utility>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    const ImVec4 kMissing(0.85f, 0.25f, 0.25f, 1.0f);
    const ImVec4 kReview(0.95f, 0.70f, 0.20f, 1.0f);

    size_t codePointCount(const std::string& text) {
        size_t count = 0;
        for (unsigned char c : text) if ((c & 0xC0) != 0x80) count++;
        return count;
    }

    bool containsText(const std::string& haystack, const char* needle) {
        if (!needle[0]) return true;
        std::string a = haystack;
        std::string b = needle;
        std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::transform(b.begin(), b.end(), b.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return a.find(b) != std::string::npos;
    }

}

LocalizationTablesWindow::LocalizationTablesWindow(Project* project): project(project) {
    listener = StringTableEditCmd::addChangeListener([this](const std::vector<fs::path>&) { dirty = true; });
}

LocalizationTablesWindow::~LocalizationTablesWindow() {
    StringTableEditCmd::removeChangeListener(listener);
}

void LocalizationTablesWindow::setOpen(bool open) {
    windowOpen = open;
    if (open) {
        focusRequested = true;
        dirty = true;
    }
}

void LocalizationTablesWindow::open(const fs::path& table) {
    setOpen(true);
    reload();
    for (size_t i = 0; i < tables.size(); i++) {
        if (tables[i].owner == table) selected = static_cast<int>(i);
    }
}

void LocalizationTablesWindow::reload() {
    const l10n::ProjectTables loaded = l10n::loadProjectTables(project->getProjectPath());
    const fs::path current = selected >= 0 && selected < static_cast<int>(tables.size()) ? tables[selected].owner : fs::path();
    tables = loaded.sets;
    errors = loaded.errors;
    selected = tables.empty() ? -1 : 0;
    for (size_t i = 0; i < tables.size(); i++) {
        if (tables[i].owner == current) selected = static_cast<int>(i);
    }
    dirty = false;
}

bool LocalizationTablesWindow::apply(const l10n::Json& ops, const std::string& label, const std::string& mergeKey) {
    if (selected < 0) return false;
    std::string error;
    if (!l10n::editSet(project, tables[selected], [&ops](l10n::StringTableSet& set, std::string& why) { return l10n::applyOps(set, ops, why); }, label, &error, mergeKey)) {
        if (!error.empty()) Out::error("Localization Tables: %s", error.c_str());
        // (the edit may not fit what the files hold now)
        dirty = true;
        return false;
    }
    return true;
}

void LocalizationTablesWindow::drawTableList() {
    ImGui::TextDisabled("Tables");
    for (size_t i = 0; i < tables.size(); i++) {
        const l10n::StringTableSet& set = tables[i];
        std::string label = set.table.ns + "##table" + std::to_string(i);
        if (ImGui::Selectable(label.c_str(), selected == static_cast<int>(i))) selected = static_cast<int>(i);
        tableTooltip(set);
    }
    for (const std::string& error : errors) textfit::wrappedColored(kMissing, error.c_str());
}

void LocalizationTablesWindow::tableTooltip(const l10n::StringTableSet& set) const {
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) return;
    std::string coverage;
    for (const std::string& code : set.languages()) {
        coverage += code + " " + std::to_string(static_cast<int>(set.coverage(code) * 100.0 + 0.5)) + "%  ";
    }
    ImGui::SetTooltip("%s\nTranslated: %s", set.ownerRelative.c_str(), coverage.c_str());
}

// The table list as one row, for a panel without room for it beside the grid
void LocalizationTablesWindow::drawTablePicker() {
    ImGui::SetNextItemWidth(-1.0f);
    const bool open = ImGui::BeginCombo("##table", tables[selected].table.ns.c_str());
    if (!open) tableTooltip(tables[selected]);
    if (open) {
        for (size_t i = 0; i < tables.size(); i++) {
            if (ImGui::Selectable((tables[i].table.ns + "##table" + std::to_string(i)).c_str(), selected == static_cast<int>(i))) selected = static_cast<int>(i);
            tableTooltip(tables[i]);
        }
        ImGui::EndCombo();
    }
    for (const std::string& error : errors) textfit::wrappedColored(kMissing, error.c_str());
}

void LocalizationTablesWindow::createTable() {
    // beside the other tables of the project's assets, named and with the source language as the
    // Project window's Create > Localization > String Table does
    const fs::path directory = project->getAssetsPath();
    fs::path owner = directory / "New String Table.stringtable";
    for (int n = 1; fs::exists(owner); n++) owner = directory / ("New String Table " + std::to_string(n) + ".stringtable");
    l10n::StringTableSet set;
    std::string error;
    std::string ns = l10n::namespaceFromStem(owner.stem().string());
    for (int n = 2; !l10n::namespaceOwner(project->getProjectPath(), ns).empty(); n++) ns = l10n::namespaceFromStem(owner.stem().string()) + "_" + std::to_string(n);
    if (!l10n::createTable(project->getProjectPath(), owner, ns, project->settings().getLocalizationSettings().effectiveDefault(), set, error) ||
        !l10n::commitSet(project, nullptr, set, "Create String Table " + set.table.ns, &error)) {
        report("Create String Table", {error});
        return;
    }
    open(owner);
}

void LocalizationTablesWindow::drawGrid(l10n::StringTableSet& set) {
    drawToolbar(set);
    // Add Entry, Add Language, search and filters
    responsive::Flow add;
    // a name and its button stay together
    const auto fieldAndButton = [&](float width, const char* button) {
        const float room = add.fieldWidth(width + ImGui::GetStyle().ItemSpacing.x + textfit::buttonWidth(button));
        add.next(room);
        ImGui::SetNextItemWidth(std::max(responsive::em(3.0f), room - ImGui::GetStyle().ItemSpacing.x - textfit::buttonWidth(button)));
    };
    fieldAndButton(Theme::dpi(160.0f), "Add Entry");
    ImGui::InputTextWithHint("##newKey", "menu.play", newKey, sizeof(newKey));
    ImGui::SetItemTooltip("The new entry's key: lower-case words joined with dots");
    ImGui::SameLine();
    const bool keyTaken = set.table.find(newKey) != nullptr;
    ImGui::BeginDisabled(!l10n::isValidKey(newKey) || keyTaken);
    if (ImGui::Button("Add Entry")) {
        apply(l10n::Json::array({{{"op", "set"}, {"key", newKey}, {"text", ""}}}), "Add Entry " + std::string(newKey));
        newKey[0] = '\0';
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("%s", keyTaken ? "The table has this key already" : l10n::isValidKey(newKey) ? "Add this key to the table"
                                : "Type a key first: a-z, 0-9, dots, dashes and underscores");
    }
    fieldAndButton(Theme::dpi(80.0f), "Add Language");
    ImGui::InputTextWithHint("##newLanguage", "de", newLanguage, sizeof(newLanguage));
    ImGui::SetItemTooltip("A language code: de, fr, pt-BR");
    ImGui::SameLine();
    ImGui::BeginDisabled(!TitleArtLanguage::isValid(newLanguage));
    if (ImGui::Button("Add Language")) {
        apply(l10n::Json::array({{{"op", "add_language"}, {"language", newLanguage}}}), "Add Language " + std::string(newLanguage));
        newLanguage[0] = '\0';
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled) && !TitleArtLanguage::isValid(newLanguage)) {
        ImGui::SetTooltip("Type a language code first: de, fr, pt-BR");
    }
    responsive::Flow filters;
    const float searchWidth = filters.fieldWidth(Theme::dpi(200.0f));
    filters.next(searchWidth);
    ImGui::SetNextItemWidth(searchWidth);
    ImGui::InputTextWithHint("##search", "Search keys and texts", search, sizeof(search));
    filters.nextCheckbox("Missing");
    ImGui::Checkbox("Missing", &filterMissing);
    ImGui::SetItemTooltip("Only entries a language has no text for");
    filters.nextCheckbox("Needs Review");
    ImGui::Checkbox("Needs Review", &filterReview);
    ImGui::SetItemTooltip("Only entries whose source text changed since a translation was written");
    filters.nextCheckbox("Over Length");
    ImGui::Checkbox("Over Length", &filterOverLength);
    ImGui::SetItemTooltip("Only entries with a text longer than their Max");

    const std::vector<std::string> languages = set.languages();
    // a narrow panel shows one language at a time, with the source text over a translation
    const bool narrow = ImGui::GetContentRegionAvail().x < responsive::em(34.0f);
    if (std::find(languages.begin(), languages.end(), shownLanguage) == languages.end()) shownLanguage = set.table.sourceLanguage;
    if (narrow) {
        const auto name = [&](const std::string& code) { return code == set.table.sourceLanguage ? code + " (source)" : code; };
        ImGui::SetNextItemWidth(-1.0f);
        const bool open = ImGui::BeginCombo("##language", ("Language: " + name(shownLanguage)).c_str());
        if (!open) ImGui::SetItemTooltip("The language shown below; a wider panel shows them side by side");
        if (open) {
            for (const std::string& code : languages) {
                if (ImGui::Selectable(name(code).c_str(), code == shownLanguage)) shownLanguage = code;
            }
            ImGui::EndCombo();
        }
    }
    const std::vector<std::string> shown = narrow ? std::vector<std::string>{shownLanguage} : languages;
    const int columns = narrow ? 2 + (pseudoPreview ? 1 : 0) : 4 + static_cast<int>(languages.size()) + (pseudoPreview ? 1 : 0);
    std::string removeKey;
    const float languageEms = 10.5f;
    // past the room its columns need, the grid scrolls sideways and the key stays in view
    const float inner = narrow ? 0.0f : responsive::tableInnerWidth(responsive::em(8.0f + 6.0f + 3.0f + 4.0f + languageEms * static_cast<float>(shown.size() + (pseudoPreview ? 1 : 0))));
    if (ImGui::BeginTable(narrow ? "##gridNarrow" : "##grid", columns, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable |
                                             ImGuiTableFlags_ScrollY | ImGuiTableFlags_Hideable | (inner > 0.0f ? ImGuiTableFlags_ScrollX : 0),
                          ImVec2(0.0f, std::max(responsive::em(8.0f), ImGui::GetContentRegionAvail().y)), inner)) {
        ImGui::TableSetupScrollFreeze(narrow ? 0 : 1, 1);
        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthStretch, narrow ? 6.0f : 8.0f);
        if (!narrow) {
            ImGui::TableSetupColumn("Context", ImGuiTableColumnFlags_WidthStretch, 6.0f);
            ImGui::TableSetupColumn("Max", ImGuiTableColumnFlags_WidthFixed, Theme::dpi(40.0f));
        }
        for (const std::string& code : shown) {
            ImGui::TableSetupColumn((code == set.table.sourceLanguage ? code + " (source)" : code).c_str(), ImGuiTableColumnFlags_WidthStretch, languageEms);
        }
        if (pseudoPreview) ImGui::TableSetupColumn("en-XA (Pseudo)", ImGuiTableColumnFlags_WidthStretch, languageEms);
        if (!narrow) ImGui::TableSetupColumn("##actions", ImGuiTableColumnFlags_WidthFixed, textfit::buttonWidth("Remove"));
        ImGui::TableHeadersRow();
        for (const l10n::TableEntry& entry : set.table.entries) {
            bool match = containsText(entry.key, search) || containsText(entry.text, search);
            bool anyMissing = false, anyReview = false, anyOver = entry.maxChars > 0 && codePointCount(entry.text) > static_cast<size_t>(entry.maxChars);
            for (const auto& [code, doc] : set.translations) {
                const auto found = doc.entries.find(entry.key);
                if (found == doc.entries.end() || found->second.text.empty()) {
                    anyMissing = true;
                    continue;
                }
                match = match || containsText(found->second.text, search);
                anyReview = anyReview || found->second.status == "needs_review" || found->second.sourceHash != l10n::sourceHash(entry.text);
                anyOver = anyOver || (entry.maxChars > 0 && codePointCount(found->second.text) > static_cast<size_t>(entry.maxChars));
            }
            if (!match || (filterMissing && !anyMissing) || (filterReview && !anyReview) || (filterOverLength && !anyOver)) continue;
            ImGui::PushID(entry.key.c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const std::string keyShown = textfit::line(entry.key, ImGui::GetContentRegionAvail().x) + "##key";
            if (ImGui::Selectable(keyShown.c_str(), selectedKey == entry.key)) selectedKey = entry.key;
            ImGui::SetItemTooltip("%s%s%s", entry.key.c_str(), entry.context.empty() ? "" : "\n", entry.context.c_str());
            if (ImGui::BeginPopupContextItem("##keyMenu")) {
                selectedKey = entry.key;
                if (ImGui::MenuItem("Copy Key")) ImGui::SetClipboardText((set.table.ns + "." + entry.key).c_str());
                if (ImGui::MenuItem("Remove")) removeKey = entry.key;
                ImGui::EndPopup();
            }
            if (!narrow) {
                ImGui::TableNextColumn();
                ImGui::TextWrapped("%s", entry.context.c_str());
                ImGui::TableNextColumn();
                if (entry.maxChars > 0) ImGui::Text("%d", entry.maxChars);
            }
            for (const std::string& code : shown) {
                ImGui::TableNextColumn();
                ImGui::PushID(code.c_str());
                if (narrow && code != set.table.sourceLanguage) textfit::wrappedDisabled(entry.text.c_str());
                drawCell(set, entry, code, !narrow);
                ImGui::PopID();
            }
            if (pseudoPreview) {
                ImGui::TableNextColumn();
                ImGui::TextWrapped("%s", Localization::pseudoLocalize(entry.text, "en-XA", set.table.sourceLanguage).c_str());
            }
            if (!narrow) {
                ImGui::TableNextColumn();
                if (ImGui::SmallButton("Remove")) removeKey = entry.key;
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    // after the rows: an edit replaces the table they are drawn from
    for (const PendingEdit& edit : std::exchange(pendingEdits, {})) apply(edit.ops, edit.label, edit.mergeKey);
    if (!removeKey.empty()) apply(l10n::Json::array({{{"op", "remove"}, {"key", removeKey}}}), "Remove " + set.table.ns + "." + removeKey);
}

// One language's text of an entry; roomy: Insert Plural shows on every row
void LocalizationTablesWindow::drawCell(const l10n::StringTableSet& set, const l10n::TableEntry& entry, const std::string& code, bool roomy) {
    const bool source = code == set.table.sourceLanguage;
    std::string text = entry.text;
    bool missing = false, review = false, pluralPicked = false;
    if (!source) {
        const auto& doc = set.translations.at(code);
        const auto found = doc.entries.find(entry.key);
        missing = found == doc.entries.end() || found->second.text.empty();
        if (!missing) {
            text = found->second.text;
            review = found->second.status == "needs_review" || found->second.sourceHash != l10n::sourceHash(entry.text);
        } else {
            text.clear();
        }
    }
    if (missing) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, ImGui::GetColorU32(ImVec4(kMissing.x, kMissing.y, kMissing.z, 0.35f)));
    else if (review) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, ImGui::GetColorU32(ImVec4(kReview.x, kReview.y, kReview.z, 0.35f)));
    const bool editing = editKey == entry.key && editLanguage == code;
    char cell[4096];
    std::snprintf(cell, sizeof(cell), "%s", (editing ? editBuffer : text).c_str());
    ImGui::SetNextItemWidth(-1.0f);
    const bool changed = ImGui::InputTextMultiline("##cell", cell, sizeof(cell), ImVec2(-1.0f, ImGui::GetTextLineHeight() * 2.0f + ImGui::GetStyle().FramePadding.y * 2.0f),
                                                      ImGuiInputTextFlags_WordWrap);
    const std::string buffer = cell;
    if (ImGui::IsItemActivated()) {
        editKey = entry.key;
        editLanguage = code;
        editBuffer = text;
        selectedKey = entry.key;
        editSession++;
    }
    if (changed && editKey == entry.key && editLanguage == code) {
        editBuffer = buffer;
        jasperengine::l10n::MessageError problem;
        editProblem = jasperengine::l10n::MessageFormat::validate(buffer, &problem)
                          ? std::string()
                          : "column " + std::to_string(jasperengine::l10n::MessageFormat::column(buffer, problem.offset)) + ": " + problem.message;
        // a valid text is written as typed, one undo step per typing session
        if (editProblem.empty()) {
            l10n::Json op = {{"op", "set"}, {"key", entry.key}, {"text", buffer}};
            if (!source) op["language"] = code;
            pendingEdits.push_back({l10n::Json::array({op}), "Edit " + set.table.ns + "." + entry.key + " (" + code + ")",
                  "cell:" + set.ownerRelative + ":" + entry.key + ":" + code + ":" + std::to_string(editSession)});
        }
    }
    if (ImGui::IsItemDeactivated() && editKey == entry.key && editLanguage == code) {
        editKey.clear();
        editLanguage.clear();
        editProblem.clear();
    }
    if (ImGui::BeginPopupContextItem("##cellMenu")) {
        if (ImGui::MenuItem("Insert Plural")) pluralPicked = true;
        ImGui::EndPopup();
    }
    if (entry.maxChars > 0 && codePointCount(text) > static_cast<size_t>(entry.maxChars)) {
        ImGui::TextColored(kMissing, "%zu/%d", codePointCount(text), entry.maxChars);
    }
    if (editing && !editProblem.empty()) textfit::wrappedColored(kMissing, editProblem.c_str());
    responsive::Flow buttons;
    bool plural = false;
    // where there is room for it on every row, else on the row being edited and in the cell's menu
    if ((roomy && ImGui::GetContentRegionAvail().x >= textfit::buttonWidth("Insert Plural")) || selectedKey == entry.key) {
        buttons.nextSmallButton("Insert Plural");
        plural = ImGui::SmallButton("Insert Plural");
        ImGui::SetItemTooltip("Replace the text with this language's plural forms (one, other...)");
    }
    if (review) {
        buttons.nextSmallButton("Mark Reviewed");
        if (ImGui::SmallButton("Mark Reviewed")) {
            pendingEdits.push_back({l10n::Json::array({{{"op", "mark_reviewed"}, {"key", entry.key}, {"language", code}}}),
                                    "Mark Reviewed " + set.table.ns + "." + entry.key + " (" + code + ")", {}});
        }
    }
    if (plural || pluralPicked) {
        l10n::Json op = {{"op", "set"}, {"key", entry.key}, {"text", l10n::pluralSkeleton(code)}};
        if (!source) op["language"] = code;
        pendingEdits.push_back({l10n::Json::array({op}), "Insert Plural " + set.table.ns + "." + entry.key + " (" + code + ")", {}});
    }
}

void LocalizationTablesWindow::openMisses() {
    setOpen(true);
    selectMisses = true;
}

void LocalizationTablesWindow::report(const std::string& title, std::vector<std::string> lines) {
    dialogTitle = title;
    dialogLines = std::move(lines);
    openDialog = true;
}

void LocalizationTablesWindow::drawToolbar(l10n::StringTableSet& set) {
    const std::string global = selectedKey.empty() ? std::string() : set.table.ns + "." + selectedKey;
    const bool hasKey = !selectedKey.empty() && set.table.find(selectedKey);
    // one row: what does not fit goes into its menu. The popups open below, in this window's id
    bool rename = false, find = false, import = false, exportTable = false;
    responsive::OverflowBar bar("##l10nToolbar");
    const auto button = [&](const char* label, int priority, bool enabled, const char* why, bool* pressed) {
        bar.add(textfit::buttonWidth(label), priority,
                [=]() {
                    ImGui::BeginDisabled(!enabled);
                    if (ImGui::Button(label)) *pressed = true;
                    ImGui::EndDisabled();
                    if (!enabled && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", why);
                },
                [=]() {
                    if (ImGui::MenuItem(label, nullptr, false, enabled)) *pressed = true;
                    if (!enabled && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", why);
                });
    };
    const char* needsKey = "Click a key in the table first";
    button("Rename Key...", 1, hasKey, needsKey, &rename);
    button("Find References", 1, hasKey, needsKey, &find);
    button("Import...", 3, true, "", &import);
    button("Export...", 3, true, "", &exportTable);
    const char* pseudoTooltip = "A test column: the source text accented, 40% longer and in brackets, to see what a longer language does to the layout.";
    bar.add(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize("Pseudo Preview").x, 2,
            [&]() {
                ImGui::Checkbox("Pseudo Preview", &pseudoPreview);
                ImGui::SetItemTooltip("%s", pseudoTooltip);
            },
            [&]() {
                ImGui::MenuItem("Pseudo Preview", nullptr, &pseudoPreview);
                ImGui::SetItemTooltip("%s", pseudoTooltip);
            });
    bar.draw();
    if (rename) {
        std::snprintf(renameTo, sizeof(renameTo), "%s", selectedKey.c_str());
        ImGui::OpenPopup("Rename Key##l10n");
    }
    if (find) {
        std::vector<std::string> lines;
        for (const l10n::KeyReference& reference : l10n::findReferences(project->getProjectPath(), global)) {
            lines.push_back(reference.file + ":" + std::to_string(reference.line) + " (" + reference.kind + ")");
        }
        if (lines.empty()) lines.push_back("No HTML, scene or script names " + global + ".");
        report("References to " + global, lines);
    }
    if (import) ImGui::OpenPopup("Import##l10n");
    if (exportTable) {
        exportLanguages.clear();
        for (const auto& entry : set.translations) exportLanguages.push_back(entry.first);
        ImGui::OpenPopup("Export##l10n");
    }

    // Rename Key: the table and its translations, one undo step; the references it leaves are listed
    if (ImGui::BeginPopup("Rename Key##l10n")) {
        ImGui::Text("Rename %s to", global.c_str());
        ImGui::SetNextItemWidth(Theme::dpi(220.0f));
        ImGui::InputText("##renameTo", renameTo, sizeof(renameTo));
        const bool valid = l10n::isValidKey(renameTo) && !set.table.find(renameTo);
        ImGui::BeginDisabled(!valid);
        if (ImGui::Button("Rename")) {
            const std::string from = selectedKey;
            const std::string to = renameTo;
            const std::vector<l10n::KeyReference> references = l10n::findReferences(project->getProjectPath(), set.table.ns + "." + from);
            if (apply(l10n::Json::array({{{"op", "rename"}, {"key", from}, {"to", to}}}), "Rename Key " + set.table.ns + "." + from)) {
                selectedKey = to;
                std::vector<std::string> lines = {"Renamed " + set.table.ns + "." + from + " to " + set.table.ns + "." + to + " in the table and its translations."};
                if (!references.empty()) lines.push_back("Not rewritten (update them to the new key):");
                for (const l10n::KeyReference& reference : references) {
                    lines.push_back("  " + reference.file + ":" + std::to_string(reference.line) + " (" + reference.kind + ")");
                }
                report("Rename Key", lines);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        if (!valid && renameTo[0]) textfit::wrappedDisabled("Use a-z, 0-9, dots, dashes and underscores, and a key the table does not have yet.");
        ImGui::EndPopup();
    }

    // Import: a CSV or XLIFF file into this table, one undo step; the notes are listed
    if (ImGui::BeginPopup("Import##l10n")) {
        ImGui::Checkbox("Add new languages", &importAddLanguages);
        if (ImGui::Button("Choose File...")) {
            const std::string chosen = FileDialogs::openFileDialogFiltered(project->getProjectPath().string(), "Strings", "csv,xlf,xliff,tsv,txt");
            if (!chosen.empty()) {
                std::string body;
                std::string error;
                StringsFile strings;
                if (!ProjectChecks::readFile(chosen, body) || !parseStrings(body, "auto", strings, error)) {
                    report("Import", {"Could not read " + chosen + (error.empty() ? std::string() : ": " + error)});
                } else {
                    int changed = 0;
                    std::vector<StringsNote> notes;
                    const auto import = [&](l10n::StringTableSet& into, std::string&) {
                        notes = l10n::importStrings(into, strings, importAddLanguages, changed);
                        return changed > 0;
                    };
                    const bool written = l10n::editSet(project, set, import, "Import Strings " + set.table.ns, &error);
                    std::vector<std::string> lines = {"Imported " + std::to_string(changed) + " translation(s) from " + chosen + "."};
                    for (const StringsNote& note : notes) {
                        lines.push_back("  " + note.code + " " + note.key + (note.language.empty() ? "" : " (" + note.language + ")") + ": " + note.message);
                    }
                    if (!written && !error.empty()) lines.push_back("Not written: " + error);
                    report("Import", lines);
                }
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // Export: CSV (one file) or XLIFF (one file per language) of the chosen languages
    if (ImGui::BeginPopup("Export##l10n")) {
        ImGui::RadioButton("CSV", &exportFormat, 0);
        ImGui::SameLine();
        ImGui::RadioButton("XLIFF", &exportFormat, 1);
        for (const auto& entry : set.translations) {
            bool on = std::find(exportLanguages.begin(), exportLanguages.end(), entry.first) != exportLanguages.end();
            if (ImGui::Checkbox(entry.first.c_str(), &on)) {
                if (on) exportLanguages.push_back(entry.first);
                else exportLanguages.erase(std::remove(exportLanguages.begin(), exportLanguages.end(), entry.first), exportLanguages.end());
            }
        }
        ImGui::BeginDisabled(exportLanguages.empty());
        if (ImGui::Button("Export...")) {
            const std::string name = set.table.ns + (exportFormat == 0 ? ".csv" : ".xlf");
            const std::string chosen = FileDialogs::saveFileDialog(project->getProjectPath().string(), name, exportFormat == 0 ? "CSV" : "XLIFF",
                                                                   exportFormat == 0 ? "csv" : "xlf");
            if (!chosen.empty()) {
                const fs::path target = chosen;
                const std::vector<StringsExportDoc> docs = {l10n::exportDocOf(set, exportLanguages)};
                std::vector<std::string> lines;
                auto write = [&](const fs::path& file, const std::string& body) {
                    const io::WriteResult result = io::writeFileAtomic(file, body);
                    lines.push_back((result.ok() ? "Wrote " : "Could not write ") + file.generic_string() + (result.ok() ? "" : ": " + result.message));
                };
                if (exportFormat == 0) {
                    write(target, exportStringsCsv(docs, exportLanguages));
                } else {
                    for (const auto& [code, body] : exportStringsXliff(docs, exportLanguages)) {
                        write(target.parent_path() / (target.stem().string() + "." + code + ".xlf"), body);
                    }
                }
                report("Export", lines);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }
}

void LocalizationTablesWindow::drawDialogs(l10n::StringTableSet&) {
    if (openDialog) {
        ImGui::OpenPopup("Localization##l10nReport");
        openDialog = false;
    }
    // as wide as its lines, up to a readable width; a long list scrolls inside the screen
    const ImVec2 screen = ImGui::GetMainViewport()->WorkSize;
    if (ImGui::BeginPopup("Localization##l10nReport")) {
        ImGui::TextUnformatted(dialogTitle.c_str());
        ImGui::Separator();
        const float widest = std::min(responsive::em(40.0f), screen.x * 0.8f);
        float width = 0.0f;
        float height = 0.0f;
        for (const std::string& line : dialogLines) {
            const ImVec2 size = ImGui::CalcTextSize(line.c_str(), nullptr, false, widest);
            width = std::max(width, size.x);
            height += size.y + ImGui::GetStyle().ItemSpacing.y;
        }
        if (ImGui::BeginChild("##lines", ImVec2(width + ImGui::GetStyle().ScrollbarSize, std::min(height, screen.y * 0.6f)))) {
            ImGui::PushTextWrapPos(width + 1.0f);
            for (const std::string& line : dialogLines) ImGui::TextUnformatted(line.c_str());
            ImGui::PopTextWrapPos();
        }
        ImGui::EndChild();
        if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

std::string LocalizationTablesWindow::extractToTable(Project* project, const fs::path& table, const std::string& documentFile,
                                                     const std::string& text, std::string& error) {
    l10n::StringTableSet before;
    if (!l10n::loadSet(project->getProjectPath(), table, before, error)) return {};
    const fs::path html = project->getAssetsPath() / documentFile;
    std::string source;
    if (!ProjectChecks::readFile(html, source)) {
        error = documentFile + " cannot be read";
        return {};
    }
    l10n::StringTableSet after = before;
    std::string edited = source;
    std::string key;
    if (!l10n::extractText(after, edited, text, key, error)) {
        error += " (" + documentFile + ")";
        return {};
    }
    // the table's files and the document as one step
    std::vector<StringTableEditCmd::FileChange> changes;
    for (const auto& [path, body] : after.files()) {
        std::string disk;
        std::optional<std::string> was;
        if (ProjectChecks::readFile(path, disk)) was = disk;
        if (was != body) changes.push_back({path, was, body});
    }
    changes.push_back({html, source, edited});
    auto* command = new StringTableEditCmd(std::move(changes), "Extract to Table " + key, {}, project);
    if (!project->getProjectCommandHistory()->addCommandNoMerge(command)) {
        error = "the edit could not be written";
        return {};
    }
    return key;
}

void LocalizationTablesWindow::drawMisses() {
    // the documents' literal text (development builds and the editor): Extract to Table keys it
    if (selected >= 0 && selected < static_cast<int>(tables.size())) {
        int row = 0;
        for (SceneProject& sceneProject : project->getScenes()) {
            if (!sceneProject.scene) continue;
            for (Entity entity : htmlui::HtmlUIInspector::documents(sceneProject.scene)) {
                const UIDocumentComponent* document = sceneProject.scene->findComponent<UIDocumentComponent>(entity);
                if (!document) continue;
                for (const auto& [where, text] : htmlui::HtmlL10n::reportOf(sceneProject.scene, entity).literal) {
                    ImGui::PushID(row++);
                    if (ImGui::SmallButton("Extract to Table")) {
                        std::string error;
                        const std::string key = extractToTable(project, tables[selected].owner, document->filename, text, error);
                        report("Extract to Table", {key.empty() ? "Not extracted: " + error : "Added " + key + " and data-l10n-id on " + where + " in " + document->filename + "."});
                        dirty = true;
                    }
                    const std::string line = document->filename + "  " + where + ": \"" + text + "\"";
                    if (ImGui::GetContentRegionAvail().x > ImGui::GetItemRectSize().x + responsive::em(16.0f)) ImGui::SameLine();
                    ImGui::TextWrapped("%s", line.c_str());
                    ImGui::PopID();
                }
            }
        }
        if (row > 0) ImGui::Separator();
    }
    const std::vector<Localization::Miss> misses = Localization::getMisses();
    if (misses.empty()) {
        responsive::emptyState(nullptr, "Nothing missing", "Texts without a translation, unknown keys and outdated translations are listed here while the game plays.");
        return;
    }
    const float inner = responsive::tableInnerWidth(responsive::em(36.0f));
    if (ImGui::BeginTable("##misses", 5, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | (inner > 0.0f ? ImGuiTableFlags_ScrollX : 0),
                          ImVec2(0.0f, 0.0f), inner)) {
        ImGui::TableSetupScrollFreeze(1, 1);
        ImGui::TableSetupColumn("Key");
        ImGui::TableSetupColumn("Language");
        ImGui::TableSetupColumn("Kind");
        ImGui::TableSetupColumn("Where");
        ImGui::TableSetupColumn("Count", ImGuiTableColumnFlags_WidthFixed, Theme::dpi(50.0f));
        ImGui::TableHeadersRow();
        for (const Localization::Miss& miss : misses) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(miss.key.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(miss.language.c_str());
            ImGui::TableNextColumn();
            ImGui::TextColored(miss.kind == "stale" ? kReview : kMissing, "%s", miss.kind.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(miss.where.c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%u", miss.count);
        }
        ImGui::EndTable();
    }
}

void LocalizationTablesWindow::show() {
    if (!windowOpen) return;
    if (focusRequested) {
        ImGui::SetNextWindowFocus();
        focusRequested = false;
    }
    if (!ImGui::Begin(WINDOW_NAME, &windowOpen)) {
        ImGui::End();
        return;
    }
    if (dirty) reload();
    if (ImGui::BeginTabBar("##localizationTabs")) {
        if (ImGui::BeginTabItem("Tables")) {
            const bool hasTable = selected >= 0 && selected < static_cast<int>(tables.size());
            if (!hasTable) {
                for (const std::string& error : errors) textfit::wrappedColored(kMissing, error.c_str());
                if (responsive::emptyState(ICON_FA_LANGUAGE, "No String Tables", "A String Table holds the game's texts by key, with a column for every language.",
                                           {"Create String Table"}) == 0) createTable();
                l10n::StringTableSet none;
                drawDialogs(none);
            } else if (ImGui::GetContentRegionAvail().x < responsive::em(50.0f)) {
                if (tables.size() > 1 || !errors.empty()) drawTablePicker();
                drawGrid(tables[selected]);
                drawDialogs(tables[selected]);
            } else if (ImGui::BeginTable("##layout", 2, ImGuiTableFlags_Resizable)) {
                ImGui::TableSetupColumn("##list", ImGuiTableColumnFlags_WidthFixed, Theme::dpi(130.0f));
                ImGui::TableSetupColumn("##grid");
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                drawTableList();
                ImGui::TableNextColumn();
                if (selected >= 0 && selected < static_cast<int>(tables.size())) {
                    drawGrid(tables[selected]);
                    drawDialogs(tables[selected]);
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Play Misses", nullptr, selectMisses ? ImGuiTabItemFlags_SetSelected : 0)) {
            selectMisses = false;
            drawMisses();
            if (selected >= 0 && selected < static_cast<int>(tables.size())) drawDialogs(tables[selected]);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}
