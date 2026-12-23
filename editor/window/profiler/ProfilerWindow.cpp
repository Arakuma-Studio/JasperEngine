// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "ProfilerWindow.h"
#include "DrawSourceLookup.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "render/RenderCost.h"
#include "diag/HangWatchdog.h"
#include "pool/TextureDataPool.h"
#include "render/SystemRender.h"

#include "App.h"
#include "Backend.h"
#include "Theme.h"
#include "widget/CanvasNavigation.h"
#include "window/widget/FitTable.h"
#include "external/IconsFontAwesome6.h"
#include "profiler/FrameTimes.h"
#include "profiler/LoadTiming.h"
#include "render/SystemRender.h"

#include "imgui.h"
#include "imgui_internal.h"
#include "nfd.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <unordered_map>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    const int BUDGETS[] = {0, 30, 60, 90, 120, 144, 240};

    ImU32 categoryColor(size_t category){
        static const ImU32 colors[profiler::CATEGORY_COUNT] = {
            IM_COL32(102, 187, 106, 255),   // Rendering
            IM_COL32(66, 165, 245, 255),    // Scripts
            IM_COL32(255, 167, 38, 255),    // Physics
            IM_COL32(171, 71, 188, 255),    // Animation
            IM_COL32(38, 198, 218, 255),    // UI
            IM_COL32(255, 238, 88, 255),    // Loading
            IM_COL32(38, 166, 154, 255),    // Jobs
            IM_COL32(120, 120, 120, 255),   // Wait
            IM_COL32(176, 176, 176, 255),   // Other
        };
        return colors[std::min(category, profiler::CATEGORY_COUNT - 1)];
    }

    // the GPU Usage chart's pass families, from the pass labels
    const char* const FAMILIES[] = {"Shadows", "Depth prepass", "GBuffer", "Opaque", "Transparent", "SSAO", "SSR",
                                    "Bloom", "PostFX", "Atmosphere", "UI", "Other"};
    constexpr size_t FAMILY_COUNT = sizeof(FAMILIES) / sizeof(FAMILIES[0]);

    std::string lower(std::string text){
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c){ return (char)std::tolower(c); });
        return text;
    }

    size_t familyOf(const std::string& label){
        const std::string name = lower(label);
        auto has = [&](const char* word){ return name.find(word) != std::string::npos; };
        if (has("shadow")) return 0;
        if (has("depth")) return 1;
        if (has("gbuffer")) return 2;
        if (has("transparent")) return 4;
        if (has("ssao")) return 5;
        if (has("ssr")) return 6;
        if (has("bloom")) return 7;
        if (has("post") || has("fxaa") || has("uber") || has("composite") || has("blit") || has("lut")) return 8;
        if (has("fog") || has("cloud") || has("atmos") || has("sky")) return 9;
        if (has("ui") || has("html") || has("rml")) return 10;
        if (has("camera") || has("scene") || has("opaque") || has("main")) return 3;
        return 11;
    }

    ImU32 familyColor(size_t family){
        static const ImU32 colors[FAMILY_COUNT] = {
            IM_COL32(120, 144, 156, 255), IM_COL32(141, 110, 99, 255), IM_COL32(92, 107, 192, 255), IM_COL32(102, 187, 106, 255),
            IM_COL32(77, 182, 172, 255), IM_COL32(255, 202, 40, 255), IM_COL32(240, 98, 146, 255), IM_COL32(255, 138, 101, 255),
            IM_COL32(186, 104, 200, 255), IM_COL32(79, 195, 247, 255), IM_COL32(38, 198, 218, 255), IM_COL32(176, 176, 176, 255),
        };
        return colors[std::min(family, FAMILY_COUNT - 1)];
    }

    ImU32 seriesColor(size_t index){
        static const ImU32 colors[] = {IM_COL32(66, 165, 245, 255), IM_COL32(255, 167, 38, 255), IM_COL32(102, 187, 106, 255),
                                       IM_COL32(239, 83, 80, 255), IM_COL32(171, 71, 188, 255), IM_COL32(38, 198, 218, 255)};
        return colors[index % (sizeof(colors) / sizeof(colors[0]))];
    }

    std::string formatBytes(double bytes){
        char text[32];
        if (bytes >= 1024.0 * 1024.0 * 1024.0)
            std::snprintf(text, sizeof(text), "%.2f GB", bytes / (1024.0 * 1024.0 * 1024.0));
        else if (bytes >= 1024.0 * 1024.0)
            std::snprintf(text, sizeof(text), "%.1f MB", bytes / (1024.0 * 1024.0));
        else if (bytes >= 1024.0)
            std::snprintf(text, sizeof(text), "%.1f KB", bytes / 1024.0);
        else
            std::snprintf(text, sizeof(text), "%.0f B", bytes);
        return text;
    }

    bool containsText(const std::string& text, const char* pattern){
        if (!pattern || !pattern[0])
            return true;
        return lower(text).find(lower(pattern)) != std::string::npos;
    }

    float monitorValue(const profiler::Frame& frame, const std::vector<std::string>& names, const char* name){
        for (size_t i = 0; i < names.size() && i < frame.monitorValues.size(); i++){
            if (names[i] == name)
                return frame.monitorValues[i];
        }
        return std::nanf("");
    }

    // a table takes the rest of its pane, and at least a few rows: the pane scrolls then
    ImVec2 restOfPane(){
        return ImVec2(0.0f, std::max(ImGui::GetContentRegionAvail().y, responsive::em(9.0f)));
    }

    const ImGuiTableFlags TABLE_FLAGS = ImGuiTableFlags_Resizable | ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg |
                                        ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY;
    // the largest first at the first click, as Unity's Profiler
    const ImGuiTableColumnFlags NUMBER = ImGuiTableColumnFlags_PreferSortDescending;

    // the stored order follows the header's clicks; true when it changed
    bool readSort(int& column, bool& ascending, int columnCount){
        ImGuiTableSortSpecs* sort = ImGui::TableGetSortSpecs();
        if (!sort || !sort->SpecsDirty || sort->SpecsCount <= 0)
            return false;
        column = std::clamp((int)sort->Specs[0].ColumnIndex, 0, columnCount - 1);
        ascending = sort->Specs[0].SortDirection == ImGuiSortDirection_Ascending;
        sort->SpecsDirty = false;
        return true;
    }

    std::string profilerNumber(const char* text, double value){
        char out[48];
        std::snprintf(out, sizeof(out), text, value);
        return out;
    }

    // a chart's colours with their values in the selected frame
    void profilerLegend(const std::vector<std::pair<ImU32, std::string>>& items){
        const float square = std::floor(ImGui::GetFontSize() * 0.6f);
        responsive::Flow row;
        for (const auto& [color, text] : items){
            row.next(square + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(text.c_str()).x);
            ImGui::BeginGroup();
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float y = at.y + std::floor((ImGui::GetTextLineHeight() - square) * 0.5f);
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(at.x, y), ImVec2(at.x + square, y + square), color);
            ImGui::Dummy(ImVec2(square, ImGui::GetTextLineHeight()));
            ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
            ImGui::TextUnformatted(text.c_str());
            ImGui::EndGroup();
        }
    }

    // A chart of one value stack per frame: bars left to right, the newest at the right end, the
    // budget line, the selected frame's marker. Returns the frame index clicked, else -1.
    int drawChart(const char* id, const std::vector<const profiler::Frame*>& frames, size_t stackSize,
                  const std::function<void(const profiler::Frame&, std::vector<float>&)>& values,
                  const std::function<ImU32(size_t)>& colors, float maxValue, float budget, int selectedIndex,
                  const std::function<std::string(const profiler::Frame&, const std::vector<float>&)>& tooltip){
        const ImVec2 size(ImGui::GetContentRegionAvail().x, Theme::dpi(64.0f));
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton(id, size);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(28, 28, 28, 255));
        if (frames.empty() || maxValue <= 0.0f)
            return -1;
        const size_t visible = std::min<size_t>(frames.size(), std::max<size_t>(1, (size_t)(size.x / Theme::dpi(2.0f))));
        const size_t first = frames.size() - visible;
        const float barWidth = size.x / (float)visible;
        std::vector<float> stack(stackSize, 0.0f);
        for (size_t i = first; i < frames.size(); i++){
            values(*frames[i], stack);
            float bottom = origin.y + size.y;
            const float x0 = origin.x + (float)(i - first) * barWidth;
            for (size_t k = 0; k < stackSize; k++){
                if (!(stack[k] > 0.0f))
                    continue;
                const float h = std::min(stack[k] / maxValue, 1.0f) * size.y;
                draw->AddRectFilled(ImVec2(x0, bottom - h), ImVec2(x0 + std::max(barWidth - 0.5f, 1.0f), bottom), colors(k));
                bottom -= h;
            }
        }
        if (budget > 0.0f && budget < maxValue){
            const float y = origin.y + size.y - budget / maxValue * size.y;
            draw->AddLine(ImVec2(origin.x, y), ImVec2(origin.x + size.x, y), IM_COL32(255, 255, 255, 140), 1.0f);
        }
        char label[48];
        std::snprintf(label, sizeof(label), "%.2f", maxValue);
        draw->AddText(ImVec2(origin.x + 3.0f, origin.y + 1.0f), IM_COL32(200, 200, 200, 160), label);
        if (selectedIndex >= (int)first){
            const float x = origin.x + ((float)(selectedIndex - (int)first) + 0.5f) * barWidth;
            draw->AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + size.y), IM_COL32(255, 255, 255, 230), 1.5f);
        }
        int hovered = -1;
        if (ImGui::IsItemHovered()){
            hovered = (int)first + std::clamp((int)((ImGui::GetIO().MousePos.x - origin.x) / barWidth), 0, (int)visible - 1);
            values(*frames[(size_t)hovered], stack);
            ImGui::SetTooltip("%s", tooltip(*frames[(size_t)hovered], stack).c_str());
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                return hovered;
        }
        return -1;
    }

}

ProfilerWindow::ProfilerWindow(App* app): app(app){
}

void ProfilerWindow::setOpen(bool open){
    if (open && !windowOpen)
        focusRequested = true;
    windowOpen = open;
}

bool ProfilerWindow::isRecording() const{
    return profiler::isEnabled();
}

void ProfilerWindow::setRecording(bool recording){
    profiler::setEnabled(recording);
    if (recording && !gpuHeld){
        SystemRender::acquireGpuTiming();
        profiler::setGpuSemantics(SystemRender::getGpuTimingState().semantics);
        gpuHeld = true;
    }else if (!recording && gpuHeld){
        SystemRender::releaseGpuTiming();
        gpuHeld = false;
    }
    if (recording)
        target = 0;
}

bool ProfilerWindow::loadCapture(const std::string& path, std::string& error){
    const profiler::CaptureId id = profiler::loadCapture(path, error);
    if (!id)
        return false;
    target = id;
    selectedFrame = 0;
    statusMessage = "Loaded " + path;
    return true;
}

void ProfilerWindow::setTarget(uint32_t captureId){
    target = captureId;
    selectedFrame = 0;
}

void ProfilerWindow::selectFrame(uint64_t frame){
    selectedFrame = frame;
}

void ProfilerWindow::stepFrame(int frameSteps){
    const std::vector<const profiler::Frame*> list = frames();
    const profiler::Frame* shown = currentFrame(list);
    if (!shown)
        return;
    const auto at = std::find(list.begin(), list.end(), shown) - list.begin() + frameSteps;
    if (at >= (std::ptrdiff_t)list.size())
        selectedFrame = 0;
    else
        selectedFrame = list[(size_t)std::max<std::ptrdiff_t>(at, 0)]->index;
}

void ProfilerWindow::fitScope(){
    selected = Module::Cpu;
    if (settings.cpuView != 1){
        settings.cpuView = 1;
        storeSettings();
    }
    fitRequested = true;
}

size_t ProfilerWindow::targetFrameCount() const{
    return frames().size();
}

std::vector<const profiler::Frame*> ProfilerWindow::frames() const{
    std::vector<const profiler::Frame*> out;
    if (target){
        if (const std::vector<profiler::Frame>* captured = profiler::captureFrames(target)){
            for (const profiler::Frame& frame : *captured)
                out.push_back(&frame);
        }
        return out;
    }
    for (size_t i = 0; i < profiler::frameCount(); i++)
        out.push_back(profiler::frameAt(i));
    return out;
}

const profiler::Frame* ProfilerWindow::currentFrame(const std::vector<const profiler::Frame*>& list) const{
    if (list.empty())
        return nullptr;
    if (selectedFrame){
        for (auto it = list.rbegin(); it != list.rend(); ++it){
            if ((*it)->index == selectedFrame)
                return *it;
        }
    }
    return list.back();
}

std::string ProfilerWindow::nameOf(uint32_t nameId) const{
    return target ? profiler::captureNameOf(target, nameId) : profiler::nameOf(nameId);
}

std::vector<profiler::ThreadInfo> ProfilerWindow::threadList() const{
    return target ? profiler::captureThreads(target) : profiler::threads();
}

std::vector<std::string> ProfilerWindow::monitorNameList() const{
    return target ? profiler::captureMonitorNames(target) : profiler::monitorNames();
}

void ProfilerWindow::storeSettings(){
    AppSettings::setProfilerSettings(settings);
}

void ProfilerWindow::show(){
    windowFocused = false;
    if (!windowOpen){
        if (gpuHeld && !profiler::isEnabled()){
            SystemRender::releaseGpuTiming();
            gpuHeld = false;
        }
        return;
    }
    if (!settingsLoaded){
        settings = AppSettings::getProfilerSettings();
        settingsLoaded = true;
    }
    if (focusRequested){
        ImGui::SetNextWindowFocus();
        focusRequested = false;
    }
    ImGui::SetNextWindowSize(Theme::dpi(ImVec2(900.0f, 640.0f)), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(WINDOW_NAME, &windowOpen)){
        ImGui::End();
        return;
    }
    windowFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    // a capture of another source ended: the GPU timing this window holds follows Record
    if (gpuHeld && !profiler::isEnabled()){
        SystemRender::releaseGpuTiming();
        gpuHeld = false;
    }

    const std::vector<const profiler::Frame*> list = frames();

    // pause on a frame over the threshold: recording stops on it
    if (!target && profiler::isEnabled() && settings.pauseOnSpike && !list.empty() &&
        list.back()->frameMs() > settings.pauseOverMs && !list.back()->partial){
        setRecording(false);
        selectedFrame = list.back()->index;
        statusMessage = "Paused on frame " + std::to_string(selectedFrame) + " (" +
                        std::to_string((int)std::lround(list.back()->frameMs())) + " ms)";
    }

    drawToolbar(list);
    ImGui::Separator();
    // the charts over the frame's details, as Unity's; beside them only in a panel too short for both
    const bool shortPanel = ImGui::GetContentRegionAvail().y < responsive::em(14.0f);
    responsive::Split split("##ProfilerPanes", &modulesShare, &shownPane, "Charts", "Details",
                            ImVec2(shortPanel ? responsive::em(20.0f) : FLT_MAX * 0.25f, responsive::em(4.8f)),
                            ImVec2(responsive::em(26.0f), responsive::em(8.0f)), 0.0f, ImGuiChildFlags_None, 0.45f);
    if (split.beginFirst())
        drawModules(list);
    split.endFirst();
    if (split.beginSecond())
        drawDetail(list);
    split.endSecond();
    ImGui::End();
    if (clearRequested) profiler::clearHistory();
    clearRequested = false;
}

void ProfilerWindow::drawToolbar(const std::vector<const profiler::Frame*>& list){
    const bool recording = profiler::isEnabled();
    const profiler::Frame* current = currentFrame(list);
    int index = -1;
    for (size_t i = 0; i < list.size(); i++){
        if (list[i] == current)
            index = (int)i;
    }
    const bool playing = app && app->getProject() && app->getProject()->isPlaySessionActive();
    const std::string live = playing ? "Play Mode" : "Editor";
    char budgetLabel[32];
    std::snprintf(budgetLabel, sizeof(budgetLabel), settings.budgetFps ? "%d fps" : "No budget", settings.budgetFps);
    const std::string targetLabel = target ? "Capture " + std::to_string(target) : live;

    // each list is a combo in the toolbar and a submenu of its "»" menu
    auto budgetItems = [&](){
        for (int fps : BUDGETS){
            char item[32];
            std::snprintf(item, sizeof(item), fps ? "%d fps (%.1f ms)" : "No budget", fps, fps ? 1000.0 / fps : 0.0);
            if (ImGui::Selectable(item, settings.budgetFps == fps)){
                settings.budgetFps = fps;
                storeSettings();
            }
        }
    };
    auto targetItems = [&](){
        if (ImGui::Selectable(live.c_str(), target == 0))
            setTarget(0);
        for (const profiler::CaptureInfo& capture : profiler::captures()){
            if (!capture.complete)
                continue;
            const std::string label = "Capture " + std::to_string(capture.id) + " (" + std::to_string(capture.framesRecorded) + " frames" +
                (capture.loaded ? ", file" : "") + ")";
            if (ImGui::Selectable(label.c_str(), target == capture.id))
                setTarget(capture.id);
        }
    };
    auto clear = [&](){
        clearRequested = true;   // after the draw: `list` points into the history
        target = 0;
        selectedFrame = 0;
    };
    // the kept frame whose Lua made the most garbage (docs/specs/profiler-attribution.md R18)
    auto worstGc = [&](){
        const profiler::Frame* worst = nullptr;
        for (const profiler::Frame* frame : list){
            if (frame->gcAllocBytes && (!worst || frame->gcAllocBytes > worst->gcAllocBytes))
                worst = frame;
        }
        if (worst){
            selectedFrame = worst->index;
            selected = Module::Cpu;
        }else{
            statusMessage = "No kept frame allocated Lua memory (GC Alloc is counted while recording).";
        }
    };
    // the frame scrub, `width` wide in all
    auto scrub = [&](float width){
        ImGui::BeginGroup();
        const float right = ImGui::GetCursorScreenPos().x + width;
        if (ImGui::ArrowButton("##Prev", ImGuiDir_Left) && index > 0)
            selectedFrame = list[(size_t)index - 1]->index;
        ImGui::SetItemTooltip("Previous Frame");
        ImGui::SameLine();
        if (ImGui::ArrowButton("##Next", ImGuiDir_Right) && index >= 0 && index + 1 < (int)list.size())
            selectedFrame = list[(size_t)index + 1]->index;
        ImGui::SetItemTooltip("Next Frame");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(right - ImGui::GetCursorScreenPos().x - ImGui::GetStyle().ItemSpacing.x - textfit::buttonWidth("Current"));
        int slider = std::max(index, 0);
        char frameLabel[64];
        std::snprintf(frameLabel, sizeof(frameLabel), current ? "Frame %llu" : "No frames", current ? (unsigned long long)current->index : 0ull);
        if (ImGui::SliderInt("##Frame", &slider, 0, std::max((int)list.size() - 1, 0), frameLabel) && !list.empty())
            selectedFrame = list[(size_t)slider]->index;
        ImGui::SameLine();
        if (ImGui::Button("Current"))
            selectedFrame = 0;
        ImGui::SetItemTooltip("Follow the newest frame");
        ImGui::EndGroup();
    };

    const ImGuiStyle& style = ImGui::GetStyle();
    const float check = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x;
    const float scrubWidth = ImGui::GetFrameHeight() * 2.0f + style.ItemSpacing.x * 3.0f + responsive::em(9.0f) + textfit::buttonWidth("Current");
    // a narrow panel has the scrub on a row of its own, across the panel
    const bool scrubRow = ImGui::GetContentRegionAvail().x < scrubWidth + responsive::em(22.0f);

    responsive::OverflowBar bar("##ProfilerToolbar");
    const char* recordLabel = recording ? ICON_FA_CIRCLE " Recording" : ICON_FA_CIRCLE " Record";
    bar.add(textfit::buttonWidth(recordLabel), 100, [&](){
        if (recording)
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.15f, 0.15f, 1.0f));
        if (ImGui::Button(recordLabel))
            setRecording(!recording);
        if (recording)
            ImGui::PopStyleColor();
        ImGui::SetItemTooltip("Record the frames' CPU scopes, GPU pass times and monitors (the editor draws while it records)");
    }, [&](){
        if (ImGui::MenuItem("Record", nullptr, recording))
            setRecording(!recording);
    });
    bar.add(textfit::buttonWidth("Clear"), 90, [&](){
        if (ImGui::Button("Clear"))
            clear();
    }, [&](){
        if (ImGui::MenuItem("Clear"))
            clear();
    });
    if (!scrubRow)
        bar.add(scrubWidth, 80, [&](){ scrub(scrubWidth); }, nullptr);
    bar.add(responsive::em(8.0f), 70, [&](){
        ImGui::SetNextItemWidth(responsive::em(8.0f));
        if (ImGui::BeginCombo("##Target", targetLabel.c_str())){
            targetItems();
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("What is shown: the live recording or a capture");
    }, [&](){
        if (ImGui::BeginMenu("Show")){
            targetItems();
            ImGui::EndMenu();
        }
    });
    bar.add(textfit::buttonWidth(ICON_FA_FOLDER_OPEN " Load"), 60, [&](){
        if (ImGui::Button(ICON_FA_FOLDER_OPEN " Load"))
            loadFromDialog();
        ImGui::SetItemTooltip("Open a saved capture (.jetrace.json)");
    }, [&](){
        if (ImGui::MenuItem("Load..."))
            loadFromDialog();
    });
    bar.add(textfit::buttonWidth(ICON_FA_FLOPPY_DISK " Save"), 60, [&](){
        if (ImGui::Button(ICON_FA_FLOPPY_DISK " Save"))
            saveTarget();
        ImGui::SetItemTooltip("Save the frames shown (.jetrace.json, which Perfetto opens too)");
    }, [&](){
        if (ImGui::MenuItem("Save..."))
            saveTarget();
    });
    bar.add(responsive::em(6.0f), 50, [&](){
        ImGui::SetNextItemWidth(responsive::em(6.0f));
        if (ImGui::BeginCombo("##Budget", budgetLabel)){
            budgetItems();
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("Frame budget: the line on the charts");
    }, [&](){
        if (ImGui::BeginMenu("Frame Budget")){
            budgetItems();
            ImGui::EndMenu();
        }
    });
    auto pauseField = [&](){
        ImGui::SetNextItemWidth(responsive::em(4.0f));
        if (ImGui::DragFloat("##Pause", &settings.pauseOverMs, 0.5f, 1.0f, 10000.0f, "%.0f ms"))
            storeSettings();
    };
    bar.add(check + ImGui::CalcTextSize("Pause on frame >").x + style.ItemSpacing.x + responsive::em(4.0f), 40, [&](){
        ImGui::BeginGroup();
        if (ImGui::Checkbox("Pause on frame >", &settings.pauseOnSpike))
            storeSettings();
        ImGui::SetItemTooltip("Stop recording on a frame longer than this");
        ImGui::SameLine();
        pauseField();
        ImGui::EndGroup();
    }, [&](){
        if (ImGui::Checkbox("Pause on frame >", &settings.pauseOnSpike))
            storeSettings();
        ImGui::SameLine();
        pauseField();
    });
    bool deep = profiler::isDeepLua();
    bar.add(check + ImGui::CalcTextSize("Deep Profile Lua").x, 30, [&](){
        if (ImGui::Checkbox("Deep Profile Lua", &deep))
            profiler::setDeepLua(deep);
        ImGui::SetItemTooltip("A scope per Lua callback (more overhead)");
    }, [&](){
        if (ImGui::MenuItem("Deep Profile Lua", nullptr, deep))
            profiler::setDeepLua(!deep);
    });
    bar.add(textfit::buttonWidth("Worst GC Alloc"), 20, [&](){
        if (ImGui::Button("Worst GC Alloc"))
            worstGc();
        ImGui::SetItemTooltip("Select the kept frame with the most GC Alloc (Lua memory allocated)");
    }, [&](){
        if (ImGui::MenuItem("Worst GC Alloc"))
            worstGc();
    });
    bar.draw();
    if (scrubRow)
        scrub(ImGui::GetContentRegionAvail().x);

    // the measurement's caveat
    if (recording && current && current->frameMs() > 0.0){
        const double overheadMs = (double)current->events / 2.0 * profiler::scopePairCostNs() / 1.0e6;
        char text[128];
        std::snprintf(text, sizeof(text), "Recording: +%.1f%% overhead (estimated, %u events)%s", overheadMs * 100.0 / current->frameMs(),
                      current->events, current->dropped ? ", events dropped: a ring was full" : "");
        responsive::pathText(text, 0.0f, true);
    }else if (!statusMessage.empty()){
        responsive::pathText(statusMessage.c_str(), 0.0f, true);
    }else if (list.empty()){
        responsive::pathText("Record to see where the frame's time goes.", 0.0f, true);
    }else{
        ImGui::TextDisabled("%zu frames", list.size());
    }
}

void ProfilerWindow::drawModules(const std::vector<const profiler::Frame*>& list){
    const float budgetMs = settings.budgetFps ? 1000.0f / (float)settings.budgetFps : 0.0f;
    const profiler::Frame* current = currentFrame(list);
    int selectedIndex = -1;
    for (size_t i = 0; i < list.size(); i++){
        if (list[i] == current)
            selectedIndex = (int)i;
    }
    const std::vector<std::string> monitorList = monitorNameList();
    int clicked = -1;

    // a narrow panel has each module's name above its chart: beside it, the name took the chart's room
    const bool nameAbove = ImGui::GetContentRegionAvail().x < responsive::em(28.0f);
    auto moduleRow = [&](Module module, const char* name, bool* shown, const std::function<int()>& chart){
        if (!*shown)
            return;
        ImGui::PushID(name);
        if (ImGui::BeginTable("##Row", nameAbove ? 1 : 2, ImGuiTableFlags_SizingFixedFit)){
            if (!nameAbove)
                ImGui::TableSetupColumn("##Name", ImGuiTableColumnFlags_WidthFixed, responsive::em(9.0f));
            ImGui::TableSetupColumn("##Chart", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(name, selected == module, 0, ImVec2(0.0f, nameAbove ? 0.0f : Theme::dpi(64.0f))))
                selected = module;
            if (ImGui::BeginPopupContextItem()){
                if (ImGui::MenuItem("Hide module")){
                    *shown = false;
                    storeSettings();
                }
                ImGui::EndPopup();
            }
            ImGui::TableNextColumn();
            const int result = chart();
            if (result >= 0){
                clicked = result;
                selected = module;
            }
            ImGui::EndTable();
        }
        ImGui::PopID();
    };

    float cpuMax = budgetMs * 1.25f;
    for (const profiler::Frame* frame : list)
        cpuMax = std::max(cpuMax, (float)frame->frameMs());
    cpuMax = std::max(cpuMax, 1.0f);
    moduleRow(Module::Cpu, "CPU Usage", &settings.showCpu, [&](){
        return drawChart("##CpuChart", list, profiler::CATEGORY_COUNT, [](const profiler::Frame& frame, std::vector<float>& out){
            for (size_t c = 0; c < profiler::CATEGORY_COUNT; c++)
                out[c] = (float)frame.categoryMs[c];
        }, categoryColor, cpuMax, budgetMs, selectedIndex, [](const profiler::Frame& frame, const std::vector<float>& values){
            std::string text = "Frame " + std::to_string(frame.index) + ": " + std::to_string(frame.frameMs()).substr(0, 6) + " ms";
            for (size_t c = 0; c < profiler::CATEGORY_COUNT; c++){
                if (values[c] > 0.005f)
                    text += "\n" + std::string(profiler::categoryName((profiler::Category)c)) + "  " + std::to_string(values[c]).substr(0, 5) + " ms";
            }
            if (frame.gcAllocBytes)
                text += "\nGC Alloc  " + formatBytes((double)frame.gcAllocBytes) + " (" + std::to_string(frame.gcAllocCount) + " calls)";
            return text;
        });
    });

    const GpuTimingState gpu = SystemRender::getGpuTimingState();
    float gpuMax = budgetMs * 1.25f;
    for (const profiler::Frame* frame : list)
        gpuMax = std::max(gpuMax, (float)frame->gpuMs);
    gpuMax = std::max(gpuMax, 0.5f);
    moduleRow(Module::Gpu, "GPU Usage", &settings.showGpu, [&](){
        if (!gpu.available && !target){
            textfit::wrappedDisabled(("GPU timing unavailable: " + gpu.reason).c_str());
            return -1;
        }
        return drawChart("##GpuChart", list, FAMILY_COUNT, [](const profiler::Frame& frame, std::vector<float>& out){
            std::fill(out.begin(), out.end(), 0.0f);
            for (const profiler::GpuPassSample& pass : frame.gpu){
                if (pass.valid && pass.viewTag == SystemRender::FRAME_STATS_FRAME)
                    out[familyOf(pass.label)] += (float)pass.gpuMs;
            }
        }, familyColor, gpuMax, budgetMs, selectedIndex, [](const profiler::Frame& frame, const std::vector<float>& values){
            std::string text = "Frame " + std::to_string(frame.index) + ": GPU " +
                (frame.gpuMs >= 0.0 ? std::to_string(frame.gpuMs).substr(0, 6) + " ms" : std::string("n/a"));
            for (size_t f = 0; f < FAMILY_COUNT; f++){
                if (values[f] > 0.0005f)
                    text += "\n" + std::string(FAMILIES[f]) + "  " + std::to_string(values[f]).substr(0, 6) + " ms";
            }
            return text;
        });
    });

    const char* const renderingSeries[] = {"Draw calls", "Passes", "Pipelines applied"};
    float renderingMax = 1.0f;
    for (const profiler::Frame* frame : list){
        for (const char* name : renderingSeries){
            const float value = monitorValue(*frame, monitorList, name);
            if (value > renderingMax)
                renderingMax = value;
        }
    }
    moduleRow(Module::Rendering, "Rendering", &settings.showRendering, [&](){
        return drawChart("##RenderingChart", list, 1, [&](const profiler::Frame& frame, std::vector<float>& out){
            out[0] = monitorValue(frame, monitorList, "Draw calls");
        }, [](size_t){ return IM_COL32(66, 165, 245, 255); }, renderingMax, 0.0f, selectedIndex,
        [&](const profiler::Frame& frame, const std::vector<float>&){
            std::string text = "Frame " + std::to_string(frame.index);
            for (const char* name : {"Draw calls", "Triangles", "Passes", "Pipelines applied", "HTML UI draws"}){
                const float value = monitorValue(frame, monitorList, name);
                if (!std::isnan(value))
                    text += "\n" + std::string(name) + "  " + std::to_string((long long)value);
            }
            return text;
        });
    });

    std::vector<std::string> vramNames;
    for (size_t c = 0; c < gpumem::CATEGORY_COUNT; c++)
        vramNames.push_back(std::string("VRAM ") + gpumem::categoryName((gpumem::Category)c));
    float memoryMax = 1.0f;
    for (const profiler::Frame* frame : list){
        const float total = monitorValue(*frame, monitorList, "VRAM estimated");
        if (total > memoryMax)
            memoryMax = total;
    }
    moduleRow(Module::Memory, "GPU Memory", &settings.showMemory, [&](){
        return drawChart("##MemoryChart", list, gpumem::CATEGORY_COUNT, [&](const profiler::Frame& frame, std::vector<float>& out){
            for (size_t c = 0; c < gpumem::CATEGORY_COUNT; c++){
                const float value = monitorValue(frame, monitorList, vramNames[c].c_str());
                out[c] = std::isnan(value) ? 0.0f : value;
            }
        }, [](size_t c){ return categoryColor(c % profiler::CATEGORY_COUNT); }, memoryMax, 0.0f, selectedIndex,
        [&](const profiler::Frame& frame, const std::vector<float>& values){
            std::string text = "Frame " + std::to_string(frame.index) + ": " + formatBytes(monitorValue(frame, monitorList, "VRAM estimated")) + " estimated";
            for (size_t c = 0; c < gpumem::CATEGORY_COUNT; c++){
                if (values[c] > 0.0f)
                    text += "\n" + std::string(gpumem::categoryName((gpumem::Category)c)) + "  " + formatBytes(values[c]);
            }
            // the textures now resident and the formats this device samples (S14 R15)
            const std::vector<TextureResidentInfo> textures = TextureDataPool::getResidentTextures();
            size_t cooked = 0;
            for (const TextureResidentInfo& texture : textures)
                cooked += texture.cooked ? 1 : 0;
            text += "\nTextures  " + std::to_string(textures.size()) + " resident (" + std::to_string(cooked) + " cooked), " +
                    formatBytes((float)TextureDataPool::getResidentBytes());
            std::string formats;
            const TextureFormatSupport support = SystemRender::getTextureFormatSupport();
            for (size_t f = 0; f < kGpuTextureFormatCount; f++){
                if (support((GpuTextureFormat)f) && gpuFormatInfo((GpuTextureFormat)f).compressed)
                    formats += (formats.empty() ? "" : " ") + std::string(gpuFormatName((GpuTextureFormat)f));
            }
            text += "\nSampled formats  " + (formats.empty() ? std::string("uncompressed only") : formats);
            return text;
        });
    });

    moduleRow(Module::Monitors, "Monitors", &settings.showMonitors, [&](){
        // each chosen series scaled to its own maximum
        std::vector<float> maxima(settings.monitors.size(), 0.0f);
        for (const profiler::Frame* frame : list){
            for (size_t m = 0; m < settings.monitors.size(); m++){
                const float value = monitorValue(*frame, monitorList, settings.monitors[m].c_str());
                if (value > maxima[m])
                    maxima[m] = value;
            }
        }
        const ImVec2 size(ImGui::GetContentRegionAvail().x, Theme::dpi(64.0f));
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##MonitorsChart", size);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(28, 28, 28, 255));
        if (list.empty())
            return -1;
        const size_t visible = std::min<size_t>(list.size(), std::max<size_t>(2, (size_t)(size.x / Theme::dpi(2.0f))));
        const size_t first = list.size() - visible;
        const float step = size.x / (float)(visible - 1 > 0 ? visible - 1 : 1);
        for (size_t m = 0; m < settings.monitors.size(); m++){
            if (maxima[m] <= 0.0f)
                continue;
            ImVec2 previous;
            bool havePrevious = false;
            for (size_t i = first; i < list.size(); i++){
                const float value = monitorValue(*list[i], monitorList, settings.monitors[m].c_str());
                if (std::isnan(value)){
                    havePrevious = false;
                    continue;
                }
                const ImVec2 point(origin.x + (float)(i - first) * step, origin.y + size.y - value / maxima[m] * (size.y - 2.0f));
                if (havePrevious)
                    draw->AddLine(previous, point, seriesColor(m), 1.5f);
                previous = point;
                havePrevious = true;
            }
        }
        float legendX = origin.x + 4.0f;
        for (size_t m = 0; m < settings.monitors.size(); m++){
            // (the tooltip names the ones without room)
            if (m > 0 && legendX + ImGui::CalcTextSize(settings.monitors[m].c_str()).x > origin.x + size.x)
                break;
            draw->AddText(ImVec2(legendX, origin.y + 2.0f), seriesColor(m), settings.monitors[m].c_str());
            legendX += ImGui::CalcTextSize(settings.monitors[m].c_str()).x + Theme::dpi(12.0f);
        }
        if (ImGui::IsItemHovered()){
            const int hovered = (int)first + std::clamp((int)std::lround((ImGui::GetIO().MousePos.x - origin.x) / step), 0, (int)visible - 1);
            std::string text = "Frame " + std::to_string(list[(size_t)hovered]->index);
            for (const std::string& name : settings.monitors){
                const float value = monitorValue(*list[(size_t)hovered], monitorList, name.c_str());
                if (!std::isnan(value))
                    text += "\n" + name + "  " + std::to_string(value).substr(0, 10);
            }
            ImGui::SetTooltip("%s", text.c_str());
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                return hovered;
        }
        return -1;
    });

    // Asset Loading: each frame's asset reads, the main thread's blocked time over the background's
    {
        std::unordered_map<uint64_t, std::pair<float, float>> readMs;
        if (!target && settings.showAssetLoading){
            for (const loadtiming::AssetRead& read : loadtiming::reads()){
                std::pair<float, float>& ms = readMs[read.frame];
                ms.first += (float)read.blockedMainMs;
                ms.second += (float)std::max(0.0, read.ms - read.blockedMainMs);
            }
        }
        float readsMax = 1.0f;
        for (const auto& [frame, ms] : readMs)
            readsMax = std::max(readsMax, ms.first + ms.second);
        moduleRow(Module::AssetLoading, "Asset Loading", &settings.showAssetLoading, [&](){
            if (target){
                textfit::wrappedDisabled("Asset reads are kept for the live recording only.");
                return -1;
            }
            return drawChart("##AssetLoadingChart", list, 2, [&](const profiler::Frame& frame, std::vector<float>& out){
                auto found = readMs.find(frame.index);
                out[0] = found != readMs.end() ? found->second.first : 0.0f;
                out[1] = found != readMs.end() ? found->second.second : 0.0f;
            }, [](size_t series){ return series == 0 ? IM_COL32(239, 83, 80, 255) : IM_COL32(120, 144, 156, 255); }, readsMax, 0.0f,
            selectedIndex, [](const profiler::Frame& frame, const std::vector<float>& values){
                std::string text = "Frame " + std::to_string(frame.index);
                const std::vector<loadtiming::AssetRead> reads = loadtiming::readsOfFrame(frame.index);
                text += "\n" + std::to_string(reads.size()) + " asset reads";
                if (values[0] > 0.0f)
                    text += "\nMain thread blocked  " + std::to_string(values[0]).substr(0, 6) + " ms";
                if (values[1] > 0.0f)
                    text += "\nBackground  " + std::to_string(values[1]).substr(0, 6) + " ms";
                for (size_t i = 0; i < reads.size() && i < 5; i++)
                    text += "\n" + reads[i].path + (reads[i].late ? "  (late)" : "");
                return text;
            });
        });
    }

    // the hidden modules come back from here
    if (!settings.showCpu || !settings.showGpu || !settings.showRendering || !settings.showMemory || !settings.showMonitors ||
        !settings.showAssetLoading){
        if (ImGui::SmallButton("Add module"))
            ImGui::OpenPopup("##AddModule");
        if (ImGui::BeginPopup("##AddModule")){
            auto item = [&](const char* name, bool& shown){
                if (!shown && ImGui::MenuItem(name)){
                    shown = true;
                    storeSettings();
                }
            };
            item("CPU Usage", settings.showCpu);
            item("GPU Usage", settings.showGpu);
            item("Rendering", settings.showRendering);
            item("GPU Memory", settings.showMemory);
            item("Monitors", settings.showMonitors);
            item("Asset Loading", settings.showAssetLoading);
            ImGui::EndPopup();
        }
    }
    if (clicked >= 0)
        selectedFrame = list[(size_t)clicked]->index;
}

void ProfilerWindow::drawDetail(const std::vector<const profiler::Frame*>& list){
    const profiler::Frame* frame = currentFrame(list);
    if (selected == Module::Memory){
        drawMemoryDetail();
    }else if (selected == Module::AssetLoading){
        drawAssetLoadingDetail(frame);
    }else if (selected == Module::Monitors){
        drawMonitorsDetail(list);
    }else if (!frame){
        if (profiler::isEnabled()){
            textfit::wrappedDisabled("Recording: the first frame comes in a moment.");
        }else{
            const int pressed = responsive::emptyState(ICON_FA_CHART_LINE, "No frame recorded", "Record to see where the frame's time goes, or load a saved capture.",
                                                       {"Start Recording", "Load Capture..."});
            if (pressed == 0)
                setRecording(true);
            else if (pressed == 1)
                loadFromDialog();
        }
    }else if (selected == Module::Cpu){
        char frameText[128];
        std::snprintf(frameText, sizeof(frameText), "Frame %llu: %.2f ms (CPU %.2f ms%s)", (unsigned long long)frame->index, frame->frameMs(),
                      frame->cpuMs, frame->partial ? ", partial: the first after Record" : "");
        responsive::Flow row;
        row.nextText(frameText);
        ImGui::AlignTextToFramePadding();
        textfit::text(frameText);
        int view = settings.cpuView;
        row.nextCheckbox("Hierarchy");
        if (ImGui::RadioButton("Hierarchy", view == 0)) view = 0;
        row.nextCheckbox("Timeline");
        if (ImGui::RadioButton("Timeline", view == 1)) view = 1;
        row.nextCheckbox("Flat");
        if (ImGui::RadioButton("Flat", view == 2)) view = 2;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Every scope name over all threads, with its totals");
        if (frame->gcAllocBytes){
            const std::string gc = "GC Alloc " + formatBytes((double)frame->gcAllocBytes) + " (" + std::to_string(frame->gcAllocCount) + " calls)";
            row.nextText(gc.c_str());
            ImGui::TextDisabled("%s", gc.c_str());
        }
        // a spike's asset reads, one click from the Asset Loading module
        if (!target){
            const std::vector<loadtiming::AssetRead> reads = loadtiming::readsOfFrame(frame->index);
            if (!reads.empty()){
                double blocked = 0.0;
                size_t late = 0;
                for (const loadtiming::AssetRead& read : reads){
                    blocked += read.blockedMainMs;
                    late += read.late ? 1 : 0;
                }
                char readText[128];
                std::snprintf(readText, sizeof(readText), "%zu asset reads (%.1f ms on the main thread%s)", reads.size(), blocked, late ? ", late" : "");
                row.nextText(readText);
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                textfit::text(readText);
                ImGui::PopStyleColor();
                row.nextSmallButton("Show##AssetReads");
                if (ImGui::SmallButton("Show##AssetReads")){
                    selected = Module::AssetLoading;
                    assetView = 1;
                    readsFrameOnly = true;
                }
            }
        }
        if (view != settings.cpuView){
            settings.cpuView = view;
            storeSettings();
        }
        // the chart's colours, while the pane has the height for them
        if (ImGui::GetContentRegionAvail().y > responsive::em(16.0f)){
            std::vector<std::pair<ImU32, std::string>> shares;
            for (size_t c = 0; c < profiler::CATEGORY_COUNT; c++){
                if (frame->categoryMs[c] > 0.005)
                    shares.emplace_back(categoryColor(c), profiler::categoryName((profiler::Category)c) + profilerNumber(" %.2f ms", frame->categoryMs[c]));
            }
            profilerLegend(shares);
        }
        if (!frame->hasDetail){
            textfit::wrappedDisabled("This frame's scopes are no longer kept (the newest 300 frames are).");
        }else if (settings.cpuView == 0){
            drawCpuHierarchy(*frame);
        }else if (settings.cpuView == 2){
            drawCpuFlat(*frame);
        }else{
            drawCpuTimeline(*frame);
        }
    }else if (selected == Module::Gpu){
        drawGpuDetail(*frame);
    }else{
        drawRenderingDetail(*frame);
    }
}

void ProfilerWindow::drawCpuHierarchy(const profiler::Frame& frame){
    const std::vector<profiler::ThreadInfo> threads = threadList();
    if (!cpuThread){
        for (const profiler::ThreadInfo& info : threads){
            if (info.main)
                cpuThread = info.id;
        }
    }
    std::string threadName = "Thread " + std::to_string(cpuThread);
    for (const profiler::ThreadInfo& info : threads){
        if (info.id == cpuThread)
            threadName = info.name;
    }
    responsive::Flow row;
    row.next(row.fieldWidth(responsive::em(11.0f)));
    ImGui::SetNextItemWidth(row.fieldWidth(responsive::em(11.0f)));
    if (ImGui::BeginCombo("##Thread", threadName.c_str())){
        for (const profiler::ThreadTimeline& timeline : frame.threads){
            std::string name = "Thread " + std::to_string(timeline.thread);
            for (const profiler::ThreadInfo& info : threads){
                if (info.id == timeline.thread)
                    name = info.name;
            }
            if (ImGui::Selectable(name.c_str(), timeline.thread == cpuThread))
                cpuThread = timeline.thread;
        }
        ImGui::EndCombo();
    }
    // the search takes what the thread leaves, down to a few letters
    const float beside = ImGui::GetContentRegionAvail().x - responsive::em(11.0f) - ImGui::GetStyle().ItemSpacing.x;
    const float searchWidth = beside >= responsive::em(5.0f) ? std::min(beside, responsive::em(14.0f)) : row.fieldWidth(responsive::em(14.0f));
    row.next(searchWidth);
    ImGui::SetNextItemWidth(searchWidth);
    ImGui::InputTextWithHint("##Search", ICON_FA_MAGNIFYING_GLASS " Search", search, sizeof(search));

    const std::vector<profiler::TreeRow> rows = profiler::buildTree(frame, cpuThread, [this](uint32_t id){ return nameOf(id); });
    // the tree: each row's children, sorted by the column
    std::map<std::string, std::vector<size_t>> children;
    for (size_t i = 0; i < rows.size(); i++){
        const size_t slash = rows[i].path.rfind('/');
        children[slash == std::string::npos ? std::string() : rows[i].path.substr(0, slash)].push_back(i);
    }
    auto ascending = [&](size_t a, size_t b){
        const profiler::TreeRow& x = rows[a];
        const profiler::TreeRow& y = rows[b];
        switch (settings.sortColumn){
            case 0: return x.name < y.name;
            case 2: return x.selfMs < y.selfMs;
            case 3: return x.calls < y.calls;
            case 4: return x.allocBytes < y.allocBytes;
            case 5: return x.allocCount < y.allocCount;
            default: return x.totalMs < y.totalMs;
        }
    };
    auto less = [&](size_t a, size_t b){
        return settings.sortAscending ? ascending(a, b) : ascending(b, a);
    };
    for (auto& [parent, list] : children)
        std::stable_sort(list.begin(), list.end(), less);
    // with a search: the matching rows and their ancestors
    std::set<std::string> visible;
    if (search[0]){
        for (const profiler::TreeRow& row : rows){
            if (!containsText(row.name, search))
                continue;
            std::string path = row.path;
            while (!path.empty()){
                visible.insert(path);
                const size_t slash = path.rfind('/');
                path = slash == std::string::npos ? std::string() : path.substr(0, slash);
            }
        }
    }
    const double frameMs = std::max(frame.frameMs(), 1e-6);
    FitTable table("##Hierarchy", {{"Name", 10.0f, FitTable::MAIN},
                                   {"Total ms", 4.5f, 70, NUMBER},
                                   {"Self ms", 4.5f, 60, NUMBER},
                                   {"Calls", 3.5f, 50, NUMBER},
                                   {"GC Alloc", 4.5f, 30, NUMBER},
                                   {"GC Alloc Calls", 5.0f, 10, NUMBER},
                                   {"Total %", 4.0f, 40, ImGuiTableColumnFlags_NoSort}});
    table.sortedBy(settings.sortColumn, settings.sortAscending);
    if (!table.begin(TABLE_FLAGS, restOfPane()))
        return;
    if (readSort(settings.sortColumn, settings.sortAscending, 6))
        storeSettings();

    // the rows the open branches show, in order: only the ones in view are drawn
    struct Line {
        size_t row;
        int depth;
        bool hasChildren;
        bool open;
    };
    std::vector<Line> lines;
    std::function<void(const std::string&, int)> addChildren = [&](const std::string& parent, int depth){
        auto it = children.find(parent);
        if (it == children.end())
            return;
        for (size_t index : it->second){
            const std::string& path = rows[index].path;
            if (search[0] && !visible.count(path))
                continue;
            const bool hasChildren = children.count(path) > 0;
            const bool open = hasChildren && (search[0] || !collapsed.count(path));
            lines.push_back({index, depth, hasChildren, open});
            if (open)
                addChildren(path, depth + 1);
        }
    };
    addChildren(std::string(), 0);

    ImGuiListClipper clipper;
    clipper.Begin((int)lines.size());
    while (clipper.Step()){
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++){
            const Line& line = lines[(size_t)i];
            const profiler::TreeRow& row = rows[line.row];
            auto value = [&](int column) -> std::string {
                switch (column){
                    case 1: return profilerNumber("%.3f", row.totalMs);
                    case 2: return profilerNumber("%.3f", row.selfMs);
                    case 3: return std::to_string(row.calls);
                    case 4: return formatBytes((double)row.allocBytes);
                    case 5: return std::to_string(row.allocCount);
                    case 6: return profilerNumber("%.1f%%", row.totalMs * 100.0 / frameMs);
                    default: return row.name;
                }
            };
            table.nextRow(value);
            ImGui::TableNextColumn();
            ImGuiTreeNodeFlags nodeFlags = ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_NoTreePushOnOpen;
            if (!line.hasChildren)
                nodeFlags |= ImGuiTreeNodeFlags_Leaf;
            if (row.path == selectedPath)
                nodeFlags |= ImGuiTreeNodeFlags_Selected;
            // a deep scope keeps room for its name: the steps get smaller past a few
            const float step = ImGui::GetStyle().IndentSpacing * (table.anyLeftOut() ? 0.4f : 1.0f);
            const float indent = std::min(step * (float)line.depth, ImGui::GetContentRegionAvail().x * 0.5f);
            if (indent > 0.0f)
                ImGui::Indent(indent);
            ImGui::SetNextItemOpen(line.open, ImGuiCond_Always);
            const float nameRoom = ImGui::GetContentRegionAvail().x - ImGui::GetTreeNodeToLabelSpacing();
            ImGui::TreeNodeEx(row.path.c_str(), nodeFlags, "%s", textfit::line(row.name, nameRoom).c_str());
            if (ImGui::IsItemToggledOpen()){
                // (a search opens every branch: it leaves the folds alone)
                if (search[0]) {}
                else if (line.open) collapsed.insert(row.path);
                else collapsed.erase(row.path);
            }else if (ImGui::IsItemClicked()){
                selectedPath = row.path;
            }
            if (indent > 0.0f)
                ImGui::Unindent(indent);
            for (int column = 1; column < 7; column++){
                if (ImGui::TableNextColumn())
                    ImGui::TextUnformatted(value(column).c_str());
            }
        }
    }
    table.end();
}

void ProfilerWindow::drawCpuFlat(const profiler::Frame& frame){
    ImGui::SetNextItemWidth(std::min(responsive::em(14.0f), ImGui::GetContentRegionAvail().x));
    ImGui::InputTextWithHint("##Search", ICON_FA_MAGNIFYING_GLASS " Search", search, sizeof(search));
    std::vector<profiler::FlatRow> rows = profiler::buildFlat(frame, [this](uint32_t id){ return nameOf(id); });
    if (search[0])
        rows.erase(std::remove_if(rows.begin(), rows.end(), [&](const profiler::FlatRow& row){ return !containsText(row.name, search); }), rows.end());
    auto ascending = [&](const profiler::FlatRow& x, const profiler::FlatRow& y){
        switch (settings.sortColumn){
            case 0: return x.name < y.name;
            case 2: return x.selfMs < y.selfMs;
            case 3: return x.calls < y.calls;
            case 4: return x.allocBytes < y.allocBytes;
            case 5: return x.allocCount < y.allocCount;
            default: return x.totalMs < y.totalMs;
        }
    };
    std::stable_sort(rows.begin(), rows.end(), [&](const profiler::FlatRow& a, const profiler::FlatRow& b){
        return settings.sortAscending ? ascending(a, b) : ascending(b, a);
    });
    FitTable table("##Flat", {{"Name", 10.0f, FitTable::MAIN},
                              {"Total ms", 4.5f, 50, NUMBER},
                              {"Self ms", 4.5f, 40, NUMBER},
                              {"Calls", 3.5f, 30, NUMBER},
                              {"GC Alloc", 4.5f, 20, NUMBER},
                              {"GC Alloc Calls", 5.0f, 10, NUMBER}});
    table.sortedBy(settings.sortColumn, settings.sortAscending);
    if (!table.begin(TABLE_FLAGS, restOfPane()))
        return;
    if (readSort(settings.sortColumn, settings.sortAscending, 6))
        storeSettings();
    ImGuiListClipper clipper;
    clipper.Begin((int)rows.size());
    while (clipper.Step()){
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++){
            const profiler::FlatRow& row = rows[(size_t)i];
            auto value = [&](int column) -> std::string {
                switch (column){
                    case 1: return profilerNumber("%.3f", row.totalMs);
                    case 2: return profilerNumber("%.3f", row.selfMs);
                    case 3: return std::to_string(row.calls);
                    case 4: return formatBytes((double)row.allocBytes);
                    case 5: return std::to_string(row.allocCount);
                    default: return row.name;
                }
            };
            table.nextRow(value);
            ImGui::TableNextColumn();
            table.text(row.name);
            for (int column = 1; column < 6; column++){
                if (ImGui::TableNextColumn())
                    ImGui::TextUnformatted(value(column).c_str());
            }
        }
    }
    table.end();
}

void ProfilerWindow::drawCpuTimeline(const profiler::Frame& frame){
    const std::vector<profiler::ThreadInfo> threads = threadList();
    responsive::Flow row;
    for (const char* hint : {"Wheel: zoom", "Drag: pan", "Click: select the scope in Hierarchy"}){
        row.nextText(hint);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        textfit::text(hint);
        ImGui::PopStyleColor();
    }
    row.nextSmallButton("Reset view");
    if (ImGui::SmallButton("Reset view")){
        timelineZoom = 1.0f;
        timelinePan = 0.0f;
    }
    const float laneHeader = ImGui::GetTextLineHeightWithSpacing();
    const float rowHeight = ImGui::GetTextLineHeight() + Theme::dpi(2.0f);
    float totalHeight = 0.0f;
    for (const profiler::ThreadTimeline& timeline : frame.threads){
        uint16_t depth = 0;
        for (const profiler::Interval& interval : timeline.intervals)
            depth = std::max(depth, interval.depth);
        totalHeight += laneHeader + rowHeight * (float)(depth + 1) + Theme::dpi(4.0f);
    }
    ImGui::BeginChild("##Timeline", ImVec2(0.0f, 0.0f), false, ImGuiWindowFlags_HorizontalScrollbar);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    ImGui::InvisibleButton("##TimelineArea", ImVec2(width, std::max(totalHeight, Theme::dpi(40.0f))));
    const bool hovered = ImGui::IsItemHovered();
    ImGuiIO& io = ImGui::GetIO();
    const double frameNs = std::max((double)(frame.endNs - frame.startNs), 1.0);
    auto xOf = [&](uint64_t ns){
        return origin.x + ((float)((double)(ns - frame.startNs) / frameNs) * width - timelinePan) * timelineZoom;
    };
    if (fitRequested){
        fitRequested = false;
        timelineZoom = 1.0f;
        timelinePan = 0.0f;
        // the longest run of the selected scope in this frame, with a tenth of its length on each side
        uint64_t start = 0, end = 0;
        for (const profiler::ThreadTimeline& timeline : frame.threads){
            if (timeline.thread != cpuThread || selectedPath.empty())
                continue;
            std::vector<std::string> stack;
            for (const profiler::Interval& interval : timeline.intervals){
                stack.resize(interval.depth);
                stack.push_back(nameOf(interval.nameId));
                std::string path;
                for (size_t i = 0; i < stack.size(); i++)
                    path += (i ? "/" : "") + stack[i];
                if (path == selectedPath && interval.endNs - interval.startNs > end - start){
                    start = interval.startNs;
                    end = interval.endNs;
                }
            }
        }
        if (end > start){
            const double length = (double)(end - start) / frameNs;
            timelineZoom = std::clamp((float)(1.0 / (length * 1.2)), 1.0f, 1000.0f);
            timelinePan = (float)(((double)start - (double)frame.startNs) / frameNs - length * 0.1) * width;
        }
    }
    // a wheel notch or a pinch's notch zooms 1.25x about the pointer; a drag or a sideways two-finger
    // drag pans (the lanes scroll with the vertical part)
    CanvasNavOptions navOptions;
    navOptions.stepped = true;
    const CanvasNav nav = canvasNavigation(ImGui::GetItemID(), hovered, navOptions);
    if (nav.zoomNotches() != 0.0f){
        // around the pointer
        const float before = (io.MousePos.x - origin.x) / timelineZoom + timelinePan;
        timelineZoom = std::clamp(timelineZoom * (nav.zoomNotches() > 0.0f ? 1.25f : 0.8f), 1.0f, 1000.0f);
        timelinePan = before - (io.MousePos.x - origin.x) / timelineZoom;
    }
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
        timelinePan -= io.MouseDelta.x / timelineZoom;
    timelinePan -= nav.panX / timelineZoom;
    timelinePan = std::clamp(timelinePan, 0.0f, std::max(0.0f, width - width / timelineZoom));

    ImDrawList* draw = ImGui::GetWindowDrawList();
    float y = origin.y;
    for (const profiler::ThreadTimeline& timeline : frame.threads){
        std::string name = "Thread " + std::to_string(timeline.thread);
        for (const profiler::ThreadInfo& info : threads){
            if (info.id == timeline.thread)
                name = info.name;
        }
        draw->AddText(ImVec2(origin.x + 2.0f, y), IM_COL32(220, 220, 220, 255), name.c_str());
        y += laneHeader;
        uint16_t maxDepth = 0;
        // the path of each interval, for the Hierarchy selection
        std::vector<std::string> stack;
        for (const profiler::Interval& interval : timeline.intervals){
            maxDepth = std::max(maxDepth, interval.depth);
            stack.resize(interval.depth);
            const std::string label = nameOf(interval.nameId);
            stack.push_back(label);
            const float x0 = xOf(interval.startNs);
            const float x1 = std::max(xOf(interval.endNs), x0 + 1.0f);
            if (x1 < origin.x || x0 > origin.x + width)
                continue;
            const float top = y + rowHeight * (float)interval.depth;
            // a colour per name, so a scope reads the same on every lane
            const ImU32 color = categoryColor(std::hash<std::string>()(label) % 7);
            draw->AddRectFilled(ImVec2(x0, top), ImVec2(x1, top + rowHeight - 1.0f), color, 1.0f);
            std::string path;
            for (size_t i = 0; i < stack.size(); i++)
                path += (i ? "/" : "") + stack[i];
            if (path == selectedPath && timeline.thread == cpuThread)
                draw->AddRect(ImVec2(x0, top), ImVec2(x1, top + rowHeight - 1.0f), IM_COL32(255, 255, 255, 255), 1.0f, 0, 2.0f);
            if (x1 - x0 > ImGui::CalcTextSize(label.c_str()).x + 4.0f)
                draw->AddText(ImVec2(x0 + 2.0f, top), IM_COL32(20, 20, 20, 255), label.c_str());
            if (hovered && io.MousePos.x >= x0 && io.MousePos.x <= x1 && io.MousePos.y >= top && io.MousePos.y < top + rowHeight){
                ImGui::SetTooltip("%s\n%.3f ms\ndepth %u%s", label.c_str(), (double)(interval.endNs - interval.startNs) / 1.0e6,
                                  interval.depth, (interval.flags & profiler::INTERVAL_CONTINUED) ? "\n(continued from the last frame)" : "");
                if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left)){
                    selectedPath = path;
                    cpuThread = timeline.thread;
                    for (size_t i = 1; i < stack.size(); i++){
                        std::string ancestor;
                        for (size_t k = 0; k < i; k++)
                            ancestor += (k ? "/" : "") + stack[k];
                        collapsed.erase(ancestor);
                    }
                }
            }
        }
        y += rowHeight * (float)(maxDepth + 1) + Theme::dpi(4.0f);
        draw->AddLine(ImVec2(origin.x, y - Theme::dpi(2.0f)), ImVec2(origin.x + width, y - Theme::dpi(2.0f)), IM_COL32(60, 60, 60, 255));
    }
    ImGui::EndChild();
}

void ProfilerWindow::drawGpuDetail(const profiler::Frame& frame){
    const GpuTimingState gpu = SystemRender::getGpuTimingState();
    ImGui::Text("Frame %llu: GPU %s", (unsigned long long)frame.index,
                frame.gpuMs >= 0.0 ? (std::to_string(frame.gpuMs).substr(0, 6) + " ms").c_str() : "n/a");
    if (!gpu.available && !target)
        textfit::wrappedColored(Theme::Colors::WarningText, ("GPU timing unavailable: " + gpu.reason).c_str());
    else if (gpu.semantics == "encoder_span")
        textfit::wrappedDisabled("Metal: encoder spans overlap; do not sum.");
    else if (gpu.semantics == "elapsed")
        textfit::wrappedDisabled("GL: one elapsed query per pass; the frame time is their sum.");
    else
        textfit::wrappedDisabled(("Timestamps at each pass's start and end (" + gpu.semantics + ").").c_str());
    textfit::wrappedDisabled("The editor's own ImGui rendering is not timed on the GPU (CPU only: Editor Render).");
    std::vector<const profiler::GpuPassSample*> passes;
    for (const profiler::GpuPassSample& pass : frame.gpu){
        if (pass.viewTag == SystemRender::FRAME_STATS_FRAME)
            passes.push_back(&pass);
    }
    FitTable table("##GpuPasses", {{"#", 2.0f, 10}, {"Pass", 10.0f, FitTable::MAIN}, {"GPU ms", 4.5f, 50}, {"CPU ms", 4.5f, 40}, {"Draws", 3.5f, 30}});
    if (!table.begin(ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable, restOfPane()))
        return;
    int index = 0;
    for (const profiler::GpuPassSample* pass : passes){
        auto value = [&](int column) -> std::string {
            switch (column){
                case 0: return std::to_string(index);
                case 2: return pass->valid ? profilerNumber("%.4f", pass->gpuMs) : std::string("-");
                case 3: return profilerNumber("%.3f", pass->cpuMs);
                case 4: return std::to_string(pass->draws);
                default: return pass->label;
            }
        };
        table.nextRow(value);
        for (int column = 0; column < 5; column++){
            if (!ImGui::TableNextColumn())
                continue;
            if (column == 1)
                table.text(pass->label);
            else
                ImGui::TextUnformatted(value(column).c_str());
        }
        index++;
    }
    table.end();
    if (index == 0)
        textfit::wrappedDisabled("No GPU pass times in this frame (they arrive a few frames late, while Record is on).");
}

void ProfilerWindow::drawRenderingDetail(const profiler::Frame& frame){
    const std::vector<std::string> names = monitorNameList();
    ImGui::Text("Frame %llu", (unsigned long long)frame.index);
    if (!ImGui::BeginTable("##Rendering", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV))
        return;
    ImGui::TableSetupColumn("Counter", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthFixed, responsive::em(6.0f));
    ImGui::TableHeadersRow();
    for (const char* name : {"Draw calls", "Instances", "Triangles", "Passes", "Pipelines applied", "Uniform bytes",
                             "Image upload bytes", "Buffer upload bytes", "HTML UI draws"}){
        const float value = monitorValue(frame, names, name);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        textfit::text(name);
        ImGui::TableNextColumn();
        if (std::isnan(value)) ImGui::TextDisabled("-");
        else if (std::strstr(name, "bytes")) ImGui::TextUnformatted(formatBytes(value).c_str());
        else ImGui::Text("%lld", (long long)value);
    }
    ImGui::EndTable();
    drawRenderObjects();
}

void ProfilerWindow::drawRenderObjects(){
    ImGui::SeparatorText("Objects");
    if (target){
        textfit::wrappedDisabled("Captures keep no draws: the Objects of the live frame show with the Editor or Play Mode target.");
        return;
    }
    if (!profiler::isEnabled()){
        textfit::wrappedDisabled("Record to see what each GameObject drew.");
        return;
    }
    // the draws name their GameObjects while this table shows (the last drawn frame, not the selected one)
    SystemRender::leaseDrawList(3);
    const RenderCostFrame cost = RenderCost::build(SystemRender::getPassList(SystemRender::FRAME_STATS_FRAME, false));
    if (!cost.drawList){
        // the views draw again with their draw records (an idle Scene view draws only on a change)
        if (app)
            app->requestContinuousFrames(0.5);
        textfit::wrappedDisabled("Waiting for a frame drawn with its draw records...");
        return;
    }
    Project* project = app ? app->getProject() : nullptr;
    struct Row {
        RenderCostRow cost;
        DrawSourceInfo info;
        bool known = false;
    };
    std::vector<Row> rows;
    rows.reserve(cost.rows.size());
    for (const RenderCostRow& entry : cost.rows){
        Row row;
        row.cost = entry;
        row.known = resolveDrawSource(project, entry.scene, entry.entity, row.info);
        if (!row.known)
            row.info.name = "Entity " + std::to_string(entry.entity);
        // the draws that merged objects: their batch, named by its first (selecting it selects that one)
        if (entry.batch)
            row.info.name = "Batch of " + std::to_string(entry.objects) + " (" + row.info.name + ", ...)";
        rows.push_back(std::move(row));
    }
    auto ascending = [&](const Row& x, const Row& y){
        switch (objectsSortColumn){
            case 0: return x.info.name < y.info.name;
            case 2: return x.cost.shadowDraws < y.cost.shadowDraws;
            case 3: return x.cost.triangles < y.cost.triangles;
            case 4: return x.cost.objects < y.cost.objects;
            default: return x.cost.draws + x.cost.depthDraws < y.cost.draws + y.cost.depthDraws;
        }
    };
    std::stable_sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b){
        return objectsSortAscending ? ascending(a, b) : ascending(b, a);
    });
    char summary[160];
    std::snprintf(summary, sizeof(summary), "Frame %llu: %u draws, %llu triangles; click a GameObject to select it", (unsigned long long)cost.frame,
                  cost.draws, (unsigned long long)cost.triangles);
    textfit::wrappedDisabled(summary);
    FitTable table("##Objects", {{"GameObject", 10.0f, FitTable::MAIN},
                                 {"Draw Calls", 4.5f, 50, NUMBER},
                                 {"Shadow Draws", 4.5f, 20, NUMBER},
                                 {"Triangles", 5.0f, 40, NUMBER},
                                 {"Objects", 4.0f, 30, NUMBER}});
    table.sortedBy(objectsSortColumn, objectsSortAscending);
    if (!table.begin(TABLE_FLAGS, restOfPane()))
        return;
    readSort(objectsSortColumn, objectsSortAscending, 5);
    auto cell = [](const RenderCostRow& row, int column) -> std::string {
        switch (column){
            case 1: return std::to_string(row.draws + row.depthDraws);
            case 2: return std::to_string(row.shadowDraws);
            case 3: return std::to_string(row.triangles);
            case 4: return std::to_string(row.objects);
            default: return std::string();
        }
    };
    auto cells = [&](const RenderCostRow& row){
        for (int column = 1; column < 5; column++){
            if (ImGui::TableNextColumn())
                ImGui::TextUnformatted(cell(row, column).c_str());
        }
    };
    for (size_t i = 0; i < rows.size(); i++){
        const Row& row = rows[i];
        table.nextRow([&](int column){ return column == 0 ? row.info.name + (row.known ? " (" + row.info.sceneName + ")" : "") : cell(row.cost, column); });
        ImGui::TableNextColumn();
        ImGui::PushID((int)i);
        // its ## id names it for find_ui_item
        const std::string label = FitTable::label(row.info.name, ImGui::GetContentRegionAvail().x, "prof-object-" + row.info.name);
        if (ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_SpanAllColumns | (row.known ? 0 : ImGuiSelectableFlags_Disabled)) && row.known)
            selectDrawSource(project, row.cost.scene, row.cost.entity);
        if (row.known && !table.anyLeftOut() && ImGui::IsItemHovered())
            ImGui::SetTooltip("Select %s (%s)", row.info.name.c_str(), row.info.sceneName.c_str());
        ImGui::PopID();
        cells(row.cost);
    }
    const std::string unattributed = "Unattributed (sky, post-processing, UI, overlays)";
    table.nextRow([&](int column){ return column == 0 ? unattributed : cell(cost.unattributed, column); });
    ImGui::TableNextColumn();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    table.text(unattributed);
    ImGui::PopStyleColor();
    cells(cost.unattributed);
    table.end();
}

void ProfilerWindow::drawAssetLoadingDetail(const profiler::Frame* frame){
    responsive::Flow row;
    row.nextCheckbox("Loads");
    if (ImGui::RadioButton("Loads", assetView == 0)) assetView = 0;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Each scene load and the startup: phases, first frame, the assets read for it");
    row.nextCheckbox("Asset Reads");
    if (ImGui::RadioButton("Asset Reads", assetView == 1)) assetView = 1;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Every asset read while recording; late ones happened during gameplay outside a load the game asked for");
    if (target){
        textfit::wrappedDisabled("Asset reads and loads are kept for the live recording only.");
        return;
    }
    if (assetView == 0)
        drawLoadsView();
    else
        drawAssetReadsView(frame);
}

void ProfilerWindow::drawLoadsView(){
    const std::vector<loadtiming::LoadRecord> loads = loadtiming::loads();
    if (loads.empty()){
        textfit::wrappedDisabled("No load timed yet: each scene load and Play's start are timed (the last eight are kept).");
        return;
    }
    if (!selectedLoad || std::none_of(loads.begin(), loads.end(), [&](const loadtiming::LoadRecord& r){ return r.id == selectedLoad; }))
        selectedLoad = loads.back().id;
    auto ms = [](double value){
        char text[32];
        if (value < 0.0)
            std::snprintf(text, sizeof(text), "-");
        else
            std::snprintf(text, sizeof(text), "%.1f ms", value);
        return std::string(text);
    };
    FitTable list("##Loads", {{"Load", 9.0f, FitTable::MAIN}, {"Total", 5.0f, 40}, {"First Frame", 5.0f, 30}, {"Main Thread Stall", 5.0f, 20}, {"Settled", 5.0f, 10}});
    if (list.begin(ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)){
        for (auto it = loads.rbegin(); it != loads.rend(); ++it){
            const loadtiming::LoadRecord& record = *it;
            const std::string name = (record.kind == loadtiming::Kind::Startup ? "Startup  " : "") + record.scene + (record.finished ? "" : "  (in progress)");
            auto value = [&](int column) -> std::string {
                switch (column){
                    case 1: return ms(record.totalMs);
                    case 2: return ms(record.firstFrameMs);
                    case 3: return ms(record.mainStallMs);
                    case 4: return ms(record.settledMs);
                    default: return name;
                }
            };
            list.nextRow(value);
            ImGui::TableNextColumn();
            const std::string label = FitTable::label(name, ImGui::GetContentRegionAvail().x, "load" + std::to_string(record.id), true);
            if (ImGui::Selectable(label.c_str(), record.id == selectedLoad, ImGuiSelectableFlags_SpanAllColumns))
                selectedLoad = record.id;
            for (int column = 1; column < 5; column++){
                if (ImGui::TableNextColumn())
                    ImGui::TextUnformatted(value(column).c_str());
            }
        }
        list.end();
    }
    loadtiming::LoadRecord record;
    if (!loadtiming::findLoad(selectedLoad, record))
        return;

    // the phase waterfall: one bar per phase on the load's time axis
    ImGui::SeparatorText("Phases");
    double end = 1.0;
    for (const loadtiming::Phase& phase : record.phases)
        end = std::max(end, phase.startMs + phase.ms);
    const float phaseRoom = ImGui::GetContentRegionAvail().x;
    const float labelWidth = std::min(responsive::em(9.0f), std::floor(phaseRoom * 0.4f));
    const float barArea = std::max(responsive::em(2.0f), phaseRoom - labelWidth - ImGui::CalcTextSize("99999.9 ms").x - Theme::dpi(8.0f));
    const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    for (size_t i = 0; i < record.phases.size(); i++){
        const loadtiming::Phase& phase = record.phases[i];
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImGui::TextUnformatted(textfit::line(phase.name, labelWidth - Theme::dpi(6.0f)).c_str());
        const float x0 = origin.x + labelWidth + (float)(phase.startMs / end) * barArea;
        const float x1 = std::max(x0 + 2.0f, origin.x + labelWidth + (float)((phase.startMs + phase.ms) / end) * barArea);
        const ImU32 color = phase.mainThread ? IM_COL32(239, 83, 80, 255) : IM_COL32(66, 165, 245, 255);
        draw->AddRectFilled(ImVec2(x0, origin.y + 2.0f), ImVec2(x1, origin.y + rowHeight - 3.0f), color, 2.0f);
        char text[48];
        std::snprintf(text, sizeof(text), "%.1f ms", phase.ms);
        draw->AddText(ImVec2(origin.x + labelWidth + barArea + Theme::dpi(8.0f), origin.y), IM_COL32(200, 200, 200, 255), text);
        if (ImGui::IsMouseHoveringRect(ImVec2(origin.x, origin.y), ImVec2(origin.x + labelWidth + barArea, origin.y + rowHeight)))
            ImGui::SetTooltip("%s: %.1f ms from %.1f ms (%s)", phase.name.c_str(), phase.ms, phase.startMs,
                              phase.mainThread ? "the main thread did nothing else" : "frames went on");
    }
    textfit::wrappedDisabled("Red: the main thread was held; blue: frames went on meanwhile.");
    const loadtiming::PendingWork& pending = record.pendingAtFirstFrame;
    if (pending.any()){
        char text[160];
        std::snprintf(text, sizeof(text), "Still pending at the first frame: %u uploads, %u shaders, %u pipelines, %u textures", pending.uploads,
                      pending.shaders, pending.pipelines, pending.textures);
        textfit::wrappedDisabled(text);
    }

    // its assets
    ImGui::SeparatorText("Assets");
    std::vector<loadtiming::AssetCost> assets = record.assets;
    auto ascending = [&](const loadtiming::AssetCost& x, const loadtiming::AssetCost& y){
        switch (loadAssetsSortColumn){
            case 0: return x.path < y.path;
            case 2: return x.backgroundMs < y.backgroundMs;
            case 3: return x.bytes < y.bytes;
            case 4: return x.reads < y.reads;
            default: return x.mainMs < y.mainMs;
        }
    };
    std::stable_sort(assets.begin(), assets.end(), [&](const loadtiming::AssetCost& a, const loadtiming::AssetCost& b){
        return loadAssetsSortAscending ? ascending(a, b) : ascending(b, a);
    });
    FitTable table("##LoadAssets", {{"Asset", 10.0f, FitTable::MAIN},
                                    {"Main Thread ms", 5.0f, 40, NUMBER},
                                    {"Background ms", 5.0f, 20, NUMBER},
                                    {"Bytes", 5.0f, 30, NUMBER},
                                    {"Reads", 3.5f, 10, NUMBER}});
    table.sortedBy(loadAssetsSortColumn, loadAssetsSortAscending);
    if (!table.begin(TABLE_FLAGS, restOfPane()))
        return;
    readSort(loadAssetsSortColumn, loadAssetsSortAscending, 5);
    for (const loadtiming::AssetCost& asset : assets){
        auto value = [&](int column) -> std::string {
            switch (column){
                case 1: return profilerNumber("%.2f", asset.mainMs);
                case 2: return profilerNumber("%.2f", asset.backgroundMs);
                case 3: return formatBytes((double)asset.bytes);
                case 4: return std::to_string(asset.reads);
                default: return asset.path;
            }
        };
        table.nextRow(value);
        ImGui::TableNextColumn();
        table.text(asset.path, true);
        for (int column = 1; column < 5; column++){
            if (ImGui::TableNextColumn())
                ImGui::TextUnformatted(value(column).c_str());
        }
    }
    table.end();
}

void ProfilerWindow::drawAssetReadsView(const profiler::Frame* frame){
    responsive::Flow row;
    row.nextCheckbox("Selected Frame Only");
    ImGui::Checkbox("Selected Frame Only", &readsFrameOnly);
    row.nextSmallButton("Clear##AssetReads");
    if (ImGui::SmallButton("Clear##AssetReads"))
        loadtiming::clearReads();
    std::vector<loadtiming::AssetRead> reads = loadtiming::reads();
    if (readsFrameOnly && frame){
        reads.erase(std::remove_if(reads.begin(), reads.end(), [&](const loadtiming::AssetRead& read){ return read.frame != frame->index; }),
                    reads.end());
    }
    if (reads.empty()){
        textfit::wrappedDisabled(readsFrameOnly ? "No asset read in the selected frame." :
                                 "No asset read recorded: they are recorded while the profiler records (Record).");
        return;
    }
    auto ascending = [&](const loadtiming::AssetRead& x, const loadtiming::AssetRead& y){
        switch (readsSortColumn){
            case 1: return x.path < y.path;
            case 2: return x.ms < y.ms;
            case 3: return x.blockedMainMs < y.blockedMainMs;
            case 4: return x.thread < y.thread;
            case 5: return x.repeat < y.repeat;
            case 6: return x.late < y.late;
            default: return x.frame < y.frame;
        }
    };
    std::stable_sort(reads.begin(), reads.end(), [&](const loadtiming::AssetRead& a, const loadtiming::AssetRead& b){
        return readsSortAscending ? ascending(a, b) : ascending(b, a);
    });
    FitTable table("##AssetReads", {{"Frame", 4.0f, 60},
                                    {"Asset", 10.0f, FitTable::MAIN},
                                    {"Time ms", 4.5f, 50, NUMBER},
                                    {"Blocked Main Thread ms", 5.0f, 30, NUMBER},
                                    {"Thread", 5.0f, 20},
                                    {"Repeat", 4.0f, 10, NUMBER},
                                    {"Late", 3.0f, 40, NUMBER}});
    table.sortedBy(readsSortColumn, readsSortAscending);
    if (!table.begin(TABLE_FLAGS, restOfPane()))
        return;
    readSort(readsSortColumn, readsSortAscending, 7);
    ImGuiListClipper clipper;
    clipper.Begin((int)reads.size());
    while (clipper.Step()){
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++){
            const loadtiming::AssetRead& read = reads[(size_t)i];
            auto value = [&](int column) -> std::string {
                switch (column){
                    case 0: return std::to_string(read.frame);
                    case 2: return profilerNumber("%.2f", read.ms);
                    case 3: return profilerNumber("%.2f", read.blockedMainMs);
                    case 4: return read.thread;
                    case 5: return std::to_string(read.repeat);
                    case 6: return read.late ? "Late" : "";
                    default: return read.path;
                }
            };
            table.nextRow(value);
            if (read.late)
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(120, 40, 30, 120));
            // its frame, selected in every module: the row's click, in the first column there is
            bool rowDrawn = false;
            for (int column = 0; column < 7; column++){
                if (!ImGui::TableNextColumn())
                    continue;
                if (!rowDrawn){
                    ImGui::PushID(i);
                    if (ImGui::Selectable("##read", frame && frame->index == read.frame, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap))
                        selectedFrame = read.frame;
                    ImGui::PopID();
                    ImGui::SameLine(0.0f, 0.0f);
                    rowDrawn = true;
                }
                if (column == 1)
                    table.text(read.path, true);
                else
                    ImGui::TextUnformatted(value(column).c_str());
            }
        }
    }
    table.end();
}

void ProfilerWindow::drawMemoryDetail(){
    const uint64_t generation = gpumem::generation();
    if (generation != memoryGeneration){
        memoryReport = gpumem::report(true);
        memoryGeneration = generation;
    }
    const gpumem::Report& report = memoryReport;
    const std::string total = "Estimated: " + formatBytes((double)report.totalBytes) + " in " + std::to_string(report.count) + " resources (peak " +
                              formatBytes((double)report.peakBytes) + ")";
    responsive::Flow row;
    row.nextText(total.c_str());
    textfit::text(total.c_str());
    row.nextSmallButton("Reset peak");
    if (ImGui::SmallButton("Reset peak"))
        gpumem::resetPeak();
    if (report.driver.known){
        const std::string driver = std::string("Driver (") + report.driver.source + "): " +
                                   (report.driver.usedKnown ? formatBytes((double)report.driver.usedBytes) : std::string("?")) + " used" +
                                   (report.driver.budgetBytes ? ", budget " + formatBytes((double)report.driver.budgetBytes) : "") +
                                   (report.driver.availableBytes ? ", available " + formatBytes((double)report.driver.availableBytes) : "");
        textfit::wrappedDisabled(driver.c_str());
    }else{
        ImGui::TextDisabled("Driver: n/a");
    }
    // the categories as bars
    for (size_t c = 0; c < gpumem::CATEGORY_COUNT; c++){
        if (!report.categoryCount[c])
            continue;
        const float share = report.totalBytes ? (float)((double)report.categoryBytes[c] / (double)report.totalBytes) : 0.0f;
        char overlay[96];
        std::snprintf(overlay, sizeof(overlay), "%s  %s (%u)", gpumem::categoryName((gpumem::Category)c),
                      formatBytes((double)report.categoryBytes[c]).c_str(), report.categoryCount[c]);
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImGui::ColorConvertU32ToFloat4(categoryColor(c % profiler::CATEGORY_COUNT)));
        ImGui::ProgressBar(share, ImVec2(-1.0f, 0.0f), overlay);
        ImGui::PopStyleColor();
    }
    int group = settings.memoryGroup;
    row.breakRow();
    row.nextCheckbox("By category");
    if (ImGui::RadioButton("By category", group == 0)) group = 0;
    row.nextCheckbox("By owner");
    if (ImGui::RadioButton("By owner", group == 1)) group = 1;
    if (group != settings.memoryGroup){
        settings.memoryGroup = group;
        storeSettings();
    }
    row.next(row.fieldWidth(responsive::em(14.0f)));
    ImGui::SetNextItemWidth(row.fieldWidth(responsive::em(14.0f)));
    ImGui::InputTextWithHint("##MemoryFilter", ICON_FA_MAGNIFYING_GLASS " Name, owner or category", memoryFilter, sizeof(memoryFilter));

    std::vector<const gpumem::Allocation*> rows;
    for (const gpumem::Allocation& allocation : report.allocations){
        if (containsText(allocation.label, memoryFilter) || containsText(allocation.owner, memoryFilter) ||
            containsText(gpumem::categoryName(allocation.category), memoryFilter))
            rows.push_back(&allocation);
    }
    auto ascending = [&](const gpumem::Allocation* a, const gpumem::Allocation* b){
        switch (memorySortColumn){
            case 0: return a->label < b->label;
            case 1: return a->owner < b->owner;
            case 2: return a->category < b->category;
            case 3: return a->kind < b->kind;
            case 4: return (int64_t)a->width * a->height < (int64_t)b->width * b->height;
            case 5: return a->format < b->format;
            default: return a->bytes < b->bytes;
        }
    };
    auto less = [&](const gpumem::Allocation* a, const gpumem::Allocation* b){
        return memorySortAscending ? ascending(a, b) : ascending(b, a);
    };
    std::stable_sort(rows.begin(), rows.end(), less);
    // grouped: the group's rows under its header row
    std::map<std::string, std::vector<const gpumem::Allocation*>> groups;
    std::vector<std::string> groupOrder;
    for (const gpumem::Allocation* allocation : rows){
        const std::string key = settings.memoryGroup == 0 ? gpumem::categoryName(allocation->category) : allocation->owner;
        if (!groups.count(key))
            groupOrder.push_back(key);
        groups[key].push_back(allocation);
    }
    auto groupBytes = [&](const std::string& key){
        uint64_t bytes = 0;
        for (const gpumem::Allocation* allocation : groups[key])
            bytes += allocation->bytes;
        return bytes;
    };
    std::stable_sort(groupOrder.begin(), groupOrder.end(), [&](const std::string& a, const std::string& b){ return groupBytes(a) > groupBytes(b); });

    FitTable table("##Allocations", {{"Name", 10.0f, FitTable::MAIN},
                                     {"Owner", 7.0f, 40, ImGuiTableColumnFlags_WidthStretch},
                                     {"Category", 6.0f, 20},
                                     {"Kind", 5.0f, 10},
                                     {"Size", 6.0f, 50, NUMBER},
                                     {"Format", 5.0f, 30},
                                     {"Estimated", 5.0f, 60, NUMBER}});
    table.sortedBy(memorySortColumn, memorySortAscending);
    if (!table.begin(TABLE_FLAGS, restOfPane()))
        return;
    readSort(memorySortColumn, memorySortAscending, 7);
    for (const std::string& key : groupOrder){
        const std::string bytes = formatBytes((double)groupBytes(key));
        const std::string title = key + " (" + std::to_string(groups[key].size()) + ")";
        table.nextRow([&](int column) -> std::string { return column == 0 ? title : column == 6 ? bytes : std::string(); });
        ImGui::TableNextColumn();
        const float titleRoom = ImGui::GetContentRegionAvail().x - ImGui::GetTreeNodeToLabelSpacing();
        const bool open = ImGui::TreeNodeEx(key.c_str(), ImGuiTreeNodeFlags_SpanAllColumns, "%s", textfit::line(title, titleRoom).c_str());
        if (ImGui::TableSetColumnIndex(6))
            ImGui::TextUnformatted(bytes.c_str());
        if (!open)
            continue;
        for (const gpumem::Allocation* allocation : groups[key]){
            auto value = [&](int column) -> std::string {
                switch (column){
                    case 1: return allocation->owner;
                    case 2: return gpumem::categoryName(allocation->category);
                    case 3: return gpumem::kindName(allocation->kind);
                    case 4: return allocation->image ? std::to_string(allocation->width) + "x" + std::to_string(allocation->height) +
                                                           (allocation->slices > 1 ? " x" + std::to_string(allocation->slices) : "")
                                                     : std::string("-");
                    case 5: return allocation->format;
                    case 6: return formatBytes((double)allocation->bytes);
                    default: return allocation->label.empty() ? std::string("(unnamed)") : allocation->label;
                }
            };
            table.nextRow(value);
            for (int column = 0; column < 7; column++){
                if (ImGui::TableNextColumn())
                    table.text(value(column), column < 2);
            }
        }
        ImGui::TreePop();
    }
    table.end();
}

void ProfilerWindow::drawMonitorsDetail(const std::vector<const profiler::Frame*>& list){
    textfit::wrappedDisabled("Check a monitor to chart it in the Monitors module.");
    FitTable table("##Monitors", {{"Chart", 3.0f, FitTable::KEEP},
                                  {"Monitor", 9.0f, FitTable::MAIN},
                                  {"Unit", 4.0f, 10},
                                  {"Latest", 5.5f, 50},
                                  {"Average", 5.5f, 40},
                                  {"Min", 5.5f, 20},
                                  {"Max", 5.5f, 30}});
    if (!table.begin(ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, restOfPane()))
        return;
    for (const profiler::MonitorInfo& info : profiler::monitors()){
        auto number = [&](double v){ return info.unit == profiler::MonitorUnit::Memory ? formatBytes(v) : profilerNumber("%.2f", v); };
        auto value = [&](int column) -> std::string {
            switch (column){
                case 1: return info.name;
                case 2: return profiler::monitorUnitName(info.unit);
                case 3: return number(info.latest);
                case 4: return number(info.average);
                case 5: return number(info.minimum);
                case 6: return number(info.maximum);
                default: return std::string();
            }
        };
        table.nextRow(value);
        ImGui::TableNextColumn();
        auto it = std::find(settings.monitors.begin(), settings.monitors.end(), info.name);
        bool charted = it != settings.monitors.end();
        if (ImGui::Checkbox(("##chart" + info.name).c_str(), &charted)){
            if (charted) settings.monitors.push_back(info.name);
            else settings.monitors.erase(it);
            storeSettings();
        }
        for (int column = 1; column < 7; column++){
            if (ImGui::TableNextColumn())
                table.text(value(column));
        }
    }
    table.end();
}

void ProfilerWindow::saveTarget(){
    profiler::CaptureId id = target;
    if (!id){
        id = profiler::captureFromHistory();
        if (!id){
            statusMessage = "Nothing to save: record frames first.";
            return;
        }
    }
    nfdu8char_t* outPath = nullptr;
    nfdsavedialogu8args_t args = {};
    nfdfilteritem_t filter = {"Profiler capture", "json"};
    args.filterList = &filter;
    args.filterCount = 1;
    args.defaultName = "capture.jetrace.json";
    args.parentWindow = *static_cast<nfdwindowhandle_t*>(Backend::getNFDWindowHandle());
    {
        const diag::BusyScope busy("Native file dialog", 0);
        if (NFD_SaveDialogU8_With(&outPath, &args) != NFD_OKAY)
            return;
    }
    std::string path = outPath;
    NFD_FreePathU8(outPath);
    std::string error;
    statusMessage = profiler::saveCapture(id, path, &error) ? "Saved " + path : "Not saved: " + error;
}

void ProfilerWindow::loadFromDialog(){
    nfdu8char_t* outPath = nullptr;
    nfdopendialogu8args_t args = {};
    nfdfilteritem_t filter = {"Profiler capture", "json"};
    args.filterList = &filter;
    args.filterCount = 1;
    args.parentWindow = *static_cast<nfdwindowhandle_t*>(Backend::getNFDWindowHandle());
    {
        const diag::BusyScope busy("Native file dialog", 0);
        if (NFD_OpenDialogU8_With(&outPath, &args) != NFD_OKAY)
            return;
    }
    std::string path = outPath;
    NFD_FreePathU8(outPath);
    std::string error;
    if (!loadCapture(path, error))
        statusMessage = "Not loaded: " + error;
}
