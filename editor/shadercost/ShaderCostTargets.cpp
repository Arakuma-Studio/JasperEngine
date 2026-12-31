// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderCostTargets.h"

#include "Project.h"
#include "component/FluidSimulationComponent.h"
#include "component/FogComponent.h"
#include "component/MeshComponent.h"
#include "component/ParticleSystemComponent.h"
#include "component/SplineComponent.h"
#include "component/TerrainComponent.h"
#include "component/TitleArtRendererComponent.h"
#include "component/UIDocumentComponent.h"
#include "component/VisualEffectComponent.h"
#include "component/VolumetricCloudsComponent.h"
#include "particles/ParticleCompiler.h"
#include "pool/ShaderPool.h"
#include "project/ProjectSettings.h"
#include "project/ProjectShaders.h"
#include "render/shadow/ShadowTiers.h"
#include "shader/ShaderManifest.h"
#include "shader/ShaderVariantCollector.h"
#include "shader/ShaderVariantCompiler.h"
#include "subsystem/AtmosphereRenderer.h"
#include "subsystem/MeshSystem.h"
#include "subsystem/ParticleSubsystem.h"
#include "subsystem/RenderSystem.h"
#include "subsystem/SplineSystem.h"
#include "subsystem/UIDocumentSystem.h"
#include "subsystem/UISystem.h"
#include "texture/MaterialPbr.h"
#include "util/FileUtils.h"
#include "util/ProjectChecks.h"
#include "util/ProjectUtils.h"
#include "util/Util.h"
#include "vfx/VfxInstance.h"
#include "vfx/VfxRender.h"

#include <algorithm>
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
            }
            DrawnShader& row = targets.shaders[it->second];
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

    void addMesh(TargetList& list, Project* project, Scene* scene, Entity entity, Entity owner, int only) {
        const MeshComponent& mesh = scene->getComponent<MeshComponent>(entity);
        const bool terrain = scene->findComponent<TerrainComponent>(entity) != nullptr;
        bool loaded = true;
        for (unsigned int s = 0; s < mesh.numSubmeshes; s++) {
            if (only >= 0 && s != static_cast<unsigned int>(only)) continue;
            const std::optional<ShaderKey> key = submeshShader(project, scene, mesh, s);
            loaded = loaded && key;
            if (!key) continue;
            const Submesh& submesh = mesh.submeshes[s];
            const std::string base = shaderBase(*key);
            list.add(*key, "color", owner, static_cast<int>(s), !base.empty() && ShaderReference::getBase(submesh.material.shader) == base);
            if (submesh.extraPass && submesh.extraPass->customShaderId != 0 && RenderSystem::hasExtraPass(submesh, terrain))
                list.add(ShaderPool::getShaderKey(ShaderType::MESH, submesh.extraPass->shaderProperties, submesh.extraPass->customShaderId),
                         "extra_pass", owner, static_cast<int>(s));
        }
        if (loaded) return;
        std::vector<ShaderKey> keys;
        scene->getSystem<RenderSystem>()->getShaderVariants(entity, keys);
        for (const ShaderKey& key : withoutFallbacks(keys))
            if (ShaderPool::getShaderTypeFromKey(key) == ShaderType::MESH) list.add(key, "color", owner, mesh.numSubmeshes == 1 ? 0 : -1);
        if (only >= 0 && mesh.numSubmeshes > 1) list.unlisted("The mesh has not loaded yet: the list has the variants of all its submeshes.");
    }

    void addEntity(TargetList& list, Project* project, Scene* scene, Entity entity, Entity owner, int submesh) {
        if (scene->findComponent<MeshComponent>(entity)) addMesh(list, project, scene, entity, owner, submesh);
        if (submesh >= 0) return;

        const UIDocumentComponent* document = scene->findComponent<UIDocumentComponent>(entity);
        std::vector<ShaderKey> keys;
        const std::shared_ptr<RenderSystem> renderer = scene->getSystem<RenderSystem>();
        renderer->getShaderVariants(entity, keys);
        for (const ShaderKey& key : withoutFallbacks(keys)) {
            const ShaderType type = ShaderPool::getShaderTypeFromKey(key);
            if (type == ShaderType::MESH || type == ShaderType::DEPTH || type == ShaderType::GBUFFER) continue;
            // which of these a document draws with is its CSS's: listing all would put filters it does not use on top
            if (document && (type == ShaderType::HTMLUI_GRADIENT || type == ShaderType::HTMLUI_POST)) {
                list.unlisted("The gradients and filters of HTML UI documents are not listed.");
                continue;
            }
            list.add(key, "color", owner);
        }
        std::set<ShaderKey> more;
        if (document && !document->filename.empty())
            ShaderVariantCollector::collectUiEffects({document->filename}, project->getProjectPath(), more);
        const MeshShaderEnvironment environment = renderer->getMeshShaderEnvironment();
        if (const ParticleSystemComponent* particles = scene->findComponent<ParticleSystemComponent>(entity)) {
            const particles::ParticleEffectDocument* effectDocument = particles->enabled ? ParticleSubsystem::getDocument(*particles) : nullptr;
            const std::shared_ptr<particles::CompiledEffect> effect = effectDocument ? particles::ParticleCompiler::compile(*effectDocument) : nullptr;
            if (effect && effect->valid) {
                const RenderSystem::ParticleVariantSet set = RenderSystem::getParticleVariants(*effect, environment.fog, false);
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
            }
        }
        for (const ShaderKey& key : more) list.add(key, "color", owner);
        if (scene->findComponent<TitleArtRendererComponent>(entity)) list.unlisted("Title Art is not listed.");
        if (scene->findComponent<FluidSimulationComponent>(entity)) list.unlisted("Fluid Simulations are not listed.");
    }

    // The passes a scene runs over the whole screen, at the current device tier
    void addPasses(TargetList& list, Scene* scene) {
        std::set<ShaderKey> keys;
        ShaderVariantContent nothing;   // no GameObject: only what the scene's settings draw
        nothing.registry = scene;
        ShaderVariantCollector::collectScene(scene, nothing, {}, keys);
        if (const FogComponent* fog = scene->findComponentFromIndex<FogComponent>(0)) {
            const bool height = fog->type == FogType::HEIGHT;
            for (ShaderType type : AtmosphereRenderer::passShaderTypes(height, height && fog->volumetric, false)) keys.insert(ShaderPool::getShaderKey(type, 0));
        }
        if (scene->getComponentArray<VolumetricCloudsComponent>()->size() > 0) {
            for (ShaderType type : AtmosphereRenderer::passShaderTypes(false, false, true)) keys.insert(ShaderPool::getShaderKey(type, 0));
        }
        for (const ShaderKey& key : keys) {
            const ShaderType type = ShaderPool::getShaderTypeFromKey(key);
            // the chain below knows which passes are on; a plain copy is what a build ships in case it scales
            if (type == ShaderType::POSTPROCESS || (type == ShaderType::BLIT && key.properties == 0)) continue;
            list.add(key, ShaderPool::getShaderTypeName(type, true));
        }
        for (const PostProcessPass& pass : scene->getPostProcessPasses())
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

    void addWithGenerated(TargetList& list, Project* project, Scene* scene, Entity entity, int submesh) {
        addEntity(list, project, scene, entity, entity, submesh);
        if (submesh >= 0) return;
        for (Entity generated : generatedEntities(scene, entity)) addEntity(list, project, scene, generated, entity, -1);
    }

    std::vector<DrawnShader> openScenesShaders(Project* project) {
        std::vector<DrawnShader> shaders;
        for (SceneProject* open : project->getScenesAndPrefabStages()) {
            if (!open->scene) continue;
            const ShaderTargets drawn = sceneShaders(project, open);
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
    key.properties &= ~(ShaderPool::getVertexColorViewMask() | ShaderPool::getMaterialChannelViewMask());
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

std::optional<ShaderKey> submeshShader(Project* project, Scene* scene, const MeshComponent& mesh, unsigned int index) {
    if (!mesh.loaded || mesh.needReload || mesh.needVariantReload || index >= mesh.numSubmeshes) return std::nullopt;
    const Submesh& submesh = mesh.submeshes[index];
    uint64_t lobes = submesh.litDefineBits;
    if (lobes != 0) {
        const PbrVariant here = RenderSystem::getLoadedPbrVariant(submesh, MaterialPbr::getRuntimeTier());
        const PbrVariant phone = RenderSystem::getLoadedPbrVariant(submesh, MaterialPbr::resolveTier(true, project->settings().getMobilePbrTier()));
        lobes = (lobes & ~MaterialPbr::getDefineBits(here.defines)) | MaterialPbr::getDefineBits(phone.defines);
    }
    const std::string reference = RenderSystem::getSubmeshShaderReference(mesh, submesh, scene->getDefaultCustomShader(ShaderType::MESH),
                                                                          MaterialPbr::getDefinesFromBits(lobes));
    return phoneVariant(ShaderPool::getShaderKey(ShaderType::MESH, submesh.shaderProperties, ShaderPool::registerCustomShader(reference)));
}

std::optional<ShaderKey> componentShader(Scene* scene, Entity entity, ShaderType type) {
    std::vector<ShaderKey> keys;
    scene->getSystem<RenderSystem>()->getShaderVariants(entity, keys);
    for (const ShaderKey& key : withoutFallbacks(keys))
        if (ShaderPool::getShaderTypeFromKey(key) == type) return phoneVariant(key);
    return std::nullopt;
}

ShaderTargets entityShaders(Project* project, SceneProject* sceneProject, Entity entity, int submesh) {
    ShaderTargets targets;
    TargetList list(targets);
    Scene* scene = sceneProject->scene;
    addWithGenerated(list, project, scene, entity, submesh);
    if (!targets.shaders.empty() || submesh >= 0) return targets;
    // a model's root, an empty parent: what is below it
    const std::unordered_map<Entity, std::vector<Entity>> branch = ProjectUtils::getBranchChildren(scene, entity);
    for (Entity candidate : sceneProject->entities)
        if (candidate != entity && branch.count(candidate)) addWithGenerated(list, project, scene, candidate, -1);
    return targets;
}

ShaderTargets sceneShaders(Project* project, SceneProject* sceneProject) {
    ShaderTargets targets;
    TargetList list(targets);
    for (Entity entity : sceneProject->entities) addWithGenerated(list, project, sceneProject->scene, entity, -1);
    addPasses(list, sceneProject->scene);
    return targets;
}

ShaderTargets frameShaders(Project* project, const std::vector<SceneProject*>& scenes, const std::vector<FrameShader>& drawn, double framePixels) {
    ShaderTargets targets;
    TargetList list(targets);
    // what the editor draws a mesh with, by the variant a phone draws it with: its built-in Lit has the desktop's lobes
    std::map<ShaderKey, ShaderKey> phoneKeys;
    std::map<std::pair<const Scene*, Entity>, Entity> owners;
    for (SceneProject* open : scenes) {
        Scene* scene = open->scene;
        list.useScene(open == scenes.front() ? 0 : open->id);
        for (Entity entity : open->entities) {
            addWithGenerated(list, project, scene, entity, -1);
            std::vector<Entity> drawers = generatedEntities(scene, entity);
            drawers.push_back(entity);
            for (Entity drawer : drawers) {
                owners[{scene, drawer}] = entity;
                const MeshComponent* mesh = scene->findComponent<MeshComponent>(drawer);
                for (unsigned int s = 0; mesh && s < mesh->numSubmeshes; s++) {
                    const std::optional<ShaderKey> phone = submeshShader(project, scene, *mesh, s);
                    if (!phone) continue;
                    const std::string here = RenderSystem::getSubmeshShaderReference(*mesh, mesh->submeshes[s], scene->getDefaultCustomShader(ShaderType::MESH));
                    phoneKeys[withoutDrawBits(ShaderPool::getShaderKey(ShaderType::MESH, mesh->submeshes[s].shaderProperties, ShaderPool::registerCustomShader(here)))] =
                        withoutDrawBits(*phone);
                }
            }
        }
        addPasses(list, scene);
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
        else unmatched.push_back({&shader, key});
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
        list.add(key, shader->fullScreen ? ShaderPool::getShaderTypeName(ShaderPool::getShaderTypeFromKey(key), true) : "color", entity);
        cover(*list.find(key), *shader);
    }
    for (DrawnShader& row : targets.shaders)
        if (!met.count(row.key)) row.fragments = 0.0;
    targets.framePixels = framePixels;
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

ShaderTargets projectShaders(Project* project) {
    ShaderTargets targets;
    TargetList list(targets);
    for (SceneProject* open : project->getScenesAndPrefabStages()) {
        if (!open->scene) continue;
        list.useScene(open->id);
        for (Entity entity : open->entities) addWithGenerated(list, project, open->scene, entity, -1);
        addPasses(list, open->scene);
    }
    list.useScene(0);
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

ShaderTargets namedShaders(Project* project, const std::string& shader, std::string& error) {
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
            for (const DrawnShader& drawn : openScenesShaders(project)) {
                if (ShaderPool::getShaderStr(ShaderPool::getShaderTypeFromKey(drawn.key), drawn.key.properties, drawn.key.customId) != shader) continue;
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
        for (const DrawnShader& drawn : openScenesShaders(project))
            if (shaderBase(drawn.key) == ShaderReference::getBase(base)) list.add(drawn.key, drawn.pass);
        if (!targets.shaders.empty()) return targets;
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
