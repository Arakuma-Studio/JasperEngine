// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderCostFork.h"

#include "Catalog.h"
#include "Project.h"
#include "Scene.h"
#include "command/type/ForkShaderCmd.h"
#include "command/type/MultiPropertyCmd.h"
#include "command/type/ScenePropertyCmd.h"
#include "pool/ShaderPool.h"
#include "shader/ShaderManifest.h"
#include "util/ProjectChecks.h"

#include <optional>

namespace jasperengine::editor::shadercost {

namespace {

    // the component of an entity whose Custom Shader is of a type
    std::optional<ComponentType> shaderComponent(Scene* scene, Entity entity, ShaderType type) {
        for (ComponentType candidate : {ComponentType::MeshComponent, ComponentType::UIComponent, ComponentType::PointsComponent,
                                        ComponentType::LineRendererComponent, ComponentType::TrailRendererComponent, ComponentType::SkyboxComponent}) {
            ShaderType taken;
            if (ProjectChecks::shaderTypeForComponent(candidate, taken) && taken == type &&
                Catalog::getPropertyRef<std::string>(scene, entity, candidate, "customShader"))
                return candidate;
        }
        return std::nullopt;
    }

    const std::string* fileOf(const ShaderVersion& version, const std::string& path) {
        const auto it = version.files.find(path);
        return it != version.files.end() ? &it->second : nullptr;
    }

    // Lit by pixel or vertex lights of the object's own list: what RenderSystem gives the shorter variant to
    bool litByList(ShaderKey key) {
        const uint64_t lights = shaderPropertyBit(3) | shaderPropertyBit(28);   // 'Puc', 'Vtl'
        return ShaderPool::getShaderTypeFromKey(key) == ShaderType::MESH && (key.properties & lights) != 0 &&
               !(key.properties & ShaderPool::getLightingProperty(ShaderPool::LightingFeature::TILED_LIGHTS));
    }

    // A shader with manifest lines never takes it
    bool hasManifest(const ShaderVersion& version) {
        for (const std::string* path : {&version.fragFile, &version.vertFile})
            if (const std::string* source = fileOf(version, *path); source && ShaderManifest::hasManifestLines(*source)) return true;
        return false;
    }

}

ForkTarget forkTarget(SceneProject* scene, const DrawnShader& drawn) {
    ForkTarget target;
    const ShaderSource source = sourceOf(drawn.key);
    if (source == ShaderSource::Project) return target;
    target.type = ShaderPool::getShaderTypeFromKey(drawn.key);
    if (source == ShaderSource::Library) target.library = shaderBase(drawn.key);
    if (target.type == ShaderType::POSTPROCESS) {
        target.kind = ForkTarget::Kind::PostProcess;
        if (scene) {
            const std::vector<PostProcessPass>& passes = scene->scene->getPostProcessPasses();
            for (size_t i = 0; i < passes.size() && target.pass < 0; i++)
                if (ShaderReference::getBase(passes[i].shader) == target.library) target.pass = static_cast<int>(i);
        }
        return target;
    }
    const bool forkable = target.type == ShaderType::MESH || target.type == ShaderType::UI || target.type == ShaderType::POINTS ||
                          target.type == ShaderType::LINES || target.type == ShaderType::SKYBOX;
    if (!forkable || drawn.pass != "color") return target;
    target.kind = ForkTarget::Kind::Component;
    if (!scene || drawn.entities.empty()) return target;

    const Entity first = drawn.entities.front();
    if (drawn.material && !target.library.empty()) {
        target.kind = ForkTarget::Kind::Material;
        for (Entity entity : drawn.entities)
            for (int submesh : submeshesUsing(scene->scene, entity, target.library)) target.uses.push_back({entity, submesh});
        // the first one's own submesh leads: it is the one named beside the GameObject
        for (size_t i = 0; i < target.uses.size(); i++)
            if (target.uses[i].entity == first && target.uses[i].submesh == drawn.submesh) std::swap(target.uses[0], target.uses[i]);
    } else {
        // a mesh whose materials name it keeps them: a copy on the mesh would take its other submeshes too
        for (Entity entity : drawn.entities)
            if (shaderComponent(scene->scene, entity, target.type) && (target.library.empty() || submeshesUsing(scene->scene, entity, target.library).empty())) target.uses.push_back({entity, 0});
    }
    if (target.uses.empty()) target.kind = ForkTarget::Kind::None;
    return target;
}

std::unique_ptr<ForkShaderCmd> forkCommand(Project* project, SceneProject* scene, const ForkTarget& target, const std::filesystem::path& directory,
                                           const std::string& name, bool forkIncludes, const std::function<void(const ForkTarget::Use&)>& materialChanged) {
    if (!scene || !scene->scene || target.kind == ForkTarget::Kind::None) return nullptr;
    const uint32_t sceneId = scene->id;
    std::function<std::unique_ptr<Command>(const std::string&)> pointAt;
    if (target.kind == ForkTarget::Kind::PostProcess) {
        std::vector<PostProcessPass> passes = scene->scene->getPostProcessPasses();
        if (target.pass < 0 || static_cast<size_t>(target.pass) >= passes.size()) return nullptr;
        pointAt = [project, sceneId, passes, pass = static_cast<size_t>(target.pass)](const std::string& base) mutable {
            passes[pass].shader = base;
            return std::make_unique<ScenePropertyCmd<std::vector<PostProcessPass>>>(project, sceneId, "post_process", passes);
        };
    } else {
        if (target.uses.empty()) return nullptr;
        pointAt = [project, sceneId, target, materialChanged](const std::string& base) {
            auto multi = std::make_unique<MultiPropertyCmd>();
            SceneProject* open = project->getScene(sceneId);
            for (const ForkTarget::Use& use : target.uses) {
                if (target.kind == ForkTarget::Kind::Material) {
                    const std::function<void()> changed = materialChanged ? [materialChanged, use]() { materialChanged(use); } : std::function<void()>();
                    multi->addPropertyCmd<std::string>(project, sceneId, use.entity, ComponentType::MeshComponent,
                                                       "submeshes[" + std::to_string(use.submesh) + "].material.shader", base, changed);
                } else if (const std::optional<ComponentType> component = shaderComponent(open->scene, use.entity, target.type)) {
                    multi->addPropertyCmd<std::string>(project, sceneId, use.entity, *component, "customShader", base);
                }
            }
            return std::unique_ptr<Command>(std::move(multi));
        };
    }
    return std::make_unique<ForkShaderCmd>(project, target.type, pointAt, directory, name, forkIncludes, target.library);
}

ShaderKey directionalVariant(ShaderKey key, const ShaderVersion& version) {
    if (!litByList(key)) return key;
    const std::string* source = fileOf(version, version.fragFile);
    const bool takesIt = source && ShaderManifest::definesLitDirectionalVariant(*source) && !hasManifest(version);
    const uint64_t bit = ShaderPool::getDirectionalOnlyProperty();
    key.properties = takesIt ? key.properties | bit : key.properties & ~bit;
    return key;
}

std::optional<CostFinding> directionalVariantMissing(const DrawnShader& drawn, const ShaderVersion& version) {
    if (!drawn.directionalLights || !litByList(drawn.key) || sourceOf(drawn.key) != ShaderSource::Project) return std::nullopt;
    const std::string* source = fileOf(version, version.fragFile);
    if (!source || source->find("includes/lights.glsl") == std::string::npos || ShaderManifest::definesLitDirectionalVariant(*source) || hasManifest(version))
        return std::nullopt;
    // a copy of the include from before the variant compiles to the same code with the line
    for (const auto& [path, text] : version.files)
        if (path.find("includes/lights.glsl") != std::string::npos && text.find("DIRECTIONAL_LIGHTS_ONLY") == std::string::npos) return std::nullopt;
    return CostFinding{"no_directional_variant",
                       "All the lights of its scene are directional, and this copy of Lit has the code of point and spot lights all the same.",
                       "Add the line #define LIT_DIRECTIONAL_VARIANT to it, as a new copy of Lit has: such a scene then draws without that code. Not when it has "
                       "point or spot light code of its own."};
}

}
