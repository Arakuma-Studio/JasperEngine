// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "JobsMemoryWindow.h"

#include "io/AssetIOService.h"
#include "jobs/JobSystem.h"
#include "memory/MemoryStats.h"
#include "Theme.h"
#include "external/IconsFontAwesome6.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "window/widget/FitTable.h"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <vector>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    std::string formatBytes(uint64_t bytes) {
        char text[32];
        if (bytes >= 1024ull * 1024 * 1024)
            std::snprintf(text, sizeof(text), "%.2f GB", bytes / (1024.0 * 1024.0 * 1024.0));
        else if (bytes >= 1024ull * 1024)
            std::snprintf(text, sizeof(text), "%.2f MB", bytes / (1024.0 * 1024.0));
        else if (bytes >= 1024)
            std::snprintf(text, sizeof(text), "%.1f KB", bytes / 1024.0);
        else
            std::snprintf(text, sizeof(text), "%llu B", (unsigned long long)bytes);
        return text;
    }

    bool containsCaseInsensitive(const std::string& text, const char* pattern) {
        if (!pattern || pattern[0] == '\0')
            return true;
        const std::string needle(pattern);
        auto it = std::search(text.begin(), text.end(), needle.begin(), needle.end(), [](char a, char b) {
            return std::tolower((unsigned char)a) == std::tolower((unsigned char)b);
        });
        return it != text.end();
    }

}

void JobsMemoryWindow::setOpen(bool open) {
    if (open && !windowOpen) focusRequested = true;
    windowOpen = open;
}

void JobsMemoryWindow::show() {
    windowFocused = false;
    if (!windowOpen) return;

    if (focusRequested) {
        ImGui::SetNextWindowFocus();
        focusRequested = false;
    }
    if (!ImGui::Begin(WINDOW_NAME, &windowOpen)) {
        ImGui::End();
        return;
    }
    windowFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

    if (ImGui::BeginTabBar("##JobsMemoryTabs")) {
        if (ImGui::BeginTabItem("Jobs")) {
            drawJobs();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Memory")) {
            drawMemory();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    ImGui::End();
}

void JobsMemoryWindow::drawJobs() {
    jobs::JobSystem& system = jobs::system();
    const jobs::Stats stats = system.stats(60);

    ImGui::PushTextWrapPos(0.0f);
    ImGui::Text("%d worker(s)%s", stats.workers, stats.singleThread ? " (single-thread mode: jobs run from the frame)" : "");
    ImGui::TextDisabled("Executed %llu, stolen %llu, cancelled %llu, failed %llu, asset jobs %u",
                        (unsigned long long)stats.totals.executed, (unsigned long long)stats.totals.stolen,
                        (unsigned long long)stats.totals.cancelled, (unsigned long long)stats.totals.failed, stats.assetJobs);
    ImGui::PopTextWrapPos();

    if (Theme::foldoutHeader("Workers", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (int worker = 0; worker < stats.workers; worker++) {
            const std::vector<float> history = system.workerHistory(worker);
            const float busy = worker < (int)stats.perWorker.size() ? stats.perWorker[(size_t)worker].busyPct : 0.0f;
            char label[48];
            std::snprintf(label, sizeof(label), "je-worker-%d  %5.1f%%", worker, busy);
            ImGui::PlotLines(("##worker" + std::to_string(worker)).c_str(), history.empty() ? &busy : history.data(),
                             history.empty() ? 1 : (int)history.size(), 0, label, 0.0f, 100.0f, ImVec2(-1.0f, Theme::dpi(28.0f)));
        }
    }

    if (Theme::foldoutHeader("Lanes", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::BeginTable("##Lanes", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("Lane");
            ImGui::TableSetupColumn("Queued");
            ImGui::TableSetupColumn("Running");
            ImGui::TableHeadersRow();
            for (size_t lane = 0; lane < jobs::kLaneCount; lane++) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(jobs::laneName((jobs::Lane)lane));
                ImGui::TableNextColumn();
                ImGui::Text("%u", stats.lanes[lane].queued);
                ImGui::TableNextColumn();
                ImGui::Text("%u", stats.lanes[lane].running);
            }
            ImGui::EndTable();
        }
        ImGui::PushTextWrapPos(0.0f);
        ImGui::Text("Background gate: %d / %d taken, Heavy %d / %d, %d reserved for the frame",
                    stats.gate.taken, stats.gate.max, stats.gate.heavyTaken, stats.gate.heavyMax, stats.gate.reserve);
        ImGui::TextDisabled("Peak over the window: %d taken, Heavy %d", stats.gate.peakTaken, stats.gate.peakHeavyTaken);
        ImGui::PopTextWrapPos();
    }

    if (Theme::foldoutHeader("Channels", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::BeginTable("##Channels", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("Channel");
            ImGui::TableSetupColumn("Queued");
            ImGui::TableSetupColumn("Running");
            ImGui::TableSetupColumn("Cap");
            ImGui::TableHeadersRow();
            for (const jobs::ChannelStats& channel : stats.channels) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(channel.name);
                ImGui::TableNextColumn();
                ImGui::Text("%u", channel.queued);
                ImGui::TableNextColumn();
                ImGui::Text("%u", channel.running);
                ImGui::TableNextColumn();
                ImGui::Text("%u", channel.cap);
            }
            ImGui::EndTable();
        }
        ImGui::TextDisabled("%u blocking thread(s)", stats.blockingThreads);
    }

    if (Theme::foldoutHeader("Asset I/O", ImGuiTreeNodeFlags_DefaultOpen)) {
        AssetIOService& io = AssetIOService::instance();
        const AssetIOService::IOStats ioStats = io.stats();
        ImGui::PushTextWrapPos(0.0f);
        ImGui::Text("%d reader thread(s)%s. Queued: Critical %u, High %u, Normal %u, Low %u", ioStats.readers,
                    ioStats.inlineMode ? " (reads run in the decode job)" : "",
                    ioStats.queuedByPriority[(size_t)IOPriority::Critical], ioStats.queuedByPriority[(size_t)IOPriority::High],
                    ioStats.queuedByPriority[(size_t)IOPriority::Normal], ioStats.queuedByPriority[(size_t)IOPriority::Low]);
        ImGui::PopTextWrapPos();
        FitTable table("##Reads", {{"File", 8.0f, FitTable::MAIN}, {"Priority", 4.5f, 10}, {"State", 4.5f, 20}, {"##Cancel", 4.0f, FitTable::KEEP}});
        if (!ioStats.inFlight.empty() && table.begin(ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
                                                     ImVec2(0.0f, Theme::dpi(160.0f)))) {
            for (const AssetIOService::ReadInfo& read : ioStats.inFlight) {
                table.nextRow([&](int column) -> std::string {
                    switch (column) {
                        case 0: return read.path;
                        case 1: return ioPriorityName(read.priority);
                        case 2: return read.claimed ? "Reading" : "Queued";
                        default: return "";
                    }
                });
                ImGui::TableNextColumn();
                table.text(read.path, true);
                if (ImGui::TableNextColumn())
                    ImGui::TextUnformatted(ioPriorityName(read.priority));
                if (ImGui::TableNextColumn())
                    ImGui::TextUnformatted(read.claimed ? "Reading" : "Queued");
                ImGui::TableNextColumn();
                ImGui::PushID((int)read.id);
                if (ImGui::SmallButton("Cancel"))
                    io.cancelRead(read.id);
                ImGui::PopID();
            }
            table.end();
        }
    }
}

void JobsMemoryWindow::drawMemory() {
    std::vector<memory::StatsEntry> entries = memory::snapshot();

    uint64_t totals[3] = {0, 0, 0};
    for (const memory::StatsEntry& entry : entries)
        totals[(size_t)entry.residency] += entry.current;
    ImGui::TextWrapped("CPU %s, GPU %s, Mapped %s", formatBytes(totals[0]).c_str(), formatBytes(totals[1]).c_str(), formatBytes(totals[2]).c_str());

    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##MemoryFilter", ICON_FA_MAGNIFYING_GLASS " Search by name", filter, sizeof(filter));

    entries.erase(std::remove_if(entries.begin(), entries.end(), [this](const memory::StatsEntry& entry) {
        return !containsCaseInsensitive(entry.name, filter);
    }), entries.end());

    const ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Sortable
        | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable;
    const ImGuiTableColumnFlags number = ImGuiTableColumnFlags_PreferSortDescending;
    FitTable table("##MemoryStats", {{"Name", 10.0f, FitTable::MAIN},
                                     {"Kind", 4.5f, 20},
                                     {"Residency", 4.5f, 30},
                                     {"Current", 5.0f, 60, number},
                                     {"Peak", 5.0f, 50, number},
                                     {"Capacity", 5.0f, 10, number},
                                     {"Count", 4.0f, 40, number}});
    table.sortedBy(3, false);
    if (!table.begin(flags))
        return;

    if (const ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs()) {
        if (specs->SpecsCount > 0) {
            const int column = specs->Specs[0].ColumnIndex;
            const bool ascending = specs->Specs[0].SortDirection == ImGuiSortDirection_Ascending;
            std::sort(entries.begin(), entries.end(), [column, ascending](const memory::StatsEntry& a, const memory::StatsEntry& b) {
                auto compare = [](auto x, auto y) { return x < y ? -1 : (y < x ? 1 : 0); };
                int order = 0;
                switch (column) {
                    case 0: order = compare(a.name, b.name); break;
                    case 1: order = compare((int)a.kind, (int)b.kind); break;
                    case 2: order = compare((int)a.residency, (int)b.residency); break;
                    case 4: order = compare(a.peak, b.peak); break;
                    case 5: order = compare(a.capacity, b.capacity); break;
                    case 6: order = compare(a.count, b.count); break;
                    default: order = compare(a.current, b.current); break;
                }
                if (order == 0)
                    order = compare(a.name, b.name);
                return ascending ? order < 0 : order > 0;
            });
        }
    }

    for (const memory::StatsEntry& entry : entries) {
        auto value = [&](int column) -> std::string {
            switch (column) {
                case 1: return memory::kindName(entry.kind);
                case 2: return memory::residencyName(entry.residency);
                case 3: return formatBytes(entry.current);
                case 4: return formatBytes(entry.peak);
                case 5: return entry.capacity ? formatBytes(entry.capacity) : std::string("-");
                case 6: return std::to_string(entry.count);
                default: return entry.name;
            }
        };
        table.nextRow(value);
        for (int column = 0; column < 7; column++) {
            if (ImGui::TableNextColumn())
                table.text(value(column));
        }
    }
    table.end();
}
