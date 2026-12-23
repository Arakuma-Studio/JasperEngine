// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "SceneDrawModes.h"

#include "terrain/TerrainOverlay.h"
#include "Scene.h"
#include "component/CameraComponent.h"
#include "component/MeshComponent.h"
#include "component/Transform.h"
#include "object/LineRenderer.h"
#include "render/LodFade.h"
#include "subsystem/RenderSystem.h"
#include "profiler/GpuMemory.h"
#include "Theme.h"
#include "util/TextFit.h"
#include "window/ViewOverlays.h"

#include <cmath>

#include <algorithm>
#include <cstdio>
#include <optional>
#include <set>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace{
    struct DrawModeName{
        ViewDrawMode mode;
        const char* key;
        const char* label;
        const char* group;      // its separator in the toolbar's list (null: none)
        const char* help;
    };
    const DrawModeName kDrawModes[SCENE_DRAW_MODE_COUNT] = {
        {ViewDrawMode::SHADED, "shaded", "Shaded", nullptr,
         "The scene as the game draws it"},
        {ViewDrawMode::WIREFRAME, "wireframe", "Wireframe", nullptr,
         "Only the meshes' edges, at the detail level each draws"},
        {ViewDrawMode::SHADED_WIREFRAME, "shaded_wireframe", "Shaded Wireframe", nullptr,
         "The shaded scene with the meshes' edges over it"},
        {ViewDrawMode::LOD_LEVEL, "lod_level", "LOD Level", "Mesh Analysis",
         "Each mesh tinted by the detail level it draws: LOD 0 green, 1 blue, 2 amber, 3 red; a cross-fade dithers two"},
        {ViewDrawMode::OVERDRAW, "overdraw", "Overdraw", "Mesh Analysis",
         "Every layer of the meshes adds heat, nothing hides another: bright areas draw their pixels many times"},
        {ViewDrawMode::VERTEX_COLOR, "vertex_color", "Vertex Color", "Mesh Analysis",
         "Each mesh unlit in its vertex colours (white without any), or one channel as grey"},
        {ViewDrawMode::BAKED_SHADOW_MASK, "baked_shadow_mask", "Baked Shadow Mask", "Baked Lighting",
         "Baked receivers in grey by their baked shadow mask coverage (the selected Mixed light's alone); other meshes in slate"},
        {ViewDrawMode::LIGHTMAP_TEXEL_DENSITY, "lightmap_texel_density", "Lightmap Texel Density", "Baked Lighting",
         "Baked receivers as a checker of their lightmap texels: blue denser, red sparser than the bake's Texels Per Meter"},
        {ViewDrawMode::BAKED_BOUNCE, "baked_bounce", "Baked Bounce", "Baked Lighting",
         "Baked receivers in their summed baked bounce light alone; other meshes in slate"},
        {ViewDrawMode::LIGHT_PROBES, "light_probes", "Light Probes", "Baked Lighting",
         "The shaded scene with the bake's light probes as spheres in their light, and the Light Probe Groups' boxes"},
        {ViewDrawMode::UNLIT, "unlit", "Unlit", "Material",
         "Each material's base colour and emission, without lights or fog, its transparency kept"},
        {ViewDrawMode::ALBEDO, "albedo", "Albedo", "Material",
         "Each material's base colour (texture, colour and vertex tint), opaque"},
        {ViewDrawMode::NORMALS, "normals", "Normals", "Material",
         "The world-space shading normal, normal map included: red X, green Y, blue Z"},
        {ViewDrawMode::ROUGHNESS, "roughness", "Roughness", "Material",
         "The material's roughness as grey: black smooth, white rough"},
        {ViewDrawMode::METALLIC, "metallic", "Metallic", "Material",
         "The material's metallic as grey: black dielectric, white metal"},
        {ViewDrawMode::AMBIENT_OCCLUSION, "ambient_occlusion", "Ambient Occlusion", "Material",
         "The material's ambient occlusion as grey: its map times its vertex colour mask"},
        {ViewDrawMode::EMISSION, "emission", "Emission", "Material",
         "The material's emissive colour alone"},
        {ViewDrawMode::MIPMAPS, "mipmaps", "Mipmaps", "Texture",
         "The base colour texture's mip level: blue where it could be larger, red where it is larger than the view needs"},
        {ViewDrawMode::VALIDATE_ALBEDO, "validate_albedo", "Validate Albedo", "Texture",
         "Non-metal albedo against the Material Checks range: red too dark, blue too bright, else its luminance; metals dark grey"},
        {ViewDrawMode::RENDER_COST, "render_cost", "Render Cost", "Performance",
         "Each GameObject tinted by what it cost the view's last frame (Metric: draw calls, triangles or shadow draws), blue cheapest to red the most; measured unbatched, as every analysis mode draws"},
    };

    struct ChannelName{
        ViewVertexColorChannel channel;
        const char* key;
        const char* label;
    };
    const ChannelName kChannels[VERTEX_COLOR_CHANNEL_COUNT] = {
        {ViewVertexColorChannel::RGB, "rgb", "RGB"},
        {ViewVertexColorChannel::R, "r", "R"},
        {ViewVertexColorChannel::G, "g", "G"},
        {ViewVertexColorChannel::B, "b", "B"},
        {ViewVertexColorChannel::A, "a", "A"},
    };

    const Vector4 kWireColor(0.05f, 0.05f, 0.05f, 1.0f);
}

const char* editor::drawModeKey(ViewDrawMode mode){
    for (const DrawModeName& name : kDrawModes)
        if (name.mode == mode) return name.key;
    return "shaded";
}

bool editor::drawModeFromKey(std::string_view key, ViewDrawMode& mode){
    for (const DrawModeName& name : kDrawModes){
        if (key == name.key){
            mode = name.mode;
            return true;
        }
    }
    return false;
}

const char* editor::drawModeGroup(ViewDrawMode mode){
    for (const DrawModeName& name : kDrawModes)
        if (name.mode == mode) return name.group;
    return nullptr;
}

const char* editor::drawModeHelp(ViewDrawMode mode){
    for (const DrawModeName& name : kDrawModes)
        if (name.mode == mode) return name.help;
    return "";
}

std::string editor::drawModeKeyList(){
    std::string list;
    for (int i = 0; i < SCENE_DRAW_MODE_COUNT; i++){
        if (i > 0)
            list += i + 1 == SCENE_DRAW_MODE_COUNT ? " or " : ", ";
        list += kDrawModes[i].key;
    }
    return list;
}

const char* editor::drawModeLabel(ViewDrawMode mode){
    for (const DrawModeName& name : kDrawModes)
        if (name.mode == mode) return name.label;
    return "Shaded";
}

bool editor::drawModeHasWires(ViewDrawMode mode){
    return mode == ViewDrawMode::WIREFRAME || mode == ViewDrawMode::SHADED_WIREFRAME;
}

const char* editor::vertexColorChannelKey(ViewVertexColorChannel channel){
    for (const ChannelName& name : kChannels)
        if (name.channel == channel) return name.key;
    return "rgb";
}

bool editor::vertexColorChannelFromKey(std::string_view key, ViewVertexColorChannel& channel){
    for (const ChannelName& name : kChannels){
        if (key == name.key){
            channel = name.channel;
            return true;
        }
    }
    return false;
}

const char* editor::vertexColorChannelLabel(ViewVertexColorChannel channel){
    for (const ChannelName& name : kChannels)
        if (name.channel == channel) return name.label;
    return "RGB";
}

const SceneWireframe::Edges* SceneWireframe::edgesOf(MeshComponent& mesh, Entity entity, unsigned int submesh, unsigned int level){
    const uint64_t lodKey = mesh.submeshes[submesh].lodKey;
    Edges& edges = cache[{entity, submesh, level}];
    if (!edges.positions.empty() && edges.lodKey == lodKey)
        return &edges;
    edges = Edges();
    edges.lodKey = lodKey;
    std::vector<uint32_t> indices;
    if (!RenderSystem::readSubmeshLevel(mesh, submesh, level, edges.positions, indices))
        return nullptr;
    // each edge once, whichever triangles share it
    std::set<std::pair<uint32_t, uint32_t>> unique;
    for (size_t t = 0; t + 2 < indices.size(); t += 3){
        for (int k = 0; k < 3; k++){
            uint32_t a = indices[t + k], b = indices[t + (k + 1) % 3];
            if (a > b) std::swap(a, b);
            if (a != b) unique.insert({a, b});
        }
    }
    edges.edges.assign(unique.begin(), unique.end());
    return &edges;
}

void SceneWireframe::update(Scene* scene, LineRenderer* lines, CameraComponent& camera, const Vector3& eye, const std::function<unsigned int(Entity)>& levelOf){
    RenderSystem* render = scene->getSystem<RenderSystem>().get();
    lines->clearLines();
    edgesDrawn = 0;
    truncated = false;
    if (!render)
        return;

    // the visible meshes, nearest first
    struct Visible{
        Entity entity;
        float distance;
    };
    std::vector<Visible> visible;
    auto meshes = scene->getComponentArray<MeshComponent>();
    for (size_t i = 0; i < meshes->size(); i++){
        MeshComponent& mesh = meshes->getComponentFromIndex(i);
        const Entity entity = meshes->getEntity(i);
        const Transform* transform = scene->findComponent<Transform>(entity);
        if (!mesh.loaded || !transform || !transform->visible || render->isEditorOverlay(entity) || mesh.worldAABB.isNull())
            continue;
        if (!render->isInsideCamera(camera.farClip, camera.frustumPlanes, mesh.worldAABB))
            continue;
        visible.push_back({entity, mesh.worldAABB.distance(eye)});
    }
    std::sort(visible.begin(), visible.end(), [](const Visible& a, const Visible& b){ return a.distance < b.distance; });

    std::set<std::tuple<Entity, unsigned int, unsigned int>> used;
    for (const Visible& item : visible){
        MeshComponent& mesh = scene->getComponent<MeshComponent>(item.entity);
        const Transform& transform = scene->getComponent<Transform>(item.entity);
        const unsigned int level = levelOf(item.entity);
        if (level == LOD_CULLED)
            continue;
        for (unsigned int s = 0; s < mesh.numSubmeshes; s++){
            const Edges* edges = edgesOf(mesh, item.entity, s, level);
            if (!edges)
                continue;
            used.insert({item.entity, s, level});
            if (edgesDrawn + edges->edges.size() > MAX_EDGES){
                truncated = true;
                break;
            }
            for (const auto& [a, b] : edges->edges){
                lines->addLine(transform.modelMatrix * edges->positions[a], transform.modelMatrix * edges->positions[b], kWireColor);
            }
            edgesDrawn += edges->edges.size();
        }
        if (truncated)
            break;
    }
    // the edge lists of what is not drawn any more go
    for (auto it = cache.begin(); it != cache.end();){
        if (!used.count(it->first)) it = cache.erase(it);
        else ++it;
    }
}

void SceneWireframe::release(){
    cache.clear();
    edgesDrawn = 0;
    truncated = false;
}

namespace {

    // a legend's title and colour stops in a column; without room for them its name, the stops in a tooltip
    void drawStopsLegend(ImDrawList* drawList, ViewOverlays& overlays, OverlayAnchor anchor, const std::string& title, const std::vector<TerrainOverlayLegendStop>& stops){
        const float swatch = ImGui::GetTextLineHeight();
        const float line = ImGui::GetTextLineHeightWithSpacing();
        const float labelX = swatch + Theme::dpi(4.0f);
        const ImVec2 pad = Theme::dpi(ImVec2(8.0f, 6.0f));
        float width = ImGui::CalcTextSize(title.c_str()).x;
        for (const TerrainOverlayLegendStop& stop : stops) width = std::max(width, labelX + ImGui::CalcTextSize(stop.label.c_str()).x);
        const ImVec2 size(width + pad.x * 2.0f, line * (float)(stops.size() + 1) + pad.y * 2.0f);
        // over half of a small view, a legend hides what it explains
        const std::optional<ImVec2> at = size.y <= overlays.maxHeight() * 0.6f ? overlays.place(anchor, size) : std::nullopt;
        if (!at){
            const std::optional<OverlayRect> name = drawOverlayText(drawList, overlays, anchor, title, IM_COL32(255, 255, 255, 255));
            if (name && ImGui::IsWindowHovered() && name->contains(ImGui::GetMousePos()) && ImGui::BeginTooltip()){
                for (const TerrainOverlayLegendStop& stop : stops){
                    ImGui::ColorButton(stop.label.c_str(), ImVec4(stop.color.x, stop.color.y, stop.color.z, 1.0f), ImGuiColorEditFlags_NoTooltip, ImVec2(swatch, swatch));
                    ImGui::SameLine();
                    ImGui::TextUnformatted(stop.label.c_str());
                }
                ImGui::EndTooltip();
            }
            return;
        }
        drawList->AddRectFilled(*at, ImVec2(at->x + size.x, at->y + size.y), IM_COL32(20, 20, 20, 210), Theme::dpi(3.0f));
        drawList->AddText(ImVec2(at->x + pad.x, at->y + pad.y), IM_COL32(255, 255, 255, 255), title.c_str());
        auto channel = [](float c){ return (int)std::clamp(c * 255.0f, 0.0f, 255.0f); };
        for (size_t i = 0; i < stops.size(); i++){
            const float y = at->y + pad.y + line * (float)(i + 1);
            const Vector4& c = stops[i].color;
            drawList->AddRectFilled(ImVec2(at->x + pad.x, y), ImVec2(at->x + pad.x + swatch, y + swatch), IM_COL32(channel(c.x), channel(c.y), channel(c.z), 255));
            drawList->AddText(ImVec2(at->x + pad.x + labelX, y), IM_COL32(220, 220, 220, 255), stops[i].label.c_str());
        }
    }

}

void editor::drawLodLegend(ImDrawList* drawList, ViewOverlays& overlays){
    // the colours are linear: shown as the lit view shows them
    auto shown = [](float c){ return std::pow(c, 1.0f / 2.2f); };
    std::vector<TerrainOverlayLegendStop> stops;
    for (unsigned int l = 0; l < MAX_MESH_LODS; l++){
        float rgb[3];
        lodLevelColor(l, rgb);
        TerrainOverlayLegendStop stop;
        stop.color = Vector4(shown(rgb[0]), shown(rgb[1]), shown(rgb[2]), 1.0f);
        stop.label = "LOD " + std::to_string(l);
        stops.push_back(stop);
    }
    drawStopsLegend(drawList, overlays, OverlayAnchor::BottomLeft, "LOD Level", stops);
}

void editor::drawRenderCostLegend(ImDrawList* drawList, ViewOverlays& overlays, RenderCostMetric metric, double most){
    const float line = ImGui::GetTextLineHeight();
    const ImVec2 pad = Theme::dpi(ImVec2(8.0f, 6.0f));
    const float gap = Theme::dpi(6.0f);
    char high[32];
    std::snprintf(high, sizeof(high), "%.0f", most);
    const float zeroWidth = ImGui::CalcTextSize("0").x;
    const float highWidth = ImGui::CalcTextSize(high).x;
    const float room = overlays.maxWidth() - pad.x * 2.0f;
    const float rampWidth = std::min(Theme::dpi(160.0f), room - zeroWidth - highWidth - gap * 2.0f);
    if (rampWidth < line)
        return;
    std::string title = std::string(renderCostMetricLabel(metric)) + " (unbatched, previous frame)";
    if (ImGui::CalcTextSize(title.c_str()).x > room)
        title = textfit::line(renderCostMetricLabel(metric), room);
    const float width = std::max(ImGui::CalcTextSize(title.c_str()).x, zeroWidth + gap + rampWidth + gap + highWidth);
    const ImVec2 size(width + pad.x * 2.0f, line * 2.0f + Theme::dpi(4.0f) + pad.y * 2.0f);
    const std::optional<ImVec2> at = overlays.place(OverlayAnchor::BottomLeft, size);
    if (!at)
        return;
    const ImVec2 min = *at;
    drawList->AddRectFilled(min, ImVec2(min.x + size.x, min.y + size.y), IM_COL32(20, 20, 20, 210), Theme::dpi(3.0f));
    drawList->AddText(ImVec2(min.x + pad.x, min.y + pad.y), IM_COL32(255, 255, 255, 255), title.c_str());
    const float y = min.y + pad.y + line + Theme::dpi(4.0f);
    drawList->AddText(ImVec2(min.x + pad.x, y), IM_COL32(220, 220, 220, 255), "0");
    const float x0 = min.x + pad.x + zeroWidth + gap;
    // the ramp, as the lit view shows its linear colours
    auto channel = [](float c){ return (int)std::clamp(std::pow(c, 1.0f / 2.2f) * 255.0f, 0.0f, 255.0f); };
    const int steps = 32;
    for (int i = 0; i < steps; i++){
        float rgb[3];
        renderCostColor(((float)i + 0.5f) / (float)steps, rgb);
        const float a = x0 + rampWidth * (float)i / (float)steps;
        const float b = x0 + rampWidth * (float)(i + 1) / (float)steps;
        drawList->AddRectFilled(ImVec2(a, y), ImVec2(b, y + line), IM_COL32(channel(rgb[0]), channel(rgb[1]), channel(rgb[2]), 255));
    }
    drawList->AddText(ImVec2(x0 + rampWidth + gap, y), IM_COL32(220, 220, 220, 255), high);
}

std::vector<TerrainOverlayLegendStop> editor::materialDrawModeLegend(ViewDrawMode mode, float minLuminance, float maxLuminance){
    // the display colours includes/material_channel_view.glsl draws
    std::vector<TerrainOverlayLegendStop> stops;
    auto stop = [&stops](const Vector4& color, const std::string& label){
        TerrainOverlayLegendStop entry;
        entry.color = color;
        entry.label = label;
        stops.push_back(entry);
    };
    char line[96];
    if (mode == ViewDrawMode::MIPMAPS){
        stop(Vector4(0.1f, 0.3f, 1.0f, 1.0f), "Texture could be larger");
        stop(Vector4(0.55f, 0.55f, 0.55f, 1.0f), "About right");
        stop(Vector4(1.0f, 0.12f, 0.08f, 1.0f), "Larger than the view needs");
        stop(Vector4(0.5f, 0.5f, 0.5f, 1.0f), "No texture: mid grey");
    }else if (mode == ViewDrawMode::VALIDATE_ALBEDO){
        std::snprintf(line, sizeof(line), "Too dark (below %.0f)", minLuminance);
        stop(Vector4(0.9f, 0.1f, 0.1f, 1.0f), line);
        std::snprintf(line, sizeof(line), "Within %.0f to %.0f: its luminance", minLuminance, maxLuminance);
        stop(Vector4(0.6f, 0.6f, 0.6f, 1.0f), line);
        std::snprintf(line, sizeof(line), "Too bright (above %.0f)", maxLuminance);
        stop(Vector4(0.1f, 0.3f, 1.0f, 1.0f), line);
        stop(Vector4(0.12f, 0.12f, 0.12f, 1.0f), "Metal or unlit: not checked");
    }
    return stops;
}

void editor::drawMaterialDrawModeLegend(ImDrawList* drawList, ViewOverlays& overlays, ViewDrawMode mode, float minLuminance, float maxLuminance){
    const std::vector<TerrainOverlayLegendStop> stops = materialDrawModeLegend(mode, minLuminance, maxLuminance);
    if (!stops.empty())
        drawStopsLegend(drawList, overlays, OverlayAnchor::TopLeft, drawModeLabel(mode), stops);
}

void editor::drawTerrainOverlayLegend(ImDrawList* drawList, ViewOverlays& overlays, const std::string& title, const std::vector<TerrainOverlayLegendStop>& stops){
    if (!stops.empty())
        drawStopsLegend(drawList, overlays, OverlayAnchor::BottomLeft, title, stops);
}

std::vector<ImVec2> editor::drawStatsBox(ImDrawList* drawList, ViewOverlays& overlays, const std::vector<std::string>& lines, size_t summary){
    const ImVec2 pad = Theme::dpi(ImVec2(10.0f, 8.0f));
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    const float wrap = overlays.maxWidth() - pad.x * 2.0f;
    std::vector<ImVec2> starts;
    if (wrap < ImGui::GetFontSize() * 6.0f) return starts;
    auto draw = [&](const std::vector<std::string>& shown){
        ImVec2 size(0.0f, -spacing);
        std::vector<float> heights;
        for (const std::string& line : shown){
            const ImVec2 text = ImGui::CalcTextSize(line.c_str(), nullptr, false, wrap);
            size.x = std::max(size.x, text.x);
            size.y += text.y + spacing;
            heights.push_back(text.y);
        }
        size = ImVec2(size.x + pad.x * 2.0f, size.y + pad.y * 2.0f);
        const std::optional<ImVec2> at = overlays.place(OverlayAnchor::TopRight, size);
        if (!at) return false;
        drawList->AddRectFilled(*at, ImVec2(at->x + size.x, at->y + size.y), IM_COL32(20, 20, 20, 210), Theme::dpi(3.0f));
        float y = at->y + pad.y;
        for (size_t i = 0; i < shown.size(); i++){
            starts.push_back(ImVec2(at->x + pad.x, y));
            drawList->AddText(ImGui::GetFont(), ImGui::GetFontSize(), starts.back(), i == 0 ? IM_COL32(255, 255, 255, 255) : IM_COL32(200, 200, 200, 255),
                              shown[i].c_str(), nullptr, wrap);
            y += heights[i] + spacing;
        }
        if (shown.size() < lines.size() && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(*at, ImVec2(at->x + size.x, at->y + size.y)) && ImGui::BeginTooltip()){
            for (const std::string& line : lines) ImGui::TextUnformatted(line.c_str());
            ImGui::EndTooltip();
        }
        return true;
    };
    if (draw(lines) || summary + 1 >= lines.size()) return starts;
    for (size_t count = summary; count >= 2; count--){
        std::vector<std::string> first(lines.begin(), lines.begin() + (ptrdiff_t)count);
        first.push_back("+" + std::to_string(lines.size() - count) + " more: point here");
        if (draw(first)){
            starts.pop_back();
            break;
        }
    }
    return starts;
}

void editor::appendMeshStatsLines(std::vector<std::string>& lines, uint64_t vertices, const LodFrameStats& lod, bool lodEnabled){
    char line[160];
    std::snprintf(line, sizeof(line), "Verts: %llu", (unsigned long long)vertices);
    lines.push_back(line);
    if (lodEnabled){
        int used = std::snprintf(line, sizeof(line), "LOD");
        for (unsigned int l = 0; l < MAX_MESH_LODS && used > 0 && (size_t)used < sizeof(line); l++)
            used += std::snprintf(line + used, sizeof(line) - (size_t)used, "%s %u: %u", l == 0 ? "" : ",", l, lod.levels[l]);
        lines.push_back(line);
        std::snprintf(line, sizeof(line), "Fading: %u (%u draws)  Culled by size: %u", lod.fading, lod.fadeDraws, lod.culledBySize);
        lines.push_back(line);
    }
    const gpumem::Report memory = gpumem::report(false, false);
    std::snprintf(line, sizeof(line), "Mesh memory: %.1f MB", (double)memory.categoryBytes[(size_t)gpumem::Category::Meshes] / (1024.0 * 1024.0));
    lines.push_back(line);
}
