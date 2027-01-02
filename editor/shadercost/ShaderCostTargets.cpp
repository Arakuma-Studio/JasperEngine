// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderCostTargets.h"

#include "Engine.h"
#include "Project.h"
#include "component/FluidSimulationComponent.h"
#include "component/MeshComponent.h"
#include "component/ParticleSystemComponent.h"
#include "component/SplineComponent.h"
#include "component/TerrainComponent.h"
#include "component/TitleArtRendererComponent.h"
#include "component/UIDocumentComponent.h"
#include "component/VisualEffectComponent.h"
#include "device/QualityResolver.h"
#include "particles/ParticleCompiler.h"
#include "pool/ShaderPool.h"
#include "project/ProjectSettings.h"
#include "project/ProjectShaders.h"
#include "render/SSAOVariants.h"
#include "render/shadow/ShadowTiers.h"
#include "shader/ShaderManifest.h"
#include "shader/ShaderVariantCollector.h"
#include "shader/ShaderVariantCompiler.h"
#include "subsystem/MeshSystem.h"
#include "subsystem/ParticleSubsystem.h"
#include "subsystem/RenderSystem.h"
#include "subsystem/SplineSystem.h"
#include "subsystem/UIDocumentSystem.h"
#include "subsystem/UISystem.h"
#include "terrain/TerrainQuality.h"
#include "texture/MaterialPbr.h"
#include "util/FileUtils.h"
#include "util/ProjectChecks.h"
#include "util/ProjectUtils.h"
#include "util/Util.h"
#include "vfx/VfxInstance.h"
#include "vfx/VfxRender.h"

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <system_error>
#include <unordered_map>

namespace jasperengine::editor::shadercost {

namespace {

    // One variant once, with everything that draws it
    class TargetList {
    public:
        explicit TargetList(ShaderTargets& targets): targets(targets) {
            for (size_t i = 0; i < targets.shaders.size(); i++) index[targets.shaders[i].key] = i;
        }

        // the scene of the entities added from here on (DrawnShader::sceneId)
        void useScene(uint32_t id) { sceneId = id; }
        // of what draws from here on (DrawnShader::directionalLights)
        void useLights(bool onlyDirectional) { directionalLights = onlyDirectional; }
        DrawnShader* find(ShaderKey key) {
            const auto it = index.find(phoneVariant(key));
            return it != index.end() ? &targets.shaders[it->second] : nullptr;
        }

        void add(ShaderKey key, const std::string& pass, Entity entity = NULL_ENTITY, int submesh = -1, bool material = false) {
            key = phoneVariant(key);
            const auto [it, inserted] = index.try_emplace(key, targets.shaders.size());
            if (inserted) {
                targets.shaders.push_back({key, pass, {}, submesh, material});
                targets.shaders.back().sceneId = sceneId;
                targets.shaders.back().directionalLights = directionalLights;
            }
            DrawnShader& row = targets.shaders[it->second];
            row.directionalLights = row.directionalLights && directionalLights;
            std::vector<Entity>& entities = row.entities;
            // an id names a GameObject of one scene
            if (row.sceneId != sceneId) return;
            if (entity != NULL_ENTITY && std::find(entities.begin(), entities.end(), entity) == entities.end()) entities.push_back(entity);
        }
        void unlisted(const std::string& what) {
            if (std::find(targets.unlisted.begin(), targets.unlisted.end(), what) == targets.unlisted.end()) targets.unlisted.push_back(what);
        }

    private:
        ShaderTargets& targets;
        std::map<ShaderKey, size_t> index;
        uint32_t sceneId = 0;
        bool directionalLights = false;
    };

    // The variant of a mesh without what one draw of it adds: batched instances, a level's fade, the transparency mode
    ShaderKey withoutDrawBits(ShaderKey key) {
        if (ShaderPool::getShaderTypeFromKey(key) == ShaderType::MESH)
            key.properties &= ~(ShaderPool::getAutoInstancingProperty(ShaderType::MESH) | ShaderPool::getLodFadeProperty() |
                                ShaderPool::getLightingProperty(ShaderPool::LightingFeature::OIT));
        return phoneVariant(key);
    }

    // The variants RenderSystem derives for a component carry the built-in one a fork falls back to when it does not
    // build: the fork is what draws
    std::vector<ShaderKey> withoutFallbacks(const std::vector<ShaderKey>& keys) {
        std::vector<ShaderKey> drawn;
        for (const ShaderKey& key : keys) {
            const bool fallback = key.customId == 0 && std::any_of(keys.begin(), keys.end(), [&key](const ShaderKey& other) {
                return other.customId != 0 && other.type == key.type && other.properties == key.properties;
            });
            if (!fallback) drawn.push_back(key);
        }
        return drawn;
    }

    // A scene as the editor draws it and as a phone of the tier does
    struct PhoneScene {
        PhoneScene(Project* project, Scene* scene, const CostTier& tier): PhoneScene(project, scene) { ask(tier); }
        // `here` alone: the settings this editor draws with are the project's, before asBuild puts a build's in their place
        PhoneScene(Project* project, Scene* scene): project(project), scene(scene), renderer(scene->getSystem<RenderSystem>()), here(renderer->getMeshShaderEnvironment()) {}
        void ask(const CostTier& of) {
            tier = of;
            const QualityTargetScope scope = onPhone();
            phone = renderer->resolveMeshShaderEnvironment();
            phone.pbrTier = MaterialPbr::resolveTier(true, project->settings().getMobilePbrTier());
            phone.terrainDebugView = 0;
            // the Scene view's preview of a terrain quality is this editor's
            terraincore::TerrainQuality preview;
            if (terraincore::TerrainQualitySettings::getEditorPreview(preview)) phone.terrainForced = terraincore::TerrainQualitySettings::getGlobalOverride(phone.terrainForcedTier);
        }
        // what this thread asks is the phone's; Play's own heat stays with the tier it simulates
        QualityTargetScope onPhone() const { return {Platform::Android, tier.tier, tier.source == CostTier::Source::Simulated}; }

        Project* project;
        Scene* scene;
        CostTier tier;
        std::shared_ptr<RenderSystem> renderer;
        MeshShaderEnvironment here, phone;
        std::set<ShaderKey> passesHere;   // drawnHere
    };

    bool meshSettled(const MeshComponent& mesh) {
        return mesh.loaded && !mesh.needReload && !mesh.needVariantReload;
    }

    // What a loaded submesh draws with, and the phone's: the loaded variant with what the two environments change in it
    struct SubmeshKeys {
        ShaderKey here;
        ShaderKey phone;
    };
    SubmeshKeys colorKeys(const PhoneScene& view, Entity entity, const MeshComponent& mesh, unsigned int index) {
        const Submesh& submesh = mesh.submeshes[index];
        const std::string& sceneShader = view.scene->getDefaultCustomShader(ShaderType::MESH);
        const SubmeshShaderVariant here = view.renderer->getLoadedSubmeshVariant(entity, mesh, index, view.here);
        const SubmeshShaderVariant phone = view.renderer->getLoadedSubmeshVariant(entity, mesh, index, view.phone);
        const uint64_t defines = submesh.litDefineBits ^ MaterialPbr::getDefineBits(here.litDefines) ^ MaterialPbr::getDefineBits(phone.litDefines);
        const auto key = [&](uint64_t properties, uint64_t defineBits) {
            const std::string reference = RenderSystem::getSubmeshShaderReference(mesh, submesh, sceneShader, MaterialPbr::getDefinesFromBits(defineBits));
            return ShaderPool::getShaderKey(ShaderType::MESH, properties, ShaderPool::registerCustomShader(reference));
        };
        return {key(submesh.shaderProperties, submesh.litDefineBits), phoneVariant(key(submesh.shaderProperties ^ here.properties ^ phone.properties, defines))};
    }
    std::optional<SubmeshKeys> extraPassKeys(const PhoneScene& view, Entity entity, const MeshComponent& mesh, unsigned int index) {
        const Submesh& submesh = mesh.submeshes[index];
        if (!submesh.extraPass || submesh.extraPass->customShaderId == 0 ||
            !RenderSystem::hasExtraPass(submesh, view.scene->findComponent<TerrainComponent>(entity) != nullptr)) return std::nullopt;
        const SubmeshShaderVariant here = view.renderer->getLoadedSubmeshVariant(entity, mesh, index, view.here, true);
        const SubmeshShaderVariant phone = view.renderer->getLoadedSubmeshVariant(entity, mesh, index, view.phone, true);
        const ShaderKey loaded = ShaderPool::getShaderKey(ShaderType::MESH, submesh.extraPass->shaderProperties, submesh.extraPass->customShaderId);
        const uint16_t shader = here.litDefines == phone.litDefines
                                    ? submesh.extraPass->customShaderId
                                    : ShaderPool::registerCustomShader(RenderSystem::getSubmeshExtraPassReference(submesh, phone.litDefines));
        return SubmeshKeys{loaded, phoneVariant(ShaderPool::getShaderKey(ShaderType::MESH, loaded.properties ^ here.properties ^ phone.properties, shader))};
    }

    // The variants of a GameObject's components that are not a mesh, in an environment
    std::vector<ShaderKey> componentKeys(const PhoneScene& view, Entity entity, const MeshShaderEnvironment& environment) {
        std::vector<ShaderKey> keys;
        view.renderer->getShaderVariants(entity, keys, &environment);
        keys = withoutFallbacks(keys);
        keys.erase(std::remove_if(keys.begin(), keys.end(), [](const ShaderKey& key) {
            const ShaderType type = ShaderPool::getShaderTypeFromKey(key);
            return type == ShaderType::MESH || type == ShaderType::DEPTH || type == ShaderType::GBUFFER;
        }), keys.end());
        return keys;
    }

    void addMesh(TargetList& list, const PhoneScene& view, Entity entity, Entity owner, int only) {
        list.useLights(view.phone.directionalLightsOnly);
        const MeshComponent& mesh = view.scene->getComponent<MeshComponent>(entity);
        const bool loaded = meshSettled(mesh);
        // chunks are made for the tier that draws here
        if (mesh.voxelTier != 0 && view.tier.source != CostTier::Source::Simulated)
            list.unlisted("Voxel chunks are measured as this computer makes them, not at the phone's tier.");
        for (unsigned int s = 0; loaded && s < mesh.numSubmeshes; s++) {
            if (only >= 0 && s != static_cast<unsigned int>(only)) continue;
            const ShaderKey key = colorKeys(view, entity, mesh, s).phone;
            const std::string base = shaderBase(key);
            list.add(key, "color", owner, static_cast<int>(s), !base.empty() && ShaderReference::getBase(mesh.submeshes[s].material.shader) == base);
            if (const std::optional<SubmeshKeys> pass = extraPassKeys(view, entity, mesh, s)) list.add(pass->phone, "extra_pass", owner, static_cast<int>(s));
        }
        if (loaded) return;
        std::vector<ShaderKey> keys;
        view.renderer->getShaderVariants(entity, keys, &view.phone);
        for (const ShaderKey& key : withoutFallbacks(keys))
            if (ShaderPool::getShaderTypeFromKey(key) == ShaderType::MESH) list.add(key, "color", owner, mesh.numSubmeshes == 1 ? 0 : -1);
        if (only >= 0 && mesh.numSubmeshes > 1) list.unlisted("The mesh has not loaded yet: the list has the variants of all its submeshes.");
    }

    void addEntity(TargetList& list, const PhoneScene& view, Entity entity, Entity owner, int submesh) {
        Scene* scene = view.scene;
        if (scene->findComponent<MeshComponent>(entity)) addMesh(list, view, entity, owner, submesh);
        if (submesh >= 0) return;

        const UIDocumentComponent* document = scene->findComponent<UIDocumentComponent>(entity);
        for (const ShaderKey& key : componentKeys(view, entity, view.phone)) {
            const ShaderType type = ShaderPool::getShaderTypeFromKey(key);
            // which of these a document draws with is its CSS's: listing all would put filters it does not use on top
            if (document && (type == ShaderType::HTMLUI_GRADIENT || type == ShaderType::HTMLUI_POST)) {
                list.unlisted("The gradients and filters of HTML UI documents are not listed.");
                continue;
            }
            list.add(key, "color", owner);
        }
        std::set<ShaderKey> more;
        if (document && !document->filename.empty())
            ShaderVariantCollector::collectUiEffects({document->filename}, view.project->getProjectPath(), more);
        const MeshShaderEnvironment& environment = view.phone;
        if (const ParticleSystemComponent* particles = scene->findComponent<ParticleSystemComponent>(entity)) {
            const particles::ParticleEffectDocument* effectDocument = particles->enabled ? ParticleSubsystem::getDocument(*particles) : nullptr;
            const std::shared_ptr<particles::CompiledEffect> effect = effectDocument ? particles::ParticleCompiler::compile(*effectDocument) : nullptr;
            if (effect && effect->valid) {
                const RenderSystem::ParticleVariantSet set = RenderSystem::getParticleVariants(*effect, environment.fog, environment.fogSlices);
                const uint16_t id = set.reference.empty() ? 0 : ShaderPool::registerCustomShader(set.reference);
                if (set.quads) more.insert(ShaderPool::getShaderKey(ShaderType::PARTICLES, set.quadProperties, id));
                if (set.meshes) more.insert(ShaderPool::getShaderKey(ShaderType::PARTICLES, set.meshProperties, id));
                if (set.trails) more.insert(ShaderPool::getShaderKey(ShaderType::PARTICLES, set.trailProperties, id));
            }
        }
        if (const VisualEffectComponent* visual = scene->findComponent<VisualEffectComponent>(entity); visual && visual->enabled && !visual->effect.empty()) {
            if (const std::shared_ptr<vfx::VfxEffectAsset> effect = vfx::VfxEffectAsset::acquire(visual->effect.path)) {
                std::set<ShaderKey> effectKeys;
                vfx::collectShaderKeys(effect->document(), environment.postColor, effectKeys, effect->hasCurrentBake());
                ShaderVariantCollector::addVfxParticleKeys(effect->document(), {environment.postColor}, effectKeys);
                for (const ShaderKey& key : withoutFallbacks({effectKeys.begin(), effectKeys.end()})) more.insert(key);
                if (visual->renderMode == VisualEffectRenderMode::Auto && effect->hasCurrentBake() && view.tier.tier == DeviceTier::Low)
                    list.unlisted("A Low device plays the bake of the Visual Effects whose Render Mode is Auto: their live layers are in the list, and it does not draw them.");
            }
        }
        for (const ShaderKey& key : more) list.add(key, "color", owner);
        if (scene->findComponent<TitleArtRendererComponent>(entity)) list.unlisted("Title Art is not listed.");
        if (scene->findComponent<FluidSimulationComponent>(entity)) list.unlisted("Fluid Simulations are not listed.");
    }

    // The passes a scene runs over the whole screen, at the platform and tier this thread's scope is of
    std::set<ShaderKey> scenePasses(const PhoneScene& view, const MeshShaderEnvironment& environment) {
        std::set<ShaderKey> shipped;
        ShaderVariantCollector::collectScenePasses(view.scene, shipped);
        const uint32_t uber = view.renderer->resolvePostProcessingTiers().uberFeatures;
        const bool cortao = view.scene->getSSAOMethod() == SSAOMethod::CORTAO;
        const int samples = ssao::sampleCount(ssao::estimatorKey(QualityResolver::ssaoQuality(static_cast<int>(view.scene->getSSAOQuality())), false, false));
        std::set<ShaderKey> keys;
        for (const ShaderKey& key : shipped) {
            const ShaderType type = ShaderPool::getShaderTypeFromKey(key);
            // the chain (addPasses) knows which passes are on; a build ships what one device does not draw: a plain copy
            // in case it scales, the render scale's pass for a UI camera, CORTAO's lower qualities
            if (type == ShaderType::POSTPROCESS || (type == ShaderType::BLIT && (key.properties & ~static_cast<uint64_t>(UBER_SHARP_BILINEAR)) != uber)) continue;
            if (type == ShaderType::BLIT && key.properties == 0) continue;
            if (type == ShaderType::SSAO && cortao && key.properties != 0 && ssao::sampleCount(key.properties) != samples) continue;
            keys.insert(key);
        }
        for (ShaderType type : view.renderer->resolveAtmospherePasses()) keys.insert(ShaderPool::getShaderKey(type, 0));
        // the plain copy: of the colour the volumetric fog, or a shader of the scene, reads
        if (keys.count(ShaderPool::getShaderKey(ShaderType::VOLUMETRIC_FOG, 0)) || (view.renderer->getSceneInputDetails().reads & ShaderRequire_SceneColor))
            keys.insert(ShaderPool::getShaderKey(ShaderType::BLIT, 0));
        if (environment.contactShadows) keys.insert(ShaderPool::getShaderKey(ShaderType::LIGHTING_PASS, 0));
        return keys;
    }

    // A scene of a list, whose passes here are asked for too
    PhoneScene drawnHere(Project* project, Scene* scene) {
        PhoneScene view(project, scene);
        view.passesHere = scenePasses(view, view.here);
        return view;
    }

    // `work` at the settings of the build `settings` is of, the project's own without one
    void asBuild(Project* project, const Project* settings, const std::function<void()>& work) {
        if (settings) project->shaders().withSettingsOf(*settings, work);
        else work();
    }

    // The full-screen passes only one of the two draws
    struct PassChanges {
        std::set<ShaderKey> editorOnly;
        std::set<ShaderKey> phoneOnly;
    };

    void addPasses(TargetList& list, const PhoneScene& view, ShaderTargets& targets, PassChanges* changes = nullptr) {
        std::set<ShaderKey> phone;
        {
            const QualityTargetScope scope = view.onPhone();
            phone = scenePasses(view, view.phone);
            if (!targets.tier) {
                targets.tier = view.tier;
                // a Fixed Resolution, the scene's or the project's, draws at its own size and takes no scale
                unsigned int width = 0, height = 0;
                TextureFilter filter = TextureFilter::NEAREST;
                if (!view.scene->resolveFixedResolution(width, height, filter))
                    targets.renderScale = view.renderer->resolvePostProcessingTiers().renderScale;
            }
        }
        for (const ShaderKey& key : phone) list.add(key, ShaderPool::getShaderTypeName(ShaderPool::getShaderTypeFromKey(key), true));
        for (const ShaderKey& key : view.passesHere) {
            if (phone.count(key)) continue;
            if (changes) changes->editorOnly.insert(key);
            const std::string name = ShaderPool::getShaderTypeName(ShaderPool::getShaderTypeFromKey(key), true);
            const bool other = std::any_of(phone.begin(), phone.end(), [&key](const ShaderKey& drawn) { return drawn.type == key.type; });
            if (!other && std::find(targets.skippedPasses.begin(), targets.skippedPasses.end(), name) == targets.skippedPasses.end()) targets.skippedPasses.push_back(name);
        }
        for (const ShaderKey& key : phone)
            if (changes && !view.passesHere.count(key)) changes->phoneOnly.insert(key);
        for (const PostProcessPass& pass : view.scene->getPostProcessPasses())
            if (pass.enabled) list.add(ShaderPool::getShaderKey(ShaderType::POSTPROCESS, 0, ShaderPool::registerCustomShader(pass.shader)), "post_process");
    }

    // foliage and spline chunks are made at run time and drawn for the GameObject that has them
    std::vector<Entity> generatedEntities(Scene* scene, Entity entity) {
        std::vector<Entity> generated;
        if (scene->findComponent<TerrainComponent>(entity)) generated = scene->getSystem<MeshSystem>()->getFoliageEntities(entity);
        if (scene->findComponent<SplineComponent>(entity)) {
            if (const std::shared_ptr<SplineSystem> splines = scene->findSystem<SplineSystem>()) {
                const std::vector<Entity> chunks = splines->getGeneratedEntities(entity);
                generated.insert(generated.end(), chunks.begin(), chunks.end());
            }
        }
        return generated;
    }

    void addWithGenerated(TargetList& list, const PhoneScene& view, Entity entity, int submesh) {
        addEntity(list, view, entity, entity, submesh);
        if (submesh >= 0) return;
        for (Entity generated : generatedEntities(view.scene, entity)) addEntity(list, view, generated, entity, -1);
    }

    std::vector<DrawnShader> openScenesShaders(Project* project, const CostDevice& device) {
        std::vector<DrawnShader> shaders;
        for (SceneProject* open : project->getScenesAndPrefabStages()) {
            if (!open->scene) continue;
            const ShaderTargets drawn = sceneShaders(project, open, device);
            shaders.insert(shaders.end(), drawn.shaders.begin(), drawn.shaders.end());
        }
        return shaders;
    }

    std::string libraryNames() {
        std::string names;
        for (const std::string& name : ShaderManifests::getLibraryShaderNames()) names += (names.empty() ? "library:" : ", library:") + name;
        return names;
    }

}

const char* sourceName(ShaderSource source) {
    switch (source) {
        case ShaderSource::Engine: return "engine";
        case ShaderSource::Library: return "library";
        case ShaderSource::Project: return "project";
    }
    return "";
}

ShaderKey phoneVariant(ShaderKey key) {
    if (ShaderPool::getShaderTypeFromKey(key) != ShaderType::MESH) return key;
    key.properties &= ~ShaderPool::getEditorViewMask();
    if (!ShadowTiers::cooksHighFilters(static_cast<int>(ShaderBackend::GLES3))) key.properties &= ~ShaderPool::getShadowsHQProperty();
    return key;
}

std::string shaderBase(ShaderKey key) {
    const uint16_t id = ShaderPool::getCustomIdFromKey(key);
    const std::string name = id ? ShaderPool::getCustomShaderName(id) : std::string();
    return ShaderReference::isBuiltin(name) ? std::string() : ShaderReference::getBase(name);
}

ShaderSource sourceOf(ShaderKey key) {
    const std::string base = shaderBase(key);
    if (base.empty()) return ShaderSource::Engine;
    return ShaderReference::isLibrary(base) || ShaderPool::isLibraryCustomShader(ShaderPool::getCustomIdFromKey(key)) ? ShaderSource::Library
                                                                                                                      : ShaderSource::Project;
}

std::string shaderName(ShaderKey key) {
    const std::string base = shaderBase(key);
    if (!base.empty()) return base;
    const std::string text = ShaderPool::getShaderStr(ShaderPool::getShaderTypeFromKey(key), ShaderPool::getPropertiesFromKey(key), ShaderPool::getCustomIdFromKey(key));
    std::string spec;
    return ShaderPool::getShaderCliSpec(text, spec) ? spec : text;
}

std::string shaderFile(Project* project, ShaderKey key) {
    if (sourceOf(key) != ShaderSource::Project) return "";
    const std::string base = shaderBase(key);
    // a UI effect is its .frag alone
    return ShaderPool::getShaderTypeFromKey(key) == ShaderType::UI_EFFECT ? base : project->shaders().resolveCustomShaderFiles(base).frag;
}

std::string usersText(Project* project, uint32_t sceneId, const DrawnShader& drawn) {
    if (drawn.entities.empty()) {
        std::string pass = drawn.pass;
        std::replace(pass.begin(), pass.end(), '_', ' ');
        return drawn.pass == "color" ? "no open scene" : "the " + pass + " pass";
    }
    const SceneProject* scene = project->getScene(drawn.sceneId != 0 ? drawn.sceneId : sceneId);
    std::string text = scene && scene->scene && scene->scene->isEntityCreated(drawn.entities.front()) ? scene->scene->getEntityName(drawn.entities.front()) : "a deleted GameObject";
    if (drawn.entities.size() > 1) text += " and " + std::to_string(drawn.entities.size() - 1) + " more";
    if (scene && drawn.sceneId != 0) text += " (" + scene->name + ")";
    return text;
}

bool sceneLoaded(Scene* scene) {
    const std::shared_ptr<RenderSystem> renderer = scene->getSystem<RenderSystem>();
    return !renderer || renderer->isAllLoaded();
}

unsigned int submeshCount(Scene* scene, Entity entity) {
    const MeshComponent* mesh = scene->findComponent<MeshComponent>(entity);
    return mesh ? mesh->numSubmeshes : 0;
}

std::optional<ShaderKey> submeshShader(Project* project, Scene* scene, Entity entity, unsigned int index, const CostDevice& device) {
    const MeshComponent* mesh = scene->findComponent<MeshComponent>(entity);
    if (!mesh || !meshSettled(*mesh) || index >= mesh->numSubmeshes) return std::nullopt;
    return colorKeys(PhoneScene(project, scene, costTier(project, device)), entity, *mesh, index).phone;
}

std::optional<ShaderKey> componentShader(Project* project, Scene* scene, Entity entity, ShaderType type, const CostDevice& device) {
    const PhoneScene view(project, scene, costTier(project, device));
    for (const ShaderKey& key : componentKeys(view, entity, view.phone))
        if (ShaderPool::getShaderTypeFromKey(key) == type) return phoneVariant(key);
    return std::nullopt;
}

ShaderTargets entityShaders(Project* project, SceneProject* sceneProject, Entity entity, int submesh, const CostDevice& device) {
    ShaderTargets targets;
    TargetList list(targets);
    const PhoneScene view(project, sceneProject->scene, costTier(project, device));
    targets.tier = view.tier;
    addWithGenerated(list, view, entity, submesh);
    if (!targets.shaders.empty() || submesh >= 0) return targets;
    // a model's root, an empty parent: what is below it
    const std::unordered_map<Entity, std::vector<Entity>> branch = ProjectUtils::getBranchChildren(view.scene, entity);
    for (Entity candidate : sceneProject->entities)
        if (candidate != entity && branch.count(candidate)) addWithGenerated(list, view, candidate, -1);
    return targets;
}

ShaderTargets sceneShaders(Project* project, SceneProject* sceneProject, const CostDevice& device, const Project* settings) {
    ShaderTargets targets;
    PhoneScene view = drawnHere(project, sceneProject->scene);
    asBuild(project, settings, [&]() {
        TargetList list(targets);
        view.ask(costTier(project, device));
        for (Entity entity : sceneProject->entities) addWithGenerated(list, view, entity, -1);
        addPasses(list, view, targets);
    });
    return targets;
}

namespace {

// `views`: of `scenes`, in their order
ShaderTargets listFrame(Project* project, const std::vector<SceneProject*>& scenes, std::vector<PhoneScene>& views, const std::vector<FrameShader>& drawn,
                        double framePixels, const CostDevice& device) {
    ShaderTargets targets;
    TargetList list(targets);
    const CostTier tier = costTier(project, device);
    // what the editor draws an object with, by the variant the phone draws it with
    std::map<ShaderKey, ShaderKey> phoneKeys;
    PassChanges passes;
    std::map<std::pair<const Scene*, Entity>, Entity> owners;
    for (size_t i = 0; i < scenes.size(); i++) {
        SceneProject* open = scenes[i];
        Scene* scene = open->scene;
        PhoneScene& view = views[i];
        view.ask(tier);
        list.useScene(open == scenes.front() ? 0 : open->id);
        for (Entity entity : open->entities) {
            addWithGenerated(list, view, entity, -1);
            std::vector<Entity> drawers = generatedEntities(scene, entity);
            drawers.push_back(entity);
            for (Entity drawer : drawers) {
                owners[{scene, drawer}] = entity;
                const MeshComponent* mesh = scene->findComponent<MeshComponent>(drawer);
                for (unsigned int s = 0; mesh && meshSettled(*mesh) && s < mesh->numSubmeshes; s++) {
                    const SubmeshKeys color = colorKeys(view, drawer, *mesh, s);
                    phoneKeys[withoutDrawBits(color.here)] = withoutDrawBits(color.phone);
                    if (const std::optional<SubmeshKeys> pass = extraPassKeys(view, drawer, *mesh, s)) phoneKeys[withoutDrawBits(pass->here)] = withoutDrawBits(pass->phone);
                }
                const std::vector<ShaderKey> here = componentKeys(view, drawer, view.here), phone = componentKeys(view, drawer, view.phone);
                for (size_t i = 0; here.size() == phone.size() && i < here.size(); i++) phoneKeys[here[i]] = phone[i];
            }
        }
        addPasses(list, view, targets, &passes);
    }

    std::set<ShaderKey> met;
    const auto cover = [&met](DrawnShader& row, const FrameShader& shader) {
        // drawn as several variants (instanced and not): all of them are the row's
        if (met.insert(row.key).second) {
            row.fragments = shader.fragments;
            row.uncounted = shader.uncounted;
            return;
        }
        if (row.fragments && shader.fragments) *row.fragments += *shader.fragments;
        else row.fragments.reset();
        if (row.uncounted.empty()) row.uncounted = shader.uncounted;
    };
    std::vector<std::pair<const FrameShader*, ShaderKey>> unmatched;
    for (const FrameShader& shader : drawn) {
        ShaderKey key = withoutDrawBits(shader.key);
        if (const auto phone = phoneKeys.find(key); phone != phoneKeys.end()) key = phone->second;
        if (DrawnShader* row = list.find(key)) cover(*row, shader);
        else if (shader.fullScreen && passes.editorOnly.count(key)) {
            // the phone's own variant of the pass, or a pass its tier does not have (skippedPasses)
            // (a plain copy is no variant of the post-processing's pass)
            const auto instead = std::find_if(passes.phoneOnly.begin(), passes.phoneOnly.end(), [&key](const ShaderKey& phone) {
                return phone.type == key.type && (ShaderPool::getShaderTypeFromKey(key) != ShaderType::BLIT || (phone.properties != 0 && key.properties != 0));
            });
            if (instead != passes.phoneOnly.end()) cover(*list.find(*instead), shader);
        } else unmatched.push_back({&shader, key});
    }
    for (const auto& [shader, key] : unmatched) {
        const auto owner = owners.find({shader->scene, shader->entity});
        const Entity entity = owner != owners.end() ? owner->second : NULL_ENTITY;
        uint32_t sceneId = 0;
        for (SceneProject* open : scenes)
            if (open != scenes.front() && open->scene == shader->scene) sceneId = open->id;
        // a variant the list derives with other bits (a particle's): the GameObject's own row of that shader
        const auto row = std::find_if(targets.shaders.begin(), targets.shaders.end(), [&](const DrawnShader& listed) {
            return entity != NULL_ENTITY && listed.key.type == key.type && shaderBase(listed.key) == shaderBase(key) && listed.sceneId == sceneId &&
                   !met.count(listed.key) && std::find(listed.entities.begin(), listed.entities.end(), entity) != listed.entities.end();
        });
        if (row != targets.shaders.end()) {
            cover(*row, *shader);
            continue;
        }
        list.useScene(sceneId);
        list.useLights(false);
        list.add(key, shader->fullScreen ? ShaderPool::getShaderTypeName(ShaderPool::getShaderTypeFromKey(key), true) : "color", entity);
        cover(*list.find(key), *shader);
    }
    for (DrawnShader& row : targets.shaders) {
        if (met.count(row.key)) continue;
        if (passes.phoneOnly.count(row.key)) row.uncounted = "only the phone draws this pass, this computer's frame does not have it";
        else row.fragments = 0.0;
    }
    targets.framePixels = framePixels;
    return targets;
}

}

ShaderTargets frameShaders(Project* project, const std::vector<SceneProject*>& scenes, const std::vector<FrameShader>& drawn, double framePixels,
                           const CostDevice& device, const Project* settings) {
    std::vector<PhoneScene> views;
    for (const SceneProject* open : scenes) views.push_back(drawnHere(project, open->scene));
    ShaderTargets targets;
    asBuild(project, settings, [&]() { targets = listFrame(project, scenes, views, drawn, framePixels, device); });
    return targets;
}

void countedWhileLoading(ShaderTargets& targets) {
    for (DrawnShader& shader : targets.shaders) {
        if (!shader.fragments || *shader.fragments > 0.0) continue;
        shader.fragments.reset();
        shader.uncounted = "the scene was still loading";
    }
    targets.unlisted.push_back("The scene was still loading: shaders can be missing and the shares can change.");
}

ShaderTargets projectShaders(Project* project, const CostDevice& device) {
    ShaderTargets targets;
    TargetList list(targets);
    const CostTier tier = costTier(project, device);
    for (SceneProject* open : project->getScenesAndPrefabStages()) {
        if (!open->scene) continue;
        list.useScene(open->id);
        const PhoneScene view(project, open->scene, tier);
        for (Entity entity : open->entities) addWithGenerated(list, view, entity, -1);
        addPasses(list, view, targets);
    }
    list.useScene(0);
    list.useLights(false);
    const std::string assets = FileUtils::pathToUtf8(project->settings().getAssetsDir().lexically_normal()) + "/";
    for (ProjectChecks::ShaderUse& use : ProjectChecks::shaderForksInProject(project)) {
        // by the name a material would give it: a fork nobody uses is named by its path in the project
        if (use.base.rfind(assets, 0) == 0) {
            const std::string name = use.base.substr(assets.size());
            if (project->shaders().resolveCustomShaderFiles(name).frag == project->shaders().resolveCustomShaderFiles(use.base).frag) use.base = name;
        }
        const bool drawn = std::any_of(targets.shaders.begin(), targets.shaders.end(), [&use](const DrawnShader& shader) {
            return shaderBase(shader.key) == ShaderReference::getBase(use.base);
        });
        if (drawn || use.shaderType == static_cast<int>(ShaderType::DEPTH)) continue;
        const ShaderKey key = ProjectChecks::prepareShaderCheck(project, use);
        list.add(key, ShaderPool::getShaderTypeFromKey(key) == ShaderType::POSTPROCESS ? "post_process" : "color");
    }
    return targets;
}

ShaderTargets namedShaders(Project* project, const std::string& shader, std::string& error, const CostDevice& device) {
    ShaderTargets targets;
    if (ProjectChecks::isUiEffectFile(project->getProjectPath() / FileUtils::pathFromUtf8(shader))) {
        for (ProjectChecks::ShaderUse& use : ProjectChecks::uiEffectUses(project, shader))
            targets.shaders.push_back({ProjectChecks::prepareShaderCheck(project, use), use.properties ? "filter" : "paint", {}, -1});
        return targets;
    }

    const bool library = ShaderReference::isLibrary(shader);
    std::string base = shader;
    ProjectChecks::ShaderUse use;
    if (library) {
        std::string vert, frag;
        if (!ShaderVariantCompiler::getLibraryShaderPaths(shader, ShaderType::MESH, vert, frag, &error)) {
            error += ". The library shaders: " + libraryNames() + ".";
            return targets;
        }
        use.base = ShaderReference::getColorVariantReference(ShaderReference::getBase(shader), ShaderReference::getFeatures(shader), MaterialBlendMode::AUTO);
        if (const std::shared_ptr<const ShaderManifest> manifest = ShaderManifests::get(ShaderReference::getBase(shader)))
            use.shaderType = static_cast<int>(manifest->type);
    } else {
        for (const char* extension : {".vert", ".frag"})   // a pair with two names is "a.vert|b.frag"
            if (base.find('|') == std::string::npos && base.size() > 5 && base.compare(base.size() - 5, 5, extension) == 0) base.resize(base.size() - 5);
        const Util::CustomShaderPaths paths = project->shaders().resolveCustomShaderFiles(base);
        std::error_code ec;
        if (!std::filesystem::exists(project->getProjectPath() / FileUtils::pathFromUtf8(paths.vert), ec) ||
            !std::filesystem::exists(project->getProjectPath() / FileUtils::pathFromUtf8(paths.frag), ec)) {
            ShaderKey key;
            std::string why;
            if (ShaderPool::parseShaderSpec(shader, key, &why)) {
                targets.shaders.push_back({phoneVariant(key), "color", {}, -1});
                return targets;
            }
            // the built-in Lit as a scene's list names it: its lobes are not in a spec
            for (const DrawnShader& drawn : openScenesShaders(project, device)) {
                if (ShaderPool::getShaderStr(ShaderPool::getShaderTypeFromKey(drawn.key), drawn.key.properties, drawn.key.customId) != shader) continue;
                targets.tier = costTier(project, device);
                targets.shaders.push_back({drawn.key, drawn.pass, {}, -1});
                return targets;
            }
            error = "\"" + shader + "\" is not a shader: no " + paths.vert + " and " + paths.frag +
                    " in the project, and not a built-in one (" + why + "). Give a fork's path, library:<name> (list_shaders) or an entity.";
            return targets;
        }
        for (const ProjectChecks::ShaderUse& known : ProjectChecks::shaderForksUsingFiles(project, {paths.vert}))
            if (ShaderReference::getBase(known.base) == base) use = known;
        if (use.base.empty()) use.base = base;
    }

    // as the open scenes draw it: a fork has a variant for each kind of mesh and light
    if (!library || ShaderReference::getFeatures(shader).empty()) {
        TargetList list(targets);
        for (const DrawnShader& drawn : openScenesShaders(project, device)) {
            if (shaderBase(drawn.key) != ShaderReference::getBase(base)) continue;
            list.useLights(drawn.directionalLights);
            list.add(drawn.key, drawn.pass);
        }
        if (!targets.shaders.empty()) {
            targets.tier = costTier(project, device);
            return targets;
        }
    }
    const ShaderKey key = ProjectChecks::prepareShaderCheck(project, use);
    targets.shaders.push_back({phoneVariant(key), ShaderPool::getShaderTypeFromKey(key) == ShaderType::POSTPROCESS ? "post_process" : "color", {}, -1});
    return targets;
}

std::vector<int> submeshesUsing(Scene* scene, Entity entity, const std::string& shader) {
    std::vector<int> found;
    const MeshComponent* mesh = scene->findComponent<MeshComponent>(entity);
    for (unsigned int s = 0; mesh && s < mesh->numSubmeshes; s++)
        if (ShaderReference::getBase(mesh->submeshes[s].material.shader) == shader) found.push_back(static_cast<int>(s));
    return found;
}

void updateForDrawing(Scene* scene) {
    scene->getSystem<MeshSystem>()->update(0);
    scene->getSystem<UISystem>()->update(0);
    scene->getSystem<UIDocumentSystem>()->update(0);
    scene->getSystem<RenderSystem>()->update(0);
}

void releaseView(Scene* scene, uint32_t viewId) {
    scene->getSystem<RenderSystem>()->releaseView(viewId);
}

}
