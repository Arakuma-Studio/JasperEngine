// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "AvatarWindow.h"

#include "Project.h"
#include "Scene.h"
#include "Theme.h"
#include "animation/AnimationClip.h"
#include "animation/ClipConverters.h"
#include "animation/ClipEditorUtil.h"
#include "animation/KeyframeSampling.h"
#include "animation/ModelSubClips.h"
#include "component/ModelComponent.h"
#include "component/Transform.h"
#include "external/IconsFontAwesome6.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "pool/AnimationClipPool.h"
#include "pose/ModelRig.h"
#include "pose/PoseRigProvider.h"
#include "pose/PoseDofs.h"
#include "pose/PoseRanges.h"
#include "pose/PoseRig.h"
#include "util/FileUtils.h"
#include "util/ProjectChecks.h"
#include "util/ProjectFileWrites.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "util/Util.h"
#include "window/EditorModal.h"

#include <algorithm>
#include <cctype>
#include <cmath>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    std::string lower(std::string text){
        for (char& c : text) c = (char)std::tolower((unsigned char)c);
        return text;
    }

    // a combo of the skeleton's bones with Auto and None (true: `value` changed)
    bool boneCombo(const char* id, const std::optional<std::string>& value, const std::string& resolved,
                   const std::vector<std::string>& bones, const std::string& filter, std::optional<std::string>& out){
        const std::string preview = value ? (value->empty() ? std::string("None") : *value)
                                          : (resolved.empty() ? std::string("Auto (not found)") : "Auto: " + resolved);
        // cut to the box from what says least: "Auto: ", then the rig's "mixamorig:", then the middle
        const float room = ImGui::CalcItemWidth() - ImGui::GetFrameHeight() - 2.0f * ImGui::GetStyle().FramePadding.x;
        std::string shown = preview;
        const auto fits = [&]() { return ImGui::CalcTextSize(shown.c_str()).x <= room; };
        if (!fits() && (value ? !value->empty() : !resolved.empty())) shown = value ? *value : resolved;
        if (const size_t colon = shown.rfind(':'); !fits() && colon != std::string::npos && colon + 1 < shown.size()) shown = shown.substr(colon + 1);
        shown = responsive::middle(shown, room);
        bool changed = false;
        const bool open = ImGui::BeginCombo(id, shown.c_str(), ImGuiComboFlags_HeightLarge);
        if (!open && shown != preview) ImGui::SetItemTooltip("%s", preview.c_str());
        if (open){
            if (ImGui::Selectable("Auto", !value.has_value())){
                out.reset();
                changed = true;
            }
            ImGui::SetItemTooltip("Back to the name-based detection");
            if (ImGui::Selectable("None", value && value->empty())){
                out = std::string();
                changed = true;
            }
            ImGui::SetItemTooltip("Forced unmapped");
            ImGui::Separator();
            for (const std::string& bone : bones){
                if (!filter.empty() && lower(bone).find(filter) == std::string::npos) continue;
                if (ImGui::Selectable(bone.c_str(), value && *value == bone)){
                    out = bone;
                    changed = true;
                }
            }
            ImGui::EndCombo();
        }
        return changed;
    }

    const char* rowState(bool overridden, bool mapped, bool required){
        if (overridden) return mapped ? "override" : "none";
        if (!mapped) return required ? "missing" : "not found";
        return "auto";
    }

}

editor::AvatarWindow::AvatarWindow(Project* project): project(project){
}

editor::AvatarWindow::~AvatarWindow(){
    // the preview's owner token holds `this` in its stop
    stopPreview();
    PreviewOwner::release(previewToken);
}

void editor::AvatarWindow::setOpen(bool open){
    if (!open) stopPreview();
    windowOpen = open;
}

Scene* editor::AvatarWindow::scene() const{
    SceneProject* sceneProject = project ? project->getScene(sceneId) : nullptr;
    if (!sceneProject || !sceneProject->scene || !sceneProject->scene->isEntityCreated(entity)) return nullptr;
    return sceneProject->scene;
}

bool editor::AvatarWindow::openModel(uint32_t id, Entity target, std::string* error){
    stopPreview();
    SceneProject* sceneProject = project ? project->getScene(id) : nullptr;
    Scene* sceneptr = sceneProject ? sceneProject->scene : nullptr;
    const ModelComponent* component = sceneptr && sceneptr->isEntityCreated(target) ? sceneptr->findComponent<ModelComponent>(target) : nullptr;
    if (!component || component->filename.empty()){
        if (error) *error = "the GameObject has no Model";
        return false;
    }
    pose::Skeleton built;
    std::vector<Entity> entities;
    std::vector<Matrix4> folded;
    if (!pose::buildSkeleton(sceneptr, target, built, entities, &folded)){
        if (error) *error = "the model '" + component->filename + "' has no bones: an Avatar needs a skinned model";
        return false;
    }
    sceneId = id;
    entity = target;
    model = component->filename;
    skeleton = built;
    boneEntities = entities;
    bridges = folded;
    boundRevision = sceneptr->hierarchyRevision();
    bones.clear();
    for (const pose::SkeletonBone& bone : skeleton.bones) bones.push_back(bone.name);
    sidecar = project->resolveAssetPath(FileUtils::pathFromUtf8(pose::humanoidSidecarPath(model)));
    status.clear();
    statusError = false;
    pendingOpen = false;
    std::string problem;
    if (!readSaved(&problem)){
        status = "the sidecar cannot be read (" + problem + "): fix or delete it, then Apply";
        statusError = true;
    }
    edited = saved;
    testLoaded.reset();
    testBase.reset();
    testLocal.reset();
    testLocalWith.reset();
    resolve();
    return true;
}

bool editor::AvatarWindow::requestOpen(uint32_t id, Entity target, std::string* error){
    if (id == sceneId && target == entity && !model.empty() && scene()){
        // the bound model again: its working copy stays
        setOpen(true);
        requestFocus();
        return true;
    }
    if (isDirty() && !model.empty() && scene()){
        // unsaved edits of another model: asked first (drawClosePrompt opens it after)
        pendingOpen = true;
        pendingScene = id;
        pendingEntity = target;
        closePrompt = true;
        setOpen(true);
        requestFocus();
        return true;
    }
    if (!openModel(id, target, error)) return false;
    setOpen(true);
    requestFocus();
    return true;
}

bool editor::AvatarWindow::readSaved(std::string* problem){
    saved = pose::HumanoidOverrides();
    sidecarBytes.clear();
    sidecarProblem.clear();
    std::error_code ec;
    sidecarExists = fs::is_regular_file(sidecar, ec);
    sidecarTime = sidecarExists ? fs::last_write_time(sidecar, ec) : fs::file_time_type{};
    sidecarSize = sidecarExists ? fs::file_size(sidecar, ec) : 0;
    if (!sidecarExists) return true;
    std::vector<std::string> warnings;
    std::string why;
    if (!ProjectChecks::readFile(sidecar, sidecarBytes) || !pose::parseHumanoidOverrides(sidecarBytes, saved, warnings, &why)){
        saved = pose::HumanoidOverrides();
        sidecarProblem = ProjectChecks::projectRelative(project->getProjectPath(), sidecar) + ": " + (why.empty() ? std::string("cannot be read") : why);
        if (problem) *problem = why.empty() ? std::string("cannot be read") : why;
        return false;
    }
    return true;
}

void editor::AvatarWindow::rebind(){
    Scene* sceneptr = scene();
    if (!sceneptr) return;
    pose::Skeleton built;
    std::vector<Entity> entities;
    std::vector<Matrix4> folded;
    const bool ok = pose::buildSkeleton(sceneptr, entity, built, entities, &folded);
    boundRevision = sceneptr->hierarchyRevision();
    if (ok && entities == boneEntities && built.bones.size() == skeleton.bones.size()) return;   // the same bones
    // reimported (new bone entities) or another skeleton: the edits stay, the bones and the
    // preview are rebound
    const bool wasPreviewing = previewing;
    stopPreview();
    if (!ok){
        skeleton = pose::Skeleton();
        boneEntities.clear();
        bridges.clear();
        bones.clear();
        resolve();
        return;
    }
    skeleton = built;
    boneEntities = entities;
    bridges = folded;
    bones.clear();
    for (const pose::SkeletonBone& bone : skeleton.bones) bones.push_back(bone.name);
    resolve();
    if (wasPreviewing) setPreview(true);
}

void editor::AvatarWindow::syncWithProject(){
    Scene* sceneptr = scene();
    if (!sceneptr || model.empty()) return;
    // another model file on the GameObject: its own Avatar
    const ModelComponent* component = sceneptr->findComponent<ModelComponent>(entity);
    if (!component || component->filename != model){
        if (component && !component->filename.empty() && !isDirty()){
            openModel(sceneId, entity, nullptr);
        }else{
            stopPreview();
        }
        return;
    }
    if (sceneptr->hierarchyRevision() != boundRevision) rebind();
    // the sidecar written by someone else (undo, Map Bones, set_humanoid, the Inspector)
    std::error_code ec;
    const bool exists = fs::is_regular_file(sidecar, ec);
    const fs::file_time_type time = exists ? fs::last_write_time(sidecar, ec) : fs::file_time_type{};
    const uintmax_t size = exists ? fs::file_size(sidecar, ec) : 0;
    if (exists == sidecarExists && time == sidecarTime && size == sidecarSize) return;
    std::string bytes;
    if (exists) ProjectChecks::readFile(sidecar, bytes);
    if (exists == sidecarExists && bytes == sidecarBytes){
        sidecarTime = time;
        sidecarSize = size;
        return;
    }
    const bool clean = !isDirty();
    std::string problem;
    if (!readSaved(&problem)){
        status = "the sidecar changed on disk and cannot be read (" + problem + ")";
        statusError = true;
        return;
    }
    if (clean){
        edited = saved;
        resolve();
        status = "Reloaded: the sidecar changed on disk";
        statusError = false;
    }else{
        status = "The sidecar changed on disk: Discard takes it, Apply writes your edits over it";
        statusError = true;
    }
}

void editor::AvatarWindow::resolve(){
    current = Resolved();
    std::string error;
    Scene* sceneptr = scene();
    if (!pose::resolveHumanoid(skeleton, edited, current.humanoid, current.extra, &error, &current.notes, &current.extraError)){
        current.error = error;
        // what auto-detect and the overrides give, for the rows, even when it does not validate
        pose::HumanoidMap map;
        std::string ignored;
        pose::resolveHumanoid(skeleton, edited, map, &ignored, nullptr);
        current.humanoid = map;
        current.extra = pose::autoDetectExtraBones(skeleton, map);
        for (int x = 0; x < pose::HUMAN_EXTRA_BONE_COUNT; x++){
            if (edited.extraBones[(size_t)x]) current.extra.bones[(size_t)x] = *edited.extraBones[(size_t)x];
        }
        pose::noteSpineProxies(sceneptr, entity, current.humanoid, current.notes);
        return;
    }
    pose::noteSpineProxies(sceneptr, entity, current.humanoid, current.notes);
    auto rig = std::make_shared<pose::PoseRig>();
    if (sceneptr) rig->setSkin(pose::buildSkin(sceneptr, entity, skeleton, boneEntities));
    const std::array<float, pose::HUMAN_BONE_COUNT> twist = edited.twistDegrees();
    if (!rig->build(skeleton, current.humanoid, &error, &twist)){
        current.error = error;
        return;
    }
    current.rig = rig;
}

void editor::AvatarWindow::setBone(pose::HumanBone slot, const std::optional<std::string>& bone){
    edited.bones[(size_t)pose::boneIndex(slot)] = bone;
    resolve();
}

void editor::AvatarWindow::setExtraBone(pose::HumanExtraBone bone, const std::optional<std::string>& name){
    edited.extraBones[(size_t)pose::extraIndex(bone)] = name;
    resolve();
}

void editor::AvatarWindow::setTwist(pose::HumanBone slot, float degrees){
    const float clamped = std::isfinite(degrees) ? std::clamp(degrees, -pose::HUMANOID_MAX_TWIST, pose::HUMANOID_MAX_TWIST) : 0.0f;
    if (clamped == 0.0f) edited.twist[(size_t)pose::boneIndex(slot)].reset();
    else edited.twist[(size_t)pose::boneIndex(slot)] = clamped;
    resolve();
}

void editor::AvatarWindow::setAnimationType(pose::AnimationType type){
    // generic is the default: not written (a bones-only sidecar keeps its version 1 bytes)
    if (type == pose::AnimationType::Humanoid) edited.animationType = type;
    else edited.animationType.reset();
}

void editor::AvatarWindow::autoMapAll(){
    for (auto& bone : edited.bones) bone.reset();
    for (auto& bone : edited.extraBones) bone.reset();
    resolve();
}

void editor::AvatarWindow::clearOverrides(){
    // the overrides go; what the model is (its type, the naming rules of its import) stays
    const std::optional<pose::AnimationType> type = edited.animationType;
    const std::optional<int> rules = edited.nameRules;
    edited = pose::HumanoidOverrides();
    edited.animationType = type;
    edited.nameRules = rules;
    resolve();
}

bool editor::AvatarWindow::apply(std::string* error){
    if (sidecar.empty()){
        if (error) *error = "no model";
        return false;
    }
    if (!sidecarProblem.empty()){
        // the edits started from nothing: writing them would wipe the Avatar on disk
        const std::string why = PoseRigProvider::unreadableSidecarRefusal(sidecarProblem);
        if (error) *error = why;
        status = why;
        statusError = true;
        return false;
    }
    if (!current.extraError.empty()){
        // the runtime would drop these overrides (auto-detect instead): fixed here, not saved
        const std::string why = "Hands & Head: " + current.extraError + " (set the row to Auto or pick a bone under its hand / the head)";
        if (error) *error = why;
        status = why;
        statusError = true;
        return false;
    }
    std::string why;
    // (changed since the last frame: said first, a second Apply writes)
    std::string onDisk;
    if (ProjectChecks::readFile(sidecar, onDisk) && onDisk != sidecarBytes){
        if (!readSaved(&why)) status = "The sidecar changed on disk and cannot be read (" + why + "): not written";
        else status = "The sidecar changed on disk, not written: Discard takes it, Apply again writes your edits over it";
        statusError = true;
        if (error) *error = status;
        return false;
    }
    const std::string text = pose::writeHumanoidOverrides(edited);
    if (!ProjectFileWrites::writeUndoable(project, {{sidecar, text}}, why)){
        if (error) *error = why;
        status = why;
        statusError = true;
        return false;
    }
    saved = edited;
    // what is on disk now (syncWithProject then sees nothing new)
    sidecarBytes = text;
    std::error_code ec;
    sidecarExists = fs::is_regular_file(sidecar, ec);
    sidecarTime = sidecarExists ? fs::last_write_time(sidecar, ec) : fs::file_time_type{};
    sidecarSize = sidecarExists ? fs::file_size(sidecar, ec) : 0;
    status = "Applied: " + FileUtils::pathToUtf8(FileUtils::pathFromUtf8(model).filename()) + ".humanoid written (one undo step)";
    statusError = false;
    return true;
}

void editor::AvatarWindow::discard(){
    edited = saved;
    resolve();
}

// ---- preview ----

std::shared_ptr<anim::HumanoidTarget> editor::AvatarWindow::previewTarget() const{
    if (!current.rig) return nullptr;
    pose::ModelRigInfo info;
    info.rig = current.rig;
    info.humanoid = current.humanoid;
    info.extra = current.extra;
    auto target = std::make_shared<anim::HumanoidTarget>();
    if (!anim::buildHumanoidTarget(info, boneEntities, bridges, entity, model, *target)) return nullptr;
    return target;
}

void editor::AvatarWindow::setPreview(bool on){
    if (on == previewing) return;
    if (!on){
        stopPreview();
        return;
    }
    // the bones as they are now (a reload since the last frame)
    syncWithProject();
    Scene* sceneptr = scene();
    SceneProject* sceneProject = project ? project->getScene(sceneId) : nullptr;
    if (!sceneptr || !sceneProject || sceneProject->playState != ScenePlayState::STOPPED) return;
    // the model root is ours first: another preview of it (or above / below) restores before the
    // snapshot, and a delete, copy or save restores ours (9.R7)
    previewToken = PreviewOwner::acquire(sceneId, entity, sceneptr, "Avatar Configuration", [this](){
        restoreTransforms();
        previewing = false;
        testPlaying = false;
        previewToken = 0;
    });
    PreviewOwner::setWrites(previewToken, [this](Entity written){
        return previewing && std::find(boneEntities.begin(), boneEntities.end(), written) != boneEntities.end();
    });
    savedTransforms.clear();
    for (Entity bone : boneEntities){
        if (const Transform* transform = sceneptr->findComponent<Transform>(bone)){
            savedTransforms.push_back({bone, transform->position, transform->rotation});
        }
    }
    previewing = true;
    updatePreview();
}

void editor::AvatarWindow::setTestClip(const std::string& clip){
    testClip = clip;
    testLoaded.reset();
    testBase.reset();
    testLocal.reset();
    testLocalWith.reset();
    testSourceModel.clear();
    testError.clear();
    testTime = 0.0f;
    std::snprintf(testClipText, sizeof(testClipText), "%s", clip.c_str());
    if (clip.empty()) return;
    // played retargeted: a generic clip converts from its source model with the source's maps
    // (the one retarget path's: what a Retarget entry plays)
    testLoaded = anim::humanoidClipOf(AnimationClipPool::getOrLoad(clip, &testError), clip, &testError);
    testPoolRevision = AnimationClipPool::revision();
    // the generic clip itself: a model's sub-clip straight from the model (the pool serves the
    // clips of an Animation Type: Humanoid model converted with the saved sidecar)
    anim::SubClipReference sub;
    if (anim::parseSubClipReference(clip, sub)){
        ClipData data;
        std::vector<ClipWarning> warnings;
        std::string error;
        if (anim::buildModelSubClip(clip, data, warnings, &error)){
            testBase = AnimationClip::build(data, warnings, nullptr);
            testSourceModel = sub.model;
        }
        return;
    }
    std::shared_ptr<const AnimationClip> base = AnimationClipPool::getOrLoad(clip);
    if (base && !base->isHumanoid()){
        testBase = base;
        testSourceModel = ClipConverters::humanoidSourceModel(clip, base->toData());
    }
}

std::shared_ptr<const AnimationClip> editor::AvatarWindow::previewClip(){
    // a clip of this very model converts with the working copy (the pool's conversion has the
    // saved sidecar): mapping and twist edits show on the source side too
    // (whether edited or not: after an Apply or its undo the pool's copy is the old one)
    const bool own = testBase && !testSourceModel.empty() && current.rig &&
                     fs::path(testSourceModel).lexically_normal() == fs::path(model).lexically_normal();
    if (!own){
        // another model's clip: again when the pool changed (its source model or sidecar)
        if (!testClip.empty() && testPoolRevision != AnimationClipPool::revision()){
            testPoolRevision = AnimationClipPool::revision();
            std::string error;
            if (std::shared_ptr<const AnimationClip> again = anim::humanoidClipOf(AnimationClipPool::getOrLoad(testClip, &error), testClip, &error)){
                testLoaded = again;
            }
        }
        return testLoaded;
    }
    // converted once per working copy; a failure too (kept until the next edit)
    if (testLocalWith && *testLocalWith == edited) return testLocal ? testLocal : testLoaded;
    testLocal.reset();
    testLocalWith = edited;
    std::shared_ptr<const anim::HumanoidSource> cached;
    std::string error;
    if (!anim::HumanoidSourceCache::get(model, cached, &error) || !cached) return testLoaded;
    // the file's skeleton, bone paths and rest (the sidecar does not change them), the edited rig
    anim::HumanoidSource local = *cached;
    anim::setRetargetRig(local, current.rig, current.humanoid, current.extra);
    ClipData converted;
    std::vector<ClipWarning> warnings;
    if (!anim::convertToHumanoid(testBase->toData(), local, converted, warnings, &error)) return testLoaded;
    testLocal = AnimationClip::build(converted, warnings, nullptr);
    return testLocal;
}

void editor::AvatarWindow::setTestTime(float seconds){
    testTime = std::isfinite(seconds) ? std::max(0.0f, seconds) : 0.0f;
}

void editor::AvatarWindow::updatePreview(){
    if (!previewing) return;
    Scene* sceneptr = scene();
    std::shared_ptr<anim::HumanoidTarget> target = previewTarget();
    if (!sceneptr || !target) return;
    pose::HumanPose pose = current.rig->neutralPose();
    std::array<Quaternion, pose::HUMAN_EXTRA_BONE_COUNT> extra;
    std::vector<anim::HumanoidOutput> outputs;
    if (std::shared_ptr<const AnimationClip> clip = previewClip()){
        anim::HumanoidBinding binding;
        if (anim::bindHumanoidClip(*clip, target, binding)){
            binding.mirror = mirror;
            binding.footIK = footIK;
            anim::sampleHumanoidBinding(*clip, binding, anim::wrapClipTime(testTime, clip->getLength(), ClipWrapMode::Loop), nullptr);
            pose = binding.pose;
            outputs = binding.outputs;
        }
    }
    // the neutral pose of every slot; the clip's bones on top
    for (int b = 0; b < pose::HUMAN_BONE_COUNT; b++){
        const Entity bone = target->slotEntities[(size_t)b];
        Transform* transform = bone != NULL_ENTITY ? sceneptr->findComponent<Transform>(bone) : nullptr;
        if (!transform) continue;
        transform->rotation = target->bridgeRotationInverse[(size_t)b] * pose.rotations[(size_t)b];
        if (b == 0) transform->position = target->hipsBridgeInverse * pose.hipsPosition;
        transform->needUpdate = true;
    }
    for (const anim::HumanoidOutput& output : outputs){
        if (output.kind != anim::HumanoidOutput::Kind::Extra || !(mirror ? output.liveMirrored : output.liveUnmirrored)) continue;
        if (Transform* transform = sceneptr->findComponent<Transform>(output.entity)){
            transform->rotation = output.rotation;
            transform->needUpdate = true;
        }
    }
    (void)extra;
}

void editor::AvatarWindow::stopPreview(){
    if (!previewing) return;
    restoreTransforms();
    previewing = false;
    testPlaying = false;
    const PreviewOwner::Token token = previewToken;
    previewToken = 0;
    PreviewOwner::release(token);
}

void editor::AvatarWindow::restoreTransforms(){
    Scene* sceneptr = scene();
    if (!sceneptr){
        savedTransforms.clear();
        return;
    }
    for (const Saved& entry : savedTransforms){
        if (Transform* transform = sceneptr->isEntityCreated(entry.entity) ? sceneptr->findComponent<Transform>(entry.entity) : nullptr){
            transform->position = entry.position;
            transform->rotation = entry.rotation;
            transform->needUpdate = true;
        }
    }
    savedTransforms.clear();
}

void editor::AvatarWindow::stopTransientPreviews(){
    stopPreview();
}

void editor::AvatarWindow::clearSceneState(uint32_t id){
    if (id != sceneId) return;
    previewing = false;
    PreviewOwner::release(previewToken);
    previewToken = 0;
    pendingOpen = false;
    savedTransforms.clear();
    entity = NULL_ENTITY;
    model.clear();
    sidecar.clear();
}

void editor::AvatarWindow::projectClosed(){
    previewing = false;
    PreviewOwner::release(previewToken);
    previewToken = 0;
    pendingOpen = false;
    savedTransforms.clear();
    entity = NULL_ENTITY;
    model.clear();
    sidecar.clear();
    windowOpen = false;
}

// ---- drawing ----

void editor::AvatarWindow::show(){
    if (!windowOpen) return;
    if (focusRequested){
        ImGui::SetNextWindowFocus();
        focusRequested = false;
    }
    ImGui::SetNextWindowSize(ImVec2(Theme::dpi(620.0f), Theme::dpi(640.0f)), ImGuiCond_FirstUseEver);
    syncWithProject();
    bool open = true;
    if (ImGui::Begin(WINDOW_NAME, &open)){
        if (!scene() || model.empty()){
            if (previewing) stopPreview();
            drawEmptyState();
        }else{
            drawHeader();
            if (ImGui::BeginTabBar("##AvatarTabs")){
                if (ImGui::BeginTabItem("Mapping")){
                    if (tab != 0 && previewing) stopPreview();
                    tab = 0;
                    drawMapping();
                    ImGui::EndTabItem();
                }
                if (ImGui::BeginTabItem("Pose")){
                    tab = 1;
                    drawPose();
                    ImGui::EndTabItem();
                }
                if (ImGui::BeginTabItem("Notes")){
                    if (tab != 2 && previewing) stopPreview();
                    tab = 2;
                    drawNotes();
                    ImGui::EndTabItem();
                }
                ImGui::EndTabBar();
            }
        }
        drawClosePrompt();
    }
    ImGui::End();
    if (!open){
        // closing with changes asks first
        if (isDirty()) closePrompt = true;
        else setOpen(false);
    }
    if (previewing) updatePreview();
}

void editor::AvatarWindow::drawEmptyState(){
    // the skinned model selected in the Hierarchy, one click away
    SceneProject* sceneProject = project->getSelectedScene();
    const std::vector<Entity> selected = sceneProject && sceneProject->scene ? project->getSelectedEntities(sceneProject->id) : std::vector<Entity>();
    const bool usable = selected.size() == 1 && sceneProject->scene->isEntityCreated(selected[0]) && sceneProject->scene->findComponent<ModelComponent>(selected[0]);
    if (!usable){
        responsive::emptyState(ICON_FA_PERSON, "No model to configure", "Select a skinned model in the Hierarchy to map its bones to a humanoid.");
        return;
    }
    if (!emptyError.empty()) textfit::wrappedColored(Theme::Colors::ErrorText, emptyError.c_str());
    const std::string title = "Configure " + sceneProject->scene->getEntityName(selected[0]) + "'s Avatar";
    if (responsive::emptyState(ICON_FA_PERSON, title.c_str(), "Its bones mapped to a humanoid: clips of other characters play on it.", {"Use Selection"}) == 0){
        emptyError.clear();
        openModel(sceneProject->id, selected[0], &emptyError);
    }
}

void editor::AvatarWindow::drawHeader(){
    const std::string file = FileUtils::pathToUtf8(FileUtils::pathFromUtf8(model).filename());
    responsive::Flow title;
    const float fileWidth = title.fieldWidth(std::min(ImGui::CalcTextSize(file.c_str()).x + 1.0f, Theme::dpi(260.0f)));
    title.next(fileWidth);
    ImGui::AlignTextToFramePadding();
    responsive::pathText(file.c_str(), fileWidth);
    const bool humanoid = edited.isHumanoid();
    const float typeLabel = ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize("Animation Type").x;
    const float typeWidth = std::max(Theme::dpi(80.0f), title.fieldWidth(Theme::dpi(130.0f) + typeLabel) - typeLabel);
    title.next(typeWidth + typeLabel);
    ImGui::SetNextItemWidth(typeWidth);
    if (ImGui::BeginCombo("Animation Type", humanoid ? "Humanoid" : "Generic")){
        if (ImGui::Selectable("Generic", !humanoid)) setAnimationType(pose::AnimationType::Generic);
        ImGui::SetItemTooltip("Its clips play as they are (absolute bone rotations), on characters of this rig");
        if (ImGui::Selectable("Humanoid", humanoid)) setAnimationType(pose::AnimationType::Humanoid);
        ImGui::SetItemTooltip("Its clips play retargeted on any humanoid character");
        ImGui::EndCombo();
    }
    // the status chip
    const int slots = 22 - (int)std::count_if(current.humanoid.bones.begin(), current.humanoid.bones.end(), [](const std::string& b){ return b.empty(); });
    if (current.rig){
        const int fingers = current.extra.mappedCount(0, pose::HUMAN_FINGER_BONE_COUNT);
        const int eyes = current.extra.mappedCount(pose::extraIndex(pose::HumanExtraBone::LeftEye), 2);
        const bool jaw = !current.extra.bones[(size_t)pose::extraIndex(pose::HumanExtraBone::Jaw)].empty();
        char line[160];
        std::snprintf(line, sizeof(line), ICON_FA_BONE " Humanoid %d/22 · fingers %d/30 · eyes %d%s · human scale %.3f",
                      slots, fingers, eyes, jaw ? " · jaw" : "", current.rig->humanScale());
        textfit::wrappedColored(Theme::Colors::SubtleText, line);
    }else{
        textfit::wrappedColored(Theme::Colors::WarningText, (std::string(ICON_FA_TRIANGLE_EXCLAMATION " Not a humanoid: ") + current.error).c_str());
    }
    if (!current.extraError.empty()){
        textfit::wrappedColored(Theme::Colors::WarningText, (std::string(ICON_FA_TRIANGLE_EXCLAMATION " Hands & Head: ") + current.extraError).c_str());
        ImGui::SetItemTooltip("These overrides do not validate: auto-detect is used, and Apply refuses them");
    }
    ImGui::BeginDisabled(!isDirty() || !sidecarProblem.empty());
    if (ImGui::Button("Apply")){
        std::string error;
        apply(&error);
    }
    ImGui::SameLine();
    if (ImGui::Button("Discard")) discard();
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Back to the sidecar as saved");
    if (!status.empty()){
        textfit::flowNext(ImGui::CalcTextSize(status.c_str()).x, ImGui::GetCurrentWindow()->WorkRect.Max.x);
        textfit::wrappedColored(statusError ? Theme::Colors::ErrorText : Theme::Colors::SubtleText, status.c_str());
    }
    ImGui::Separator();
}

void editor::AvatarWindow::drawMapping(){
    responsive::Flow tools;
    tools.nextButton("Auto Map All");
    if (ImGui::Button("Auto Map All")) autoMapAll();
    ImGui::SetItemTooltip("Every body and hand bone back to the name-based detection");
    tools.nextButton("Clear Overrides");
    if (ImGui::Button("Clear Overrides")) clearOverrides();
    ImGui::SetItemTooltip("The mapping back to auto-detect and no twist corrections (the Animation Type stays)");
    const float filterWidth = tools.fieldWidth(Theme::dpi(180.0f));
    tools.next(filterWidth);
    ImGui::SetNextItemWidth(filterWidth);
    ImGui::InputTextWithHint("##AvatarFilter", ICON_FA_MAGNIFYING_GLASS " filter bones", boneFilter, sizeof(boneFilter));
    const std::string filter = lower(boneFilter);

    // a narrow window has no state column: the slot's colour says it, and its tooltip
    const float room = ImGui::GetContentRegionAvail().x;
    const bool showState = room >= Theme::dpi(420.0f);
    const float slotWidth = std::min(Theme::dpi(170.0f), room * 0.42f);
    auto row = [&](const char* name, bool required, const std::optional<std::string>& value, const std::string& resolved,
                   std::optional<std::string>& out){
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        const bool mapped = !resolved.empty() && !(value && value->empty());
        const bool missing = required && !mapped;
        const ImVec4 colour = missing ? Theme::Colors::ErrorText : value ? ImGui::GetStyle().Colors[ImGuiCol_Text] : Theme::Colors::SubtleText;
        // Unity's form of the slot; the file and scripts keep "left_upper_arm"
        ImGui::PushStyleColor(ImGuiCol_Text, colour);
        textfit::text((clipui::titleCase(name) + (required ? " *" : "")).c_str(), ImGui::GetColumnWidth());
        ImGui::PopStyleColor();
        ImGui::SetItemTooltip("%s%s: %s", name, required ? " (required)" : "", rowState(value.has_value(), mapped, required));
        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(-1.0f);
        const bool changed = boneCombo("##bone", value, resolved, bones, filter, out);
        if (showState){
            ImGui::TableSetColumnIndex(2);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(colour, "%s", rowState(value.has_value(), mapped, required));
        }
        return changed;
    };
    const float height = std::max(ImGui::GetContentRegionAvail().y, 5.0f * ImGui::GetFrameHeightWithSpacing());
    if (ImGui::BeginTable("##AvatarMapping", showState ? 3 : 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH, ImVec2(0, height))){
        ImGui::TableSetupColumn("Bone", ImGuiTableColumnFlags_WidthFixed, slotWidth);
        ImGui::TableSetupColumn("Skeleton bone", ImGuiTableColumnFlags_WidthStretch);
        if (showState) ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthFixed, Theme::dpi(70.0f));
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableHeadersRow();
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::TextColored(Theme::Colors::SubtleText, "Body");
        for (int b = 0; b < pose::HUMAN_BONE_COUNT; b++){
            const pose::HumanBone slot = pose::boneAt(b);
            ImGui::PushID(b);
            std::optional<std::string> out;
            if (row(pose::humanBoneName(slot), pose::humanBoneInfo(slot).required, edited.bones[(size_t)b], current.humanoid.bones[(size_t)b], out)){
                setBone(slot, out);
            }
            ImGui::PopID();
        }
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::TextColored(Theme::Colors::SubtleText, "Hands & Head");
        for (int x = 0; x < pose::HUMAN_EXTRA_BONE_COUNT; x++){
            const pose::HumanExtraBone bone = pose::extraAt(x);
            ImGui::PushID(100 + x);
            std::optional<std::string> out;
            if (row(pose::humanExtraBoneName(bone), false, edited.extraBones[(size_t)x], current.extra.bones[(size_t)x], out)){
                setExtraBone(bone, out);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

void editor::AvatarWindow::drawPose(){
    bool preview = previewing;
    if (ImGui::Checkbox("Neutral pose in the Scene view", &preview)) setPreview(preview);
    ImGui::SetItemTooltip("The rig's computed neutral standing pose: every humanoid clip is relative to it");
    textfit::wrappedColored(Theme::Colors::SubtleText, "Twist corrections turn a bone's neutral pose about its direction: they apply to every "
                                                      "humanoid clip and pose animation on this model.");
    // the test clip
    ImGui::SetNextItemWidth(std::min(Theme::dpi(300.0f), ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemInnerSpacing.x - ImGui::CalcTextSize("Test clip").x));
    if (ImGui::InputTextWithHint("Test clip", "models/hero.gltf#Walk or anim/walk.anim", testClipText, sizeof(testClipText),
                                 ImGuiInputTextFlags_EnterReturnsTrue)){
        setTestClip(testClipText);
        if (!previewing) setPreview(true);
    }
    if (ImGui::BeginDragDropTarget()){
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("resource_files")){
            const std::vector<std::string> files = Util::getStringsFromPayload(payload);
            if (!files.empty()){
                setTestClip(FileUtils::pathToGenericUtf8(project->normalizeToAssetsRelative(FileUtils::pathFromUtf8(files[0]))));
                if (!previewing) setPreview(true);
            }
        }
        ImGui::EndDragDropTarget();
    }
    if (!testError.empty()) textfit::wrappedColored(Theme::Colors::ErrorText, testError.c_str());
    const std::shared_ptr<const AnimationClip> playing = testLoaded ? testLoaded : testBase;
    if (playing){
        responsive::Flow transport;
        transport.nextButton(ICON_FA_PAUSE);
        if (ImGui::Button(testPlaying ? ICON_FA_PAUSE : ICON_FA_PLAY)) testPlaying = !testPlaying;
        float time = testTime;
        const float timeWidth = std::min(Theme::dpi(220.0f), transport.fieldWidth(Theme::dpi(220.0f)) - textfit::buttonWidth(ICON_FA_PAUSE) - ImGui::GetStyle().ItemSpacing.x);
        transport.next(timeWidth);
        ImGui::SetNextItemWidth(timeWidth);
        if (ImGui::SliderFloat("##TestTime", &time, 0.0f, std::max(0.01f, playing->getLength()), "%.2f s")) setTestTime(time);
        if (testPlaying){
            testTime += ImGui::GetIO().DeltaTime;
            if (testTime > playing->getLength()) testTime = 0.0f;
        }
        transport.nextCheckbox("Mirror");
        ImGui::Checkbox("Mirror", &mirror);
        transport.nextCheckbox("Foot IK");
        ImGui::Checkbox("Foot IK", &footIK);
    }
    ImGui::Separator();
    if (!current.rig){
        textfit::wrappedColored(Theme::Colors::WarningText, ("Map the bones first (Mapping tab): " + current.error).c_str());
        return;
    }
    // #114: the neutral palms from the fingers: a rig modelled with the palms forward or backward
    // gets the hand twists that turn them toward the body (as every clip and pose expects)
    {
        const float left = pose::neutralPalmTwist(*current.rig, current.extra, pose::BodySide::Left);
        const float right = pose::neutralPalmTwist(*current.rig, current.extra, pose::BodySide::Right);
        if (std::isfinite(left) || std::isfinite(right)){
            ImGui::AlignTextToFramePadding();
            ImGui::TextWrapped("Palms: left %s, right %s from facing the body",
                        std::isfinite(left) ? (std::to_string((int)std::lround(left)) + " deg").c_str() : "?",
                        std::isfinite(right) ? (std::to_string((int)std::lround(right)) + " deg").c_str() : "?");
            textfit::flowNext(textfit::buttonWidth("Turn Palms to the Body"), ImGui::GetCurrentWindow()->WorkRect.Max.x);
            const bool off = (std::isfinite(left) && std::fabs(left) >= 1.0f) || (std::isfinite(right) && std::fabs(right) >= 1.0f);
            ImGui::BeginDisabled(!off);
            if (ImGui::Button("Turn Palms to the Body")){
                if (std::isfinite(left)) setTwist(pose::HumanBone::LeftHand, pose::wrapAngle(current.rig->twist(pose::HumanBone::LeftHand) + std::round(left)));
                if (std::isfinite(right)) setTwist(pose::HumanBone::RightHand, pose::wrapAngle(current.rig->twist(pose::HumanBone::RightHand) + std::round(right)));
            }
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("Sets the hands' twist corrections so the neutral pose has the palms toward the body, "
                                  "the index finger in front (measured from the finger bones). Apply to keep it.");
        }
    }
    if (ImGui::BeginTable("##AvatarTwist", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, std::max(ImGui::GetContentRegionAvail().y, 5.0f * ImGui::GetFrameHeightWithSpacing())))){
        ImGui::TableSetupColumn("Slot", ImGuiTableColumnFlags_WidthFixed, std::min(Theme::dpi(170.0f), ImGui::GetContentRegionAvail().x * 0.42f));
        ImGui::TableSetupColumn("Twist", ImGuiTableColumnFlags_WidthStretch);
        for (int b = 0; b < pose::HUMAN_BONE_COUNT; b++){
            const pose::HumanBone slot = pose::boneAt(b);
            if (!current.rig->has(slot)) continue;
            ImGui::PushID(b);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            textfit::text(clipui::titleCase(pose::humanBoneName(slot)).c_str(), ImGui::GetColumnWidth());
            ImGui::TableSetColumnIndex(1);
            float degrees = edited.twist[(size_t)b].value_or(0.0f);
            ImGui::SetNextItemWidth(-Theme::dpi(30.0f));
            if (ImGui::SliderFloat("##twist", &degrees, -180.0f, 180.0f, "%.1f deg")) setTwist(slot, degrees);
            ImGui::SameLine();
            ImGui::BeginDisabled(!edited.twist[(size_t)b].has_value());
            if (ImGui::SmallButton(ICON_FA_ROTATE_LEFT)) setTwist(slot, 0.0f);
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("No correction");
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

void editor::AvatarWindow::drawNotes(){
    if (!current.error.empty()) textfit::wrappedColored(Theme::Colors::ErrorText, current.error.c_str());
    if (current.notes.empty()) ImGui::TextColored(Theme::Colors::SubtleText, "Every bone was found by its name.");
    for (const std::string& note : current.notes){
        ImGui::Bullet();
        ImGui::TextWrapped("%s", note.c_str());
    }
}

void editor::AvatarWindow::drawClosePrompt(){
    if (closePrompt){
        ImGui::OpenPopup("Unsaved Avatar###AvatarClose");
        closePrompt = false;
    }
    if (EditorModal::begin("Unsaved Avatar###AvatarClose", nullptr, ImGuiWindowFlags_AlwaysAutoResize)){
        EditorModal::message("Apply the changes to " + FileUtils::pathToUtf8(FileUtils::pathFromUtf8(model).filename()) + ".humanoid" +
                             (pendingOpen ? " before opening another Avatar?" : "?"));
        EditorModal::error(statusError ? status : std::string());
        ImGui::Text(pendingOpen ? "Apply the changes to %s.humanoid before opening another Avatar?" : "Apply the changes to %s.humanoid?",
                    FileUtils::pathToUtf8(FileUtils::pathFromUtf8(model).filename()).c_str());
        // then: the requested model's Avatar, or the window closes
        auto next = [this](){
            if (pendingOpen){
                pendingOpen = false;
                std::string error;
                if (!openModel(pendingScene, pendingEntity, &error)){
                    status = error;
                    statusError = true;
                }
            }else{
                setOpen(false);
            }
        };
        // a failed Apply keeps the prompt (and the pending open) with its reason; Discard or Cancel
        if (statusError && !status.empty()) textfit::wrappedColored(Theme::Colors::ErrorText, status.c_str());
        if (EditorModal::button("Apply", "yes")){
            std::string error;
            if (apply(&error)){
                next();
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (EditorModal::button("Discard", "no")){
            discard();
            next();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (EditorModal::button("Cancel", "cancel")){
            pendingOpen = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}
