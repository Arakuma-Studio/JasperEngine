// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "DockArrangement.h"

#include "LayoutPresets.h"
#include "util/Responsive.h"

#include "imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <numeric>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    using dockarrange::Arrangement;

    // Share of the window a panel beside the Scene view takes at most
    constexpr float MAX_SHARE = 0.45f;

    // What is left of the dock space while panels are split off it. The part left inherits the
    // central node, so the Scene view is always what remains.
    struct Area {
        ImGuiID id;
        ImVec2 size;

        Area take(ImGuiDir dir, float pixels) {
            const int axis = dir == ImGuiDir_Left || dir == ImGuiDir_Right ? 0 : 1;
            // (leasts may add up to more than a tiny window: each still leaves something for the next)
            pixels = std::max(1.0f, std::floor(std::min(pixels, size[axis] * 0.7f)));
            Area side{0, size};
            side.size[axis] = pixels;
            ImGuiID rest = 0;
            ImGui::DockBuilderSplitNode(id, dir, 0.5f, &side.id, &rest);
            id = rest;
            size[axis] -= pixels;
            ImGui::DockBuilderSetNodeSize(side.id, side.size);
            ImGui::DockBuilderSetNodeSize(id, size);
            return side;
        }
    };

    bool isCentral(const ImGuiDockNode* node) {
        return (node->LocalFlags & ImGuiDockNodeFlags_CentralNode) != 0;
    }

    // HasCentralNodeChild is not set yet when a layout was just read
    bool holdsCentral(const ImGuiDockNode* node) {
        return node && (isCentral(node) || holdsCentral(node->ChildNodes[0]) || holdsCentral(node->ChildNodes[1]));
    }

    float leastOf(const ImGuiDockNode* node, int axis, float leaf) {
        if (!node->ChildNodes[0] || !node->ChildNodes[1]) return leaf;
        const float a = leastOf(node->ChildNodes[0], axis, leaf);
        const float b = leastOf(node->ChildNodes[1], axis, leaf);
        return node->SplitAxis == axis ? a + b + ImGui::GetStyle().DockingSeparatorSize : std::max(a, b);
    }

    struct Side {
        ImGuiDockNode* node;
        int axis;
    };

    constexpr float TOOLS_WIDTH = 27.0f;    // ems: the Inspector's, which their rows are made for
    constexpr float TOOLS_LEAST = 18.0f;    // under it their rows are cut: the tools float instead
    constexpr float SCENE_LEAST = 20.0f;
    // the least work area with room for the Hierarchy, the Scene view, the tools and the Inspector side by side
    constexpr float TOOLS_SCREEN = SCENE_LEAST + TOOLS_LEAST + 34.0f;

    // The panels split off on the way from the root to the central node
    std::vector<Side> sidesOf(ImGuiDockNode* root) {
        std::vector<Side> sides;
        for (ImGuiDockNode* node = root; node && node->ChildNodes[0] && node->ChildNodes[1];) {
            const int scene = holdsCentral(node->ChildNodes[0]) ? 0 : 1;
            if (scene == 1 && !holdsCentral(node->ChildNodes[1])) break;
            sides.push_back({node->ChildNodes[scene ^ 1], static_cast<int>(node->SplitAxis)});
            node = node->ChildNodes[scene];
        }
        return sides;
    }

}

Arrangement dockarrange::forScreen(const ImVec2& ems) {
    // too narrow for two readable columns: the panels are tabs, under the Scene view or beside it
    if (ems.x < 45.0f) return ems.y >= 30.0f ? Arrangement::Narrow : Arrangement::Small;
    if (ems.y >= 55.0f && (ems.y > ems.x * 1.1f || ems.x < 60.0f)) return Arrangement::Portrait;
    if (ems.x < 60.0f) return Arrangement::Compact;
    return ems.x >= 190.0f ? Arrangement::Ultrawide : Arrangement::Landscape;
}

const std::vector<std::string>& dockarrange::builtinNames() {
    static const std::vector<std::string> names{"2 by 3", "Portrait", "Tall", "Wide"};
    return names;
}

bool dockarrange::fromName(const std::string& name, const ImVec2& ems, Arrangement& out) {
    if (name == LayoutPresets::DEFAULT_NAME) out = forScreen(ems);
    else if (name == "2 by 3") out = Arrangement::TwoByThree;
    else if (name == "Portrait") out = Arrangement::Portrait;
    else if (name == "Tall") out = Arrangement::Tall;
    else if (name == "Wide") out = Arrangement::Wide;
    else return false;
    return true;
}

dockarrange::Nodes dockarrange::build(ImGuiID dockspace, const ImVec2& work, Arrangement arrangement) {
    const float em = ImGui::GetFontSize();
    // a share of the window, held to a least in ems so a small window keeps readable panels, and to a
    // most so an ultrawide one gives the room to the Scene view
    auto share = [em](float fraction, float available, float least, float most = 0.0f) {
        float size = std::max(fraction * available, least * em);
        if (most > 0.0f) size = std::min(size, most * em);
        return std::min(size, available * MAX_SHARE);
    };

    ImGui::DockBuilderRemoveNode(dockspace);
    ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspace, work);
    Area rest{dockspace, work};
    Nodes nodes;
    // beside the Inspector and as tall: the tools' rows are many. Where the Inspector is under the Scene
    // view, beside that one (the end of build())
    auto takeTools = [&]() {
        if (arrangement != Arrangement::Portrait && work.x < TOOLS_SCREEN * em) return;
        nodes.tools = rest.take(ImGuiDir_Right, std::min(TOOLS_WIDTH * em, rest.size.x * MAX_SHARE)).id;
    };

    switch (arrangement) {
        case Arrangement::Landscape:
        case Arrangement::Ultrawide: {
            const bool wide = arrangement == Arrangement::Ultrawide;
            nodes.inspector = rest.take(ImGuiDir_Right, share(0.22f, work.x, 16.0f, wide ? 40.0f : 0.0f)).id;
            takeTools();
            // the room of the status bar the footer took in goes to this strip: the Scene and Game views keep the
            // size this layout always gave them (every reference image taken through them has it)
            const float bar = ImGui::GetFrameHeight();
            // (up to a whole pixel: the views had what a fraction left them, rounded down)
            Area bottom = rest.take(ImGuiDir_Down, std::ceil(share(0.30f, work.y - bar, 10.0f) + bar));
            nodes.hierarchy = rest.take(ImGuiDir_Left, share(0.18f, work.x, 12.0f, wide ? 28.0f : 0.0f)).id;
            nodes.console = wide ? bottom.take(ImGuiDir_Right, bottom.size.x * 0.5f).id : bottom.id;
            nodes.project = bottom.id;
            break;
        }
        case Arrangement::Compact: {
            Area right = rest.take(ImGuiDir_Right, std::min(27.5f * em, work.x * 0.5f));
            takeTools();
            nodes.project = nodes.console = rest.take(ImGuiDir_Down, work.y * 0.35f).id;
            // too short to show both: the Hierarchy is a tab beside the Inspector
            nodes.hierarchy = work.y >= 26.0f * em ? right.take(ImGuiDir_Up, work.y * 0.35f).id : right.id;
            nodes.inspector = right.id;
            break;
        }
        case Arrangement::Portrait: {
            Area lower = rest.take(ImGuiDir_Down, work.y * 0.55f);
            nodes.project = nodes.console = lower.take(ImGuiDir_Down, lower.size.y * 0.42f).id;
            nodes.hierarchy = lower.take(ImGuiDir_Left, lower.size.x * 0.38f).id;
            nodes.inspector = lower.id;
            break;
        }
        case Arrangement::Narrow:
        case Arrangement::Small: {
            const bool below = arrangement == Arrangement::Narrow;
            const ImGuiID tabs = rest.take(below ? ImGuiDir_Down : ImGuiDir_Right, below ? work.y * 0.55f : work.x * MAX_SHARE).id;
            nodes.hierarchy = nodes.inspector = nodes.project = nodes.console = tabs;
            // one column: the tools go between the Scene view and the tabs. Beside them there is no room for
            // a third column in the smallest windows: a tab there
            if (below) nodes.tools = rest.take(ImGuiDir_Down, rest.size.y * MAX_SHARE).id;
            else if (work.x < 40.0f * em) nodes.tools = tabs;
            break;
        }
        case Arrangement::Tall: {
            nodes.inspector = rest.take(ImGuiDir_Right, share(0.22f, work.x, 16.0f, 40.0f)).id;
            takeTools();
            Area column = rest.take(ImGuiDir_Right, share(0.20f, work.x, 14.0f, 36.0f));
            nodes.project = nodes.console = column.take(ImGuiDir_Down, column.size.y * 0.5f).id;
            nodes.hierarchy = column.id;
            break;
        }
        case Arrangement::Wide: {
            nodes.inspector = rest.take(ImGuiDir_Right, share(0.22f, work.x, 16.0f, 40.0f)).id;
            takeTools();
            Area lower = rest.take(ImGuiDir_Down, share(0.38f, work.y, 10.0f));
            nodes.hierarchy = lower.take(ImGuiDir_Left, lower.size.x * 0.35f).id;
            nodes.project = nodes.console = lower.id;
            break;
        }
        case Arrangement::TwoByThree: {
            nodes.inspector = rest.take(ImGuiDir_Right, share(0.21f, work.x, 16.0f, 40.0f)).id;
            nodes.project = nodes.console = rest.take(ImGuiDir_Right, share(0.17f, work.x, 12.0f, 36.0f)).id;
            nodes.hierarchy = rest.take(ImGuiDir_Right, share(0.15f, work.x, 12.0f, 28.0f)).id;
            takeTools();
            nodes.game = rest.take(ImGuiDir_Down, rest.size.y * 0.5f).id;
            break;
        }
    }
    if (!nodes.tools) takeTools();
    nodes.scene = rest.id;
    if (!nodes.game) nodes.game = nodes.scene;

    // A saved flag, so the Scene view's node is found again in a layout read from the ini
    if (ImGuiDockNode* scene = ImGui::DockBuilderGetNode(nodes.scene)) {
        scene->SetLocalFlags(scene->LocalFlags | ImGuiDockNodeFlags_CentralNode);
    }
    return nodes;
}

ImVec2 dockarrange::leastPanel() {
    return ImVec2(responsive::em(12.0f), responsive::em(6.0f));
}

std::vector<float> dockarrange::fitSides(const std::vector<float>& wanted, const std::vector<float>& least, float room) {
    room = std::max(0.0f, room);
    if (std::accumulate(wanted.begin(), wanted.end(), 0.0f) <= room) return wanted;
    // a panel the user made smaller than the least is not grown here
    std::vector<float> floor(wanted.size());
    float floors = 0.0f;
    float above = 0.0f;
    for (size_t i = 0; i < wanted.size(); i++) {
        floor[i] = std::min(wanted[i], least[i]);
        floors += floor[i];
        above += wanted[i] - floor[i];
    }
    std::vector<float> sizes(wanted.size());
    for (size_t i = 0; i < wanted.size(); i++) {
        if (floors >= room) sizes[i] = floors > 0.0f ? floor[i] * room / floors : 0.0f;
        else sizes[i] = floor[i] + (wanted[i] - floor[i]) * (room - floors) / above;
        sizes[i] = std::floor(sizes[i]);
    }
    return sizes;
}

float dockarrange::sceneRoom(float total, float least, float sidesWanted, float made) {
    const float most = total * 0.4f;
    float room = std::min(least, most);
    if (made > total) room = std::max(room, std::min(most, total * std::max(0.0f, 1.0f - sidesWanted / made)));
    return room;
}

dockarrange::SideSizes dockarrange::sideSizes(ImGuiDockNode* root) {
    SideSizes sizes;
    for (const Side& side : sidesOf(root)) sizes[side.node->ID] = side.node->SizeRef[side.axis];
    return sizes;
}

std::vector<ImGuiID> dockarrange::visibleSides(ImGuiDockNode* root) {
    std::vector<ImGuiID> ids;
    if (!root || !root->IsVisible) return ids;
    for (const Side& side : sidesOf(root)) {
        if (side.node->IsVisible) ids.push_back(side.node->ID);
    }
    return ids;
}

ImGuiID dockarrange::splitTools(ImGuiID scene) {
    ImGuiDockNode* node = ImGui::DockBuilderGetNode(scene);
    if (!node || node->ChildNodes[0]) return 0;
    // (a layout just read has not been laid out: SizeRef is what it saved)
    const float width = node->Size.x > 0.0f ? node->Size.x : node->SizeRef.x;
    if (width < responsive::em(SCENE_LEAST + TOOLS_LEAST)) return 0;
    if (node->Size.x <= 0.0f) node->Size = node->SizeRef;
    Area rest{scene, node->Size};
    return rest.take(ImGuiDir_Right, std::min(responsive::em(TOOLS_WIDTH), width * MAX_SHARE)).id;
}

void dockarrange::refit(ImGuiDockNode* root, const ImVec2& work, const ImVec2& made, CappedSizes& capped, bool crowded) {
    std::vector<Side> sides = sidesOf(root);
    // a closed panel takes no room (before the first layout nobody knows: all count)
    if (root && root->IsVisible) std::erase_if(sides, [](const Side& side) { return !side.node->IsVisible; });
    const bool cut = std::any_of(sides.begin(), sides.end(), [&capped](const Side& side) { return capped.count(side.node->ID) > 0; });
    const float separator = ImGui::GetStyle().DockingSeparatorSize;
    const ImVec2 panel = leastPanel();
    const ImVec2 scene(responsive::em(20.0f), responsive::em(12.0f));
    for (int axis = 0; axis < 2; axis++) {
        std::vector<ImGuiDockNode*> nodes;
        std::vector<float> wanted;
        std::vector<float> least;
        float total = work[axis];
        float sum = 0.0f;
        for (const Side& side : sides) {
            if (side.axis != axis) continue;
            // the user's size, unless the panel was resized since it was cut (the ini keeps whole pixels)
            float size = side.node->SizeRef[axis];
            const auto it = capped.find(side.node->ID);
            if (it != capped.end() && std::fabs(it->second.capped - size) < 1.0f) size = it->second.uncapped;
            nodes.push_back(side.node);
            wanted.push_back(size);
            least.push_back(leastOf(side.node, axis, panel[axis]));
            total -= separator;
            sum += size;
        }
        if (nodes.empty()) continue;
        // on the screen they were made for the sizes are the user's, whatever they leave the Scene view
        const bool own = !crowded && !cut && made[axis] > 0.0f && std::fabs(made[axis] - work[axis]) < 1.5f;
        const std::vector<float> sizes = own ? wanted : fitSides(wanted, least, total - sceneRoom(total, scene[axis], sum, made[axis]));
        for (size_t i = 0; i < nodes.size(); i++) {
            nodes[i]->Size[axis] = nodes[i]->SizeRef[axis] = sizes[i];
            if (sizes[i] < wanted[i]) capped[nodes[i]->ID] = {sizes[i], wanted[i]};
            else capped.erase(nodes[i]->ID);
        }
    }
}
