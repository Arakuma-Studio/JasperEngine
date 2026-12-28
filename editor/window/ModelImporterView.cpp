// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "ModelImporterView.h"
#include "ImporterFields.h"
#include "InspectorNotes.h"
#include "InspectorRows.h"
#include "Theme.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "widget/FitTable.h"

#include "Backend.h"
#include "EditorHost.h"
#include "Project.h"
#include "command/CommandHandle.h"
#include "command/CommandHistory.h"
#include "command/type/SetAssetMetaCmd.h"
#include "command/type/ScenePropertyCmd.h"
#include "external/IconsFontAwesome6.h"
#include "model/ModelCooker.h"
#include "model/ModelSettingsEdit.h"
#include "pose/PoseRigProvider.h"
#include "render/LodFade.h"
#include "texture/TextureCookQueue.h"
#include "animation/ModelSubClips.h"
#include "util/FbxImporter.h"
#include "util/FileUtils.h"
#include "window/dialog/EditorSettingsWindow.h"
#include "project/ProjectModels.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    constexpr int kPreviewSize = 320;
    // the reference view the "about" screen heights assume (Unity's percentages have none)
    constexpr float kReferenceViewHeight = 1080.0f;

    std::string bytesText(uint64_t bytes){
        return ModelAudit::formatBytes(bytes);
    }

    std::string countText(long long value){
        std::string digits = std::to_string(value < 0 ? -value : value);
        for (int i = (int)digits.size() - 3; i > 0; i -= 3) digits.insert((size_t)i, ",");
        return (value < 0 ? "-" : "") + digits;
    }

    std::string savedText(double before, double after){
        if (before <= 0.0 || after >= before) return "-";
        char text[16];
        std::snprintf(text, sizeof(text), "%.0f%%", (1.0 - after / before) * 100.0);
        return text;
    }


}

struct ModelImporterView::PreviewJob {
    jobs::Task<std::shared_ptr<ModelPreviewGeometry>> geometry;
    jobs::Task<std::vector<uint8_t>> image;
    std::string error;
};

ModelImporterView::ModelImporterView(Project* project): project(project){
    ImporterPrompt::add(this, {[this](){ return hasPendingEdits(); },
                               [this](){ return assetPaths.size() == 1 ? fs::path(assetPaths[0]).filename().string()
                                                                      : std::to_string(assetPaths.size()) + " models"; },
                               [this](){ apply(); }, [this](){ revert(); }});
}

ModelImporterView::~ModelImporterView(){
    ImporterPrompt::remove(this);
    previewTexture.destroy();
}

ModelFamily ModelImporterView::shownFamily() const{
    return tab > 0 && tab <= (int)kModelFamilyCount ? (ModelFamily)(tab - 1) : ModelFamily::Desktop;
}

ModelImportSettings ModelImporterView::workingSettings() const{
    ModelImportSettings settings;
    ModelImportSettings::parse(form.working, settings);
    return settings;
}

void ModelImporterView::select(const std::vector<fs::path>& selection){
    std::vector<std::string> assets;
    for (const fs::path& path : selection){
        const fs::path absolute = (project->getProjectPath() / path).lexically_normal();
        if (!project->isInsideAssetsPath(absolute))
            continue;
        const std::string assetPath = project->normalizeToAssetsRelative(absolute).generic_string();
        if (isModelSource(assetPath))
            assets.push_back(assetPath);
    }
    std::string key;
    for (const std::string& path : assets)
        key += path + "\n";
    // another selection with edits not applied: the prompt decides (S53 R17)
    if (key != selectionKey && hasPendingEdits()){
        if (key != promptedKey){
            promptedKey = key;
            ImporterPrompt::guard(nullptr);
        }
        return;
    }
    promptedKey.clear();
    // the stored settings changed under us (undo, an agent, a pull): read them again
    bool changed = key != selectionKey;
    if (!changed && !hasPendingEdits()){
        for (size_t i = 0; i < assetPaths.size() && !changed; i++){
            const YAML::Node now = SetAssetMetaCmd::read(project->getAssetsPath() / FileUtils::pathFromUtf8(assetPaths[i]), ModelImportSettings::metaKey);
            changed = importer::dump(now && !now.IsNull() ? now : YAML::Node()) != importer::dump(stored[i]);
        }
    }
    if (!changed)
        return;
    if (key != selectionKey){
        tab = 0;
        pageTab = 0;
        geometryKey.clear();
        geometry.reset();
    }
    selectionKey = key;
    assetPaths = assets;
    stored.clear();
    for (const std::string& path : assetPaths){
        const YAML::Node section = SetAssetMetaCmd::read(project->getAssetsPath() / FileUtils::pathFromUtf8(path), ModelImportSettings::metaKey);
        stored.push_back(section && !section.IsNull() ? YAML::Clone(section) : YAML::Node());
    }
    std::vector<YAML::Node> sections;
    for (const YAML::Node& section : stored)
        sections.push_back(section ? section : YAML::Node(YAML::NodeType::Map));
    form.reset(sections);
    // the numbers of every platform of the first one, the shown platform's of the others
    ModelCookQueue& queue = ModelCookQueue::get();
    if (queue.getProject() == project){
        for (size_t i = 0; i < assetPaths.size(); i++)
            for (size_t f = 0; f < (i == 0 ? kModelFamilyCount : 1); f++)
                queue.request(assetPaths[i], (ModelFamily)f, ModelCookQueue::Selected);
    }
    refreshRows(true);
}

void ModelImporterView::refreshRows(bool force){
    const auto now = std::chrono::steady_clock::now();
    if (!force && rowsFamily == (int)shownFamily() && now - rowsAt < std::chrono::milliseconds(500))
        return;
    rowsAt = now;
    rowsFamily = (int)shownFamily();
    // read on a worker (#515): until it lands the rows say what was known, and are made again next frame
    if (!ModelUsageIndex::get().refreshInBackground(*project))
        rowsAt = now - std::chrono::milliseconds(500);
    rows.clear();
    for (const std::string& path : assetPaths)
        rows.push_back(ModelAudit::row(*project, path, shownFamily()));
}

void ModelImporterView::revert(){
    form.touched.clear();
    selectionKey.clear();
}

void ModelImporterView::apply(){
    if (!hasPendingEdits())
        return;
    std::vector<YAML::Node> sections;
    for (const YAML::Node& section : stored){
        ModelImportSettings parsed;
        std::string error;
        if (!ModelImportSettings::parse(form.merged(section), parsed, &error)){
            editor::getEditorHost().registerAlert("Model Import Settings", "Not applied: " + error);
            return;
        }
        sections.push_back(parsed.isDefault() ? YAML::Node() : parsed.serialize());
    }
    std::vector<std::string> changed;
    std::string error;
    if (!writeModelSections(*project, assetPaths, sections, "Set Model Import Settings", changed, error)){
        editor::getEditorHost().registerAlert("Model Import Settings", "Nothing was applied: " + error + ".");
        return;
    }
    form.touched.clear();
    selectionKey.clear();
}

void ModelImporterView::drawPreview(){
    const ModelAuditRow* row = rows.empty() ? nullptr : &rows[0];
    const bool cooked = showCooked && row && row->hasState && row->state.status == ModelCookStatus::Cooked;
    const fs::path absolute = project->getAssetsPath() / FileUtils::pathFromUtf8(assetPaths[0]);
    const fs::path source = FbxImporter::isFbxFile(absolute) ? project->models().getImportedModelPath(absolute) : absolute;
    std::error_code ec;
    const auto written = fs::last_write_time(source, ec);
    const std::string gKey = cooked ? "cooked|" + row->state.record.key
                                    : "source|" + source.generic_string() + "|" + std::to_string(ec ? 0 : (long long)written.time_since_epoch().count());
    if (gKey != geometryKey){
        geometryKey = gKey;
        imageKey.clear();
        auto job = std::make_shared<PreviewJob>();
        const fs::path file = cooked ? ModelCookQueue::get().getCache().artifactPath(row->state.record.key) : source;
        const fs::path baseDir = absolute.parent_path();
        jobs::SubmitOptions options;
        options.lane = jobs::Lane::Background;
        options.name = "model-preview";
        job->geometry = jobs::submit([job, file, baseDir](){
            auto out = std::make_shared<ModelPreviewGeometry>();
            GltfDocument doc;
            std::vector<uint8_t> bytes;
            std::ifstream in(file, std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            if (!doc.loadMemory(bytes, baseDir, file.filename().string(), job->error) || !loadPreviewGeometry(doc, *out, job->error))
                return std::shared_ptr<ModelPreviewGeometry>();
            return out;
        }, options);
        geometryJob = job;
    }
    if (geometryJob && geometryJob->geometry.isReady()){
        try { geometry = geometryJob->geometry.get(); } catch (const std::exception& e) { geometry.reset(); geometryJob->error = e.what(); }
        previewError = geometry ? std::string() : geometryJob->error;
        geometryJob.reset();
        imageKey.clear();
    }
    char key[128];
    std::snprintf(key, sizeof(key), "%.3f|%.3f|%d|%d|%p", yaw, pitch, wireframe ? 1 : 0, forceLod, (void*)geometry.get());
    if (geometry && key != imageKey && !imageJob){
        imageKey = key;
        auto job = std::make_shared<PreviewJob>();
        const std::shared_ptr<ModelPreviewGeometry> shown = geometry;
        const float y = yaw, p = pitch;
        const bool wire = wireframe;
        const int level = forceLod;
        jobs::SubmitOptions options;
        options.lane = jobs::Lane::Background;
        options.name = "model-preview";
        job->image = jobs::submit([shown, y, p, wire, level](){
            return rasterizePreview(*shown, kPreviewSize, kPreviewSize, y, p, wire, level);
        }, options);
        imageJob = job;
    }
    if (imageJob && imageJob->image.isReady()){
        std::vector<uint8_t> rgba;
        try { rgba = imageJob->image.get(); } catch (const std::exception&) { rgba.clear(); }
        imageJob.reset();
        if (!rgba.empty()){
            unsigned char* pixels = static_cast<unsigned char*>(std::malloc(rgba.size()));
            if (pixels){
                std::memcpy(pixels, rgba.data(), rgba.size());
                previewTexture.destroy();
                TextureData data(kPreviewSize, kPreviewSize, (unsigned int)rgba.size(), ColorFormat::RGBA, 4, pixels);
                data.setDataOwned(false);
                previewTexture = Texture("editor-model-importer-preview-" + std::to_string(++previewSerial), data);
                previewTexture.getData().setDataOwned(true);
                previewTexture.setMinFilter(TextureFilter::LINEAR);
                previewTexture.setMagFilter(TextureFilter::LINEAR);
                previewTexture.load();
            }
        }
    }
    const float avail = ImGui::GetContentRegionAvail().x;
    const float size = std::min(avail, Theme::dpi(256.0f));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - size) * 0.5f);
    TextureRender* render = previewTexture.getRender();
    if (render && geometry){
        // an item that takes the drag, the image drawn over it
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##model_preview", ImVec2(size, size));
        ImGui::GetWindowDrawList()->AddImage(Backend::getImGuiTexture(render), at, ImVec2(at.x + size, at.y + size));
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)){
            const ImVec2 delta = ImGui::GetIO().MouseDelta;
            yaw += delta.x * 0.01f;
            pitch = std::clamp(pitch + delta.y * 0.01f, -1.5f, 1.5f);
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Drag to orbit. Drawn on the CPU from the %s file.", cooked ? "cooked" : "source");
    }else if (!previewError.empty()){
        inspectornotes::dim("%s", previewError.c_str());
    }else{
        inspectornotes::dim("Loading preview...");
    }
    static const char* const modes[] = {"Shaded", "Wireframe"};
    int mode = wireframe ? 1 : 0;
    responsive::Flow tools;
    const float modeWidth = tools.fieldWidth(inspectorrow::needCombo(modes, 2));
    tools.next(modeWidth);
    ImGui::SetNextItemWidth(modeWidth);
    if (ImGui::Combo("##preview_mode", &mode, modes, 2))
        wireframe = mode == 1;
    tools.nextCheckbox("Source");
    if (ImGui::RadioButton("Source", !showCooked)) showCooked = false;
    tools.nextCheckbox("Cooked");
    if (ImGui::RadioButton("Cooked", showCooked)) showCooked = true;
    const int levels = geometry ? geometry->levelCount : 1;
    forceLod = std::min(forceLod, levels - 1);
    ImGui::SetNextItemWidth(-1);
    ImGui::SliderInt("##force_lod", &forceLod, 0, std::max(0, levels - 1), "Force LOD %d");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Draws the baked level (Cooked: the file's JE_mesh_lods levels).");
}

void ModelImporterView::drawMeshes(const ResolvedModelSettings& r){
    const std::string prefix = tab > 0 ? std::string("platforms.") + modelFamilyName(shownFamily()) + "." : std::string();
    // one size for every platform: the Default tab sets it
    if (tab == 0){
        const bool cooked = std::all_of(assetPaths.begin(), assetPaths.end(), [](const std::string& path){ return ModelCooker::isCookableModel(path); });
        ImGui::BeginDisabled(!cooked);
        form.floatField("Scale Factor", "scaleFactor", r.scaleFactor, 0.0001f, 10000.0f, "%.4g",
                        cooked ? "Scales the model when it is cooked: its meshes, node positions, skin and animated positions (0.01 turns "
                        "centimetres into metres)." : "Applies to glTF and FBX models: an OBJ is not cooked.");
        ImGui::EndDisabled();
    }
    const std::vector<std::string>& optimize = modelEnumValues("optimizeMesh");
    form.comboField("Optimize Mesh", prefix + "optimizeMesh", optimize, {"Everything", "Polygon Order", "Vertex Order", "Nothing"},
                    optimizeMeshName(r.optimizeMesh), "Reorders triangles for the vertex cache and overdraw, and vertices for the "
                    "fetch; Everything also welds exact duplicates. Blended submeshes keep their triangle order.");
    form.comboField("Mesh Compression", prefix + "meshCompression", modelEnumValues("meshCompression"), {"Off", "Lossless", "Low", "Medium", "High"},
                    meshCompressionName(r.meshCompression), "Lossless stores the same values in less space. Low, Medium and High keep fewer "
                    "bits: smaller files, a small change the table below measures.");
    form.boolField("Weld Vertices", prefix + "weldVertices", r.weldVertices, "Merges vertices whose every attribute is the same.");
    form.comboField("Index Format", prefix + "indexFormat", modelEnumValues("indexFormat"), {"Auto", "16 bit", "32 bit"},
                    indexFormatName(r.indexFormat), "Auto takes 16 bits when a mesh's vertices fit (65,535 or fewer).");
    form.comboField("Read/Write", prefix + "readWrite", modelEnumValues("readWrite"), {"Automatic", "On"}, modelReadWriteName(r.readWrite),
                    "Automatic keeps the mesh data on the CPU in games only when something reads it there; On always keeps it.");
    if (!rows.empty() && assetPaths.size() == 1){
        const ModelReadWriteDecision& decision = rows[0].readWrite;
        inspectorrow::noteRow();
        ImGui::BeginGroup();
        if (decision.keep)
            inspectornotes::dim("Kept: %s", decision.reasons.empty() ? "" : decision.reasons.front().c_str());
        else
            textfit::wrappedDisabled("Released after upload: nothing at runtime reads it");
        ImGui::EndGroup();
        if (decision.reasons.size() > 1 && ImGui::IsItemHovered()){
            ImGui::BeginTooltip();
            for (const std::string& reason : decision.reasons) ImGui::TextUnformatted(reason.c_str());
            ImGui::EndTooltip();
        }
    }
    form.comboField("Normals", prefix + "normals", modelEnumValues("normals"), {"Import", "Calculate", "None"}, modelNormalsName(r.normals),
                    "Import keeps the file's normals. Calculate makes normals that crease at the Smoothing Angle (or follow the "
                    "smoothing groups). None writes none: every face shades flat.");
    if (r.normals == ModelNormals::Calculate){
        // the smoothing groups are each model's own: the Default tab sets them for every platform
        if (tab == 0)
            form.comboField("Smoothness Source", "smoothnessSource", modelEnumValues("smoothnessSource"),
                            {"From Angle", "From Smoothing Groups", "Prefer Smoothing Groups"}, smoothnessSourceName(r.smoothnessSource),
                            "What makes an edge hard: the Smoothing Angle, or an FBX's smoothing groups (read when the FBX is "
                            "converted; a file without them uses the angle).");
        ImGui::BeginDisabled(r.smoothnessSource == SmoothnessSource::FromSmoothingGroups);
        form.floatSlider("Smoothing Angle", prefix + "smoothingAngle", r.smoothingAngle, 0.0f, 180.0f, "%.0f\xC2\xB0",
                         "Edges sharper than this stay hard.");
        ImGui::EndDisabled();
        form.comboField("Normals Weighting", prefix + "normalsWeighting", modelEnumValues("normalsWeighting"), {"Area And Angle", "Area"},
                        normalsWeightingName(r.normalsWeighting.value_or(NormalsWeighting::AreaAndAngle)),
                        "How the faces at a corner add up: by their area and their angle there (Unity's default), or by area.");
    }
    if (r.normals != ModelNormals::None)
        form.comboField("Tangents", prefix + "tangents", modelEnumValues("tangents"), {"Import", "Calculate Mikktspace", "None"},
                        modelTangentsName(r.tangents), "Import keeps the file's tangents. Calculate Mikktspace makes them from the "
                        "normals and the first UV set, as normal maps are baked. None writes none.");
    form.boolField("Ship Source File", prefix + "shipSource", r.shipSource,
                   "Exports keep the source model next to its cook (code that reads the file itself).");
    // one value for every platform (the bake reads one set): the Default tab only
    if (tab == 0)
        form.boolField("Generate Lightmap UVs", "generateLightmapUvs", r.generateLightmapUVs,
                       "Unwraps each mesh into its second UV set, replacing one the file has, for baked lighting. Refused "
                       "when a material samples the second UV set.");
}

void ModelImporterView::drawRestPose(const ModelImportSettings& settings){
    const RestPose pose = settings.values.restPose.value_or(RestPose::NodeValues);
    form.comboField("Rest Pose", "restPose", modelEnumValues("restPose"), {"Node Values", "First Frame"}, restPoseName(pose),
                    "The pose the model imports in: its nodes' values, or a take's first frame (Unity's imported pose). The "
                    "skin's bind pose is kept.");
    if (pose != RestPose::FirstFrame)
        return;
    const std::string key = assetPaths.empty() ? std::string() : assetPaths[0];
    if (key != takesKey){
        takesKey = key;
        takes.clear();
        const fs::path absolute = (project->getAssetsPath() / FileUtils::pathFromUtf8(key)).lexically_normal();
        std::vector<anim::ModelClipInfo> clips;
        std::string error;
        if (anim::listModelFileClips(FileUtils::pathToUtf8(project->models().getImportedModelPath(absolute)), clips, &error))
            for (const anim::ModelClipInfo& clip : clips) takes.push_back(clip.name);
    }
    std::vector<std::string> names = takes;
    const std::string shown = settings.values.restPoseTake.value_or(takes.empty() ? std::string() : takes[0]);
    if (std::find(names.begin(), names.end(), shown) == names.end() && !shown.empty())
        names.insert(names.begin(), shown);
    if (names.empty()){
        inspectorrow::noteRow();
        textfit::wrappedDisabled("The file has no take: the nodes keep their values");
        return;
    }
    form.comboField("Take", "restPoseTake", names, names, shown, "The take whose first frame the nodes take.");
}

void ModelImporterView::drawLevels(const ResolvedModelSettings& r){
    const std::string prefix = tab > 0 ? std::string("platforms.") + modelFamilyName(shownFamily()) + "." : std::string();
    form.comboField("Generate LODs", prefix + "generateLods", modelEnumValues("generateLods"), {"Automatic", "On", "Off"},
                    generateLodsName(r.generateLods), "Automatic bakes the levels the runtime would build; On bakes LOD Count levels of "
                    "the Reduction; Off bakes none.");
    ImGui::BeginDisabled(r.generateLods != GenerateLods::On);
    form.comboField("LOD Count", prefix + "lodCount", {"1", "2", "3"}, {"1", "2", "3"}, std::to_string(r.lodCount), "Levels after LOD 0.");
    form.comboField("Reduction", prefix + "lodReduction", modelEnumValues("lodReduction"), {"Preserve Detail", "Balanced", "Smallest"},
                    lodReductionName(r.lodReduction), "Preserve Detail keeps 60% a level with a tight error, Balanced 50%, Smallest 35%.");
    ImGui::EndDisabled();
}

void ModelImporterView::drawBeforeAfter(){
    if (rows.empty())
        return;
    const ModelAuditRow& row = rows[0];
    const bool cooked = row.hasState && row.state.status == ModelCookStatus::Cooked && !row.state.stale;
    const char* pending = row.hasState && row.state.status == ModelCookStatus::Failed ? "failed"
                          : row.hasState && (row.state.status == ModelCookStatus::Queued || row.state.status == ModelCookStatus::Cooking || row.state.stale)
                              ? "cooking..." : "not cooked yet";
    const ModelCookRecord& record = row.state.record;
    // the levels: a read-only bar and the table
    if (cooked && !record.lods.empty()){
        const float width = ImGui::GetContentRegionAvail().x;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float height = ImGui::GetFrameHeight();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        // each level's share of the bar: where it is drawn as the model shrinks on screen
        std::vector<float> switches = {1.0f};
        for (const ModelLodLevelStats& level : record.lods){
            const double screen = level.error > 0.0 ? record.modelSize / (level.error * kReferenceViewHeight) : 1.0;
            switches.push_back((float)std::clamp(screen, 0.0, (double)switches.back()));
        }
        float x = at.x;
        for (size_t l = 0; l < switches.size(); l++){
            const float next = l + 1 < switches.size() ? switches[l + 1] : 0.0f;
            const float w = std::max(2.0f, (switches[l] - next) * width);
            float rgb[3];
            lodLevelColor((unsigned int)l, rgb);
            draw->AddRectFilled(ImVec2(x, at.y), ImVec2(std::min(x + w, at.x + width), at.y + height), ImGui::ColorConvertFloat4ToU32(ImVec4(rgb[0], rgb[1], rgb[2], 1.0f)));
            char label[48];
            std::snprintf(label, sizeof(label), "LOD %zu  %.0f%%", l, switches[l] * 100.0f);
            // a level too narrow for its label: the table below has its numbers
            if (ImGui::CalcTextSize(label).x + 2.0f * ImGui::GetStyle().FramePadding.x <= w)
                draw->AddText(ImVec2(x + ImGui::GetStyle().FramePadding.x, at.y + ImGui::GetStyle().FramePadding.y), IM_COL32(20, 20, 20, 255), label);
            x += w;
        }
        ImGui::InvisibleButton("##lod_bar", ImVec2(width, height));
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("About the screen height each level draws below, in a 1080-pixel view at the scene's default Threshold "
                              "and LOD Bias 1 (read only: selection follows the levels' errors).");
        FitTable table("model_lods", {{"Level", 3.3f, FitTable::MAIN}, {"Tris", 3.6f, 4}, {"Share", 2.8f, 1}, {"Differs by at most", 3.0f, 3}, {"Below", 2.8f, 2}});
        if (table.begin(ImGuiTableFlags_BordersInnerH)){
            auto levelRow = [&](const std::string (&cells)[5], bool measured){
                table.nextRow([&](int column){ return cells[column]; });
                for (int column = 0; column < 5; column++){
                    if (!ImGui::TableNextColumn())
                        continue;
                    table.text(cells[column]);
                    if (measured && column == 3 && !table.anyLeftOut())
                        ImGui::SetItemTooltip("The largest distance measured from the source's surface, as a share of the model's size.");
                    if (measured && column == 4 && !table.anyLeftOut())
                        ImGui::SetItemTooltip("About the screen height this level draws below (the bar above says how it is measured).");
                }
            };
            levelRow({"LOD 0", countText(record.after.triangles), "100%", "exact", "-"}, false);
            for (size_t l = 0; l < record.lods.size(); l++){
                const ModelLodLevelStats& level = record.lods[l];
                char share[24], deviation[24], below[24];
                std::snprintf(share, sizeof(share), "%.0f%%", level.share * 100.0);
                std::snprintf(deviation, sizeof(deviation), "%.2g%%", level.deviation * 100.0);
                std::snprintf(below, sizeof(below), "~%.0f%%", switches[l + 1] * 100.0f);
                levelRow({"LOD " + std::to_string(level.level), countText(level.triangles), share, deviation, below}, true);
            }
            table.end();
        }
    }
    inspectornotes::dim("Before and after (%s)", modelFamilyLabel(row.family));
    FitTable table("model_before_after", {{"Measure", 5.8f, FitTable::MAIN}, {"Source", 4.0f, 2}, {"Cooked", 4.2f, 3}, {"Saved", 2.8f, 1}});
    if (!table.begin(ImGuiTableFlags_BordersInnerH))
        return;
    auto line = [&](const char* name, const std::string& before, const std::string& after, const std::string& saved){
        table.nextRow([&](int column) -> std::string { return column == 0 ? name : column == 1 ? before : column == 2 ? (cooked ? after : pending) : cooked ? saved : ""; });
        ImGui::TableNextColumn();
        table.text(name);
        ImGui::TableNextColumn();
        table.text(before);
        ImGui::TableNextColumn();
        if (!cooked) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        table.text(cooked ? std::string_view(after) : std::string_view(pending));
        if (!cooked) ImGui::PopStyleColor();
        ImGui::TableNextColumn();
        table.text(cooked ? std::string_view(saved) : std::string_view());
    };
    const std::string sourceTriangles = cooked ? countText(record.before.triangles) : countText(row.header.triangles);
    const std::string sourceVertices = cooked ? countText(record.before.vertices) : countText(row.header.vertices);
    line("Triangles", sourceTriangles, countText(record.after.triangles), "-");
    line("Vertices", sourceVertices, countText(record.after.vertices), savedText((double)record.before.vertices, (double)record.after.vertices));
    line("Mesh Memory", cooked ? bytesText(record.before.memoryBytes()) : bytesText(row.header.vertexBytes + row.header.indexBytes),
         bytesText(record.after.memoryBytes()), savedText((double)record.before.memoryBytes(), (double)record.after.memoryBytes()));
    line("Download", cooked ? bytesText(record.sourceBytes) : bytesText(row.header.fileBytes), bytesText(record.diskBytes),
         savedText((double)record.sourceBytes, (double)record.diskBytes));
    if (cooked)
        line("Visual Change", "", record.visualChange(), "");
    table.end();
}

void ModelImporterView::drawPlatformTable(){
    FitTable table("model_platforms", {{"Platform", 4.0f, FitTable::MAIN}, {"Memory", 4.2f, 3}, {"Download", 4.4f, 2}, {"LODs", 2.4f, 1}, {"Status", 4.6f, 4}});
    if (!table.begin(ImGuiTableFlags_BordersInnerH))
        return;
    ModelCookQueue& queue = ModelCookQueue::get();
    for (size_t f = 0; f < kModelFamilyCount; f++){
        ModelCookState state;
        const bool known = queue.getState(assetPaths[0], (ModelFamily)f, state);
        const bool cooked = known && state.status == ModelCookStatus::Cooked;
        const bool failed = known && state.status == ModelCookStatus::Failed;
        const std::string cells[] = {modelFamilyLabel((ModelFamily)f), cooked ? bytesText(state.record.after.memoryBytes()) : "",
                                     cooked ? bytesText(state.record.diskBytes) : "", cooked ? std::to_string(state.record.lods.size()) : "",
                                     failed ? "failed: " + state.error : !known ? "not cooked" : state.stale ? "cooking..." : modelCookStatusName(state.status)};
        table.nextRow([&](int column){ return cells[column]; });
        for (int column = 0; column < 4; column++){
            ImGui::TableNextColumn();
            table.text(cells[column]);
        }
        ImGui::TableNextColumn();
        if (failed){
            ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.35f, 1.0f), ICON_FA_TRIANGLE_EXCLAMATION " failed");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", state.error.c_str());
        }else{
            table.text(cells[4]);
        }
    }
    table.end();
}

void ModelImporterView::drawIssues(){
    if (rows.empty())
        return;
    const ModelAuditRow& row = rows[0];
    int index = 0;
    for (const ModelIssue& issue : row.issues){
        ImGui::PushID(index++);
        const bool error = issue.severity == "error";
        const ImVec4 color = error ? ImVec4(1.0f, 0.4f, 0.35f, 1.0f) : issue.severity == "warning" ? ImVec4(1.0f, 0.75f, 0.3f, 1.0f)
                                                                                                   : ImVec4(0.7f, 0.8f, 0.95f, 1.0f);
        ImGui::PushTextWrapPos(0.0f);
        inspectornotes::colored(color, "%s %s", error ? ICON_FA_CIRCLE_XMARK : ICON_FA_TRIANGLE_EXCLAMATION, issue.message.c_str());
        ImGui::PopTextWrapPos();
        // the failure row's actions (R18) and each warning's fix
        // the row's buttons on the line under its message, wrapping at the Inspector's edge (a
        // SameLine right after wrapped text would go on from the end of the text)
        responsive::Flow actions;
        auto actionButton = [&actions](const char* label){
            actions.nextSmallButton(label);
            return ImGui::SmallButton(label);
        };
        if (issue.fix == ModelIssue::Fix::Settings && actionButton(issue.fixLabel.c_str())){
            ModelSettingsEdit edit;
            for (const auto& [key, value] : issue.settings.items())
                edit.set.push_back({ModelAudit::metaKeyOf(key), value.is_boolean() ? YAML::Node(value.get<bool>()) : YAML::Node(value.get<std::string>())});
            YAML::Node section;
            std::string message;
            std::vector<std::string> changed;
            if (editModelSection(stored[0], edit, section, message))
                writeModelSections(*project, {assetPaths[0]}, {section}, "Set Model Import Settings", changed, message);
        }
        // a recook fixes a failed cook, and turns a Draco or WebP source into what games read
        // (R18 "Cook anyway"); an extension the engine cannot read needs the file exported again
        const bool cooked = row.hasState && row.state.status == ModelCookStatus::Cooked;
        const bool transcode = issue.code == "gltf-cook-transcodes" && !cooked;
        const bool recook = issue.fix == ModelIssue::Fix::Reimport || transcode || (error && issue.code != "gltf-required-extension");
        if (recook && actionButton(transcode ? "Cook anyway" : "Reimport")){
            PoseRigProvider::adoptNameRules(project, project->getAssetsPath() / FileUtils::pathFromUtf8(assetPaths[0]));
            ModelCookQueue::get().invalidate(assetPaths[0]);
            ModelCookQueue::get().request(assetPaths[0], shownFamily(), ModelCookQueue::Selected);
        }
        if (issue.fix == ModelIssue::Fix::SceneLod && actionButton(issue.fixLabel.c_str())){
            for (SceneProject& scene : project->getScenes()){
                if (project->normalizeToProjectRelative(scene.filepath).generic_string() != issue.scene || !scene.scene)
                    continue;
                CommandHistory* history = CommandHandle::get(scene.id);
                if (history) history->addCommand(new ScenePropertyCmd<bool>(project, scene.id, "mesh_lod_enabled", true));
            }
        }
        if (error){
            if (actionButton("Open Console")) editor::getEditorHost().openConsole();
            if (actionButton("Show in Explorer"))
                EditorSettingsWindow::openInFileManager((project->getAssetsPath() / FileUtils::pathFromUtf8(assetPaths[0])).parent_path());
        }
        ImGui::PopID();
    }
    if (row.hasState && row.state.status == ModelCookStatus::Cooked)
        for (const std::string& kept : row.state.record.keptOrder)
            inspectornotes::dim(ICON_FA_CIRCLE_INFO " Triangle order kept on %s", kept.c_str());
}

void ModelImporterView::drawMultiple(){
    long long trisAfter = 0;
    uint64_t memoryBefore = 0, memoryAfter = 0, downloadBefore = 0, downloadAfter = 0;
    int cooked = 0, cooking = 0, failed = 0;
    for (const ModelAuditRow& row : rows){
        const std::string status = row.status();
        cooked += status == "cooked" ? 1 : 0;
        cooking += status == "cooking" ? 1 : 0;
        failed += status == "failed" ? 1 : 0;
        if (status == "cooked"){
            trisAfter += row.state.record.after.triangles;
            memoryBefore += row.state.record.before.memoryBytes();
            memoryAfter += row.state.record.after.memoryBytes();
            downloadBefore += row.state.record.sourceBytes;
            downloadAfter += row.state.record.diskBytes;
        }
    }
    ImGui::TextWrapped("Totals (%s, %d cooked): %s tris | memory %s -> %s | download %s -> %s | %d/%zu cooked, %d cooking, %d failed",
                       modelFamilyLabel(shownFamily()), cooked, countText(trisAfter).c_str(), bytesText(memoryBefore).c_str(), bytesText(memoryAfter).c_str(),
                       bytesText(downloadBefore).c_str(), bytesText(downloadAfter).c_str(), cooked, rows.size(), cooking, failed);
    // the largest: a click inspects that one
    std::vector<const ModelAuditRow*> largest;
    for (const ModelAuditRow& row : rows) largest.push_back(&row);
    std::sort(largest.begin(), largest.end(), [](const ModelAuditRow* a, const ModelAuditRow* b){ return a->memoryBytes() > b->memoryBytes(); });
    inspectornotes::dim("Largest:");
    for (size_t i = 0; i < largest.size() && i < 5; i++){
        const ModelAuditRow& row = *largest[i];
        const std::string text = fs::path(row.assetPath).filename().string() + "  " + bytesText(row.memoryBytes()) + "  " + countText(row.triangles()) + " tris";
        bool cut = false;
        const std::string label = FitTable::label(text, ImGui::GetContentRegionAvail().x, "largest" + std::to_string(i), false, &cut);
        const bool picked = ImGui::Selectable(label.c_str());
        if (cut) ImGui::SetItemTooltip("%s", text.c_str());
        if (picked)
            project->setInspectedAssets({fs::path(row.projectPath)});
    }
}

bool ModelImporterView::draw(const std::vector<fs::path>& selection, const std::function<void(const std::string&)>& drawClips){
    // a selection of models and textures: one importer at a time
    int models = 0, textures = 0;
    for (const fs::path& path : selection){
        const std::string name = path.filename().string();
        models += isModelSource(name) ? 1 : 0;
        textures += isTextureSource(name) ? 1 : 0;
    }
    if (models > 0 && textures > 0){
        ImGui::TextWrapped("Narrow the selection: %d models, %d textures", models, textures);
        responsive::Flow choices;
        choices.nextButton("Select Models");
        if (ImGui::Button("Select Models")){
            std::vector<fs::path> keep;
            for (const fs::path& path : selection) if (isModelSource(path.filename().string())) keep.push_back(path);
            project->setInspectedAssets(keep);
        }
        choices.nextButton("Select Textures");
        if (ImGui::Button("Select Textures")){
            std::vector<fs::path> keep;
            for (const fs::path& path : selection) if (isTextureSource(path.filename().string())) keep.push_back(path);
            project->setInspectedAssets(keep);
        }
        return true;
    }
    // a model deleted from disk leaves the selection (looked at twice a second or so, not per frame)
    if (ImGui::GetFrameCount() % 30 == 0){
        std::vector<fs::path> kept;
        for (const fs::path& path : selection){
            std::error_code ec;
            const fs::path absolute = path.is_absolute() ? path : project->getProjectPath() / path;
            if (!isModelSource(path.filename().string()) || fs::exists(absolute, ec))
                kept.push_back(path);
        }
        if (kept.size() != selection.size()){
            project->setInspectedAssets(kept);
            return true;
        }
    }
    select(selection);
    if (assetPaths.empty())
        return false;
    refreshRows(false);

    importer::title(ICON_FA_CUBE, assetPaths.size() == 1 ? fs::path(assetPaths[0]).filename().string() : std::to_string(assetPaths.size()) + " models",
                    "Model Import Settings");
    // above what scrolls: one tab bar for both pages, whichever of them is shown
    if (assetPaths.size() == 1 && ImGui::BeginTabBar("model_importer_pages")){
        if (ImGui::BeginTabItem("Model")){ pageTab = 0; ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Animation")){ pageTab = 1; ImGui::EndTabItem(); }
        ImGui::EndTabBar();
    }
    // the Animation page has its own Revert and Apply
    const bool animationPage = assetPaths.size() == 1 && pageTab == 1;
    const char* const waits = project->isAnyScenePlaying() && hasPendingEdits() ? "Stop Play to apply import settings." : nullptr;
    if (!animationPage)
        importer::beginBody(selectionKey, waits);

    if (assetPaths.size() == 1){
        drawPreview();
        if (!rows.empty()){
            const ModelAuditRow& row = rows[0];
            if (row.hasState && row.state.status == ModelCookStatus::Cooked && !row.state.stale){
                const ModelCookRecord& r = row.state.record;
                ImGui::TextWrapped("%s cook: %s tris, %s verts, %s memory, %s download (source %s)", modelFamilyLabel(row.family),
                                   countText(r.after.triangles).c_str(), countText(r.after.vertices).c_str(), bytesText(r.after.memoryBytes()).c_str(),
                                   bytesText(r.diskBytes).c_str(), bytesText(r.sourceBytes).c_str());
            }else{
                inspectornotes::dim("%s", row.hasState && row.state.status == ModelCookStatus::Failed ? "The cook failed" : "Cooking...");
            }
        }
        if (animationPage){
            if (drawClips) drawClips(assetPaths[0]);
            return true;
        }
    }

    if (ImGui::BeginTabBar("model_importer_tabs")){
        if (ImGui::BeginTabItem("Default")){ tab = 0; ImGui::EndTabItem(); }
        for (size_t f = 0; f < kModelFamilyCount; f++){
            if (ImGui::BeginTabItem(modelFamilyLabel((ModelFamily)f))){ tab = (int)f + 1; ImGui::EndTabItem(); }
        }
        ImGui::EndTabBar();
    }
    const ModelImportSettings settings = workingSettings();
    const ResolvedModelSettings resolved = settings.resolve(shownFamily(), project->models().getModelSettings());
    auto section = [&](const char* title, auto&& body){
        if (Theme::foldoutHeader(title, ImGuiTreeNodeFlags_DefaultOpen)){
            if (inspectorrow::beginTable(title, ImGui::CalcTextSize("Material Creation Mode").x)){
                body();
                inspectorrow::endTable();
            }
        }
    };
    if (tab > 0){
        const std::string key = std::string("platforms.") + modelFamilyName(shownFamily()) + ".override";
        const YAML::Node value = form.value(key);
        section("Platform", [&]{
            form.boolField((std::string("Override for ") + modelFamilyLabel(shownFamily())).c_str(), key, value && value.as<bool>(false),
                           "This platform's own values of the settings below.");
        });
        ImGui::BeginDisabled(!(value && value.as<bool>(false)));
    }
    section("Meshes", [&]{ drawMeshes(resolved); });
    section("Level of Detail", [&]{ drawLevels(resolved); });
    if (tab > 0)
        ImGui::EndDisabled();
    // the FBX import's, one value for every platform (S98 REQ-35): the Default tab only
    if (tab == 0){
        const bool fbx = std::all_of(assetPaths.begin(), assetPaths.end(), [](const std::string& path){ return FbxImporter::isFbxFile(path); });
        section("Scene", [&]{
            ImGui::BeginDisabled(!fbx);
            // unset: the project's (Project Settings > Mesh)
            form.boolField("Collapse Single Root", "collapseSingleRoot",
                           settings.collapseSingleRoot.value_or(project->models().getModelSettings().collapseSingleRoot),
                           fbx ? "Unity's Preserve Hierarchy off: a file with one top node imports it as the model's own GameObject, "
                           "so the model's Transform replaces that node's (a transform taken from a Unity scene places it). Off keeps "
                           "the node, and the file's root, as GameObjects under the model." : "Applies to FBX models.");
            ImGui::EndDisabled();
        });
        section("Materials", [&]{
            ImGui::BeginDisabled(!fbx);
            // unset: the project's (Project Settings > Mesh)
            const MaterialCreationMode mode = settings.materialCreationMode.value_or(project->models().getModelSettings().materialCreationMode);
            form.comboField("Material Creation Mode", "materialCreationMode", modelEnumValues("materialCreationMode"), {"Import", "None"},
                            materialCreationModeName(mode), fbx ? "Import makes the FBX's materials and looks for their textures. None makes no "
                            "material, so nothing is looked for or warned about: every submesh draws with the default material."
                            : "Applies to FBX models: a glTF carries its own materials.");
            ImGui::EndDisabled();
        });
    }
    bool allFbx = !assetPaths.empty();
    for (const std::string& path : assetPaths) allFbx = allFbx && FbxImporter::isFbxFile(FileUtils::pathFromUtf8(path));
    if (tab == 0 && allFbx)
        section("Rig", [&]{ drawRestPose(settings); });

    ImGui::Separator();
    if (assetPaths.size() == 1){
        drawBeforeAfter();
        ImGui::Separator();
        drawPlatformTable();
        drawIssues();
    }else{
        drawMultiple();
    }

    importer::endBody();

    switch (importer::footer(hasPendingEdits(), waits == nullptr, waits)){
        case importer::Footer::Revert: revert(); break;
        case importer::Footer::Apply: apply(); break;
        case importer::Footer::None: break;
    }
    return true;
}
