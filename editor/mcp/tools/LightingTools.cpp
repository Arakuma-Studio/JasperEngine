// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Baked lighting, light presets and light effect checks (docs/specs/S104-baked-dynamic-lighting.md
// R73-R76): apply_light_preset (LightPresetCmd, shared with GameObject > Light > Presets) and
// get_lighting_info. The Light's fields themselves are set_properties' (reflection).
#include "McpTools.h"

#include "mcp/McpCall.h"
#include "mcp/McpContext.h"
#include "mcp/McpRefs.h"
#include "mcp/McpRegistry.h"
#include "mcp/McpSchema.h"
#include "mcp/McpValues.h"

#include "Catalog.h"
#include "Project.h"
#include "command/type/CreateEntityCmd.h"
#include "command/type/LightPresetCmd.h"
#include "component/LightComponent.h"
#include "component/Transform.h"
#include "lighting/LightEffectChecks.h"
#include "lighting/LightModeRules.h"
#include "lighting/LightPresets.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace jasperengine::editor::mcp {

namespace {

using namespace schema;

double roundLighting(double value) {
    return std::round(value * 1000.0) / 1000.0;
}

// an enum read as its name, for the text summary
std::string lightingWord(const Json& value) {
    return value.is_string() ? value.get<std::string>() : value.dump();
}

std::string lightPresetIds() {
    std::string ids;
    for (const LightPreset* preset : LightPresetCmd::listed())
        ids += (ids.empty() ? "" : ", ") + std::string(preset->id);
    return ids;
}

// The Light's reflected fields `names` as set_properties writes them ({"effect": "candle", "effectMinimum": 0.25})
Json lightFieldsJson(Project* project, Scene* scene, Entity entity, const std::vector<std::string>& names) {
    const std::map<std::string, PropertyData> properties = Catalog::findEntityProperties(scene, entity, ComponentType::LightComponent);
    Json fields = Json::object();
    for (const std::string& name : names) {
        auto property = properties.find(name);
        if (property != properties.end() && property->second.ref)
            fields[name] = McpValues::toJson(project, ComponentType::LightComponent, name, property->second);
    }
    return fields;
}

std::vector<std::string> effectFieldNames(LightEffect effect) {
    static const std::pair<uint32_t, const char*> names[] = {
        {lightmode::EFFECT_SPEED, "effectSpeed"}, {lightmode::EFFECT_MINIMUM, "effectMinimum"}, {lightmode::EFFECT_PHASE, "effectPhase"},
        {lightmode::EFFECT_RATE, "effectRate"}, {lightmode::EFFECT_SEED, "effectSeed"}};
    std::vector<std::string> fields;
    const uint32_t inputs = lightmode::effectInputs(effect);
    for (const auto& entry : names) {
        if (inputs & entry.first) fields.push_back(entry.second);
    }
    return fields;
}

std::vector<std::string> patternFieldNames(LightPattern pattern) {
    static const std::pair<uint32_t, const char*> names[] = {
        {lightmode::PATTERN_SPEED, "patternSpeed"}, {lightmode::PATTERN_FREQUENCY, "patternFrequency"},
        {lightmode::PATTERN_PHASE, "patternPhase"}, {lightmode::PATTERN_ROTOR_CENTER, "rotorCenter"},
        {lightmode::PATTERN_DISCO_VERTICAL_SPEED, "discoVerticalSpeed"}, {lightmode::PATTERN_CONE, "innerConeCos"},
        {lightmode::PATTERN_CONE, "outerConeCos"}, {lightmode::PATTERN_SHIMMER_SCALE, "shimmerScale"},
        {lightmode::PATTERN_SHIMMER_MINIMUM, "shimmerMinimum"}};
    std::vector<std::string> fields;
    const uint32_t inputs = lightmode::patternInputs(pattern);
    for (const auto& entry : names) {
        if (inputs & entry.first) fields.push_back(entry.second);
    }
    return fields;
}

SceneProject* lightingScene(const CallPtr& call) {
    Project* project = call->ctx().project();
    const Json& args = call->args();
    std::string error;
    SceneProject* scene = McpRefs::resolveScene(project, args.contains("scene") ? args["scene"] : Json(), error);
    if (!scene) {
        call->fail(error);
        return nullptr;
    }
    if (!scene->scene) {
        call->fail(McpRefs::notOpenError(project, *scene));
        return nullptr;
    }
    return scene;
}

// ------------------------------------------------------------------ apply_light_preset

void listLightPresets(const CallPtr& call) {
    Json presets = Json::array();
    for (const LightPreset* preset : LightPresetCmd::listed()) {
        presets.push_back({{"id", preset->id}, {"name", preset->name}, {"description", preset->description},
                           {"fields", LightPresets::fieldNames(*preset)}});
    }
    call->ok(std::to_string(presets.size()) + " light presets: " + lightPresetIds() + ".",
             {{"presets", presets},
              {"next", "apply_light_preset {preset, entity} sets a preset's fields on a Light; {preset} alone creates its light."}});
}

void applyLightPresetTool(const CallPtr& call) {
    const Json& args = call->args();
    if (!args.contains("preset") || args["preset"].is_null()) {
        if (args.contains("entity") || args.contains("position") || args.contains("parent")) {
            call->fail("Pass preset with entity, position or parent: " + lightPresetIds() + ".");
            return;
        }
        listLightPresets(call);
        return;
    }
    Project* project = call->ctx().project();
    SceneProject* scene = lightingScene(call);
    if (!scene) return;
    const uint32_t sceneId = scene->id;
    const std::string id = args["preset"].is_string() ? args["preset"].get<std::string>() : std::string();
    const LightPreset* preset = LightPresetCmd::findListed(id);
    if (!preset) {
        call->fail(LightPresetCmd::unknownIdError(id) + ".");
        return;
    }
    std::string error;
    Entity entity = NULL_ENTITY;
    bool created = false;
    LightPresetPlacement placement;
    if (args.contains("entity") && !args["entity"].is_null()) {
        if (args.contains("position") || args.contains("parent")) {
            call->fail("position and parent are for a light the preset creates: leave them out with entity.");
            return;
        }
        entity = McpRefs::resolveEntity(scene, args["entity"], error);
        if (entity == NULL_ENTITY) {
            call->fail(error);
            return;
        }
        Command* cmd = LightPresetCmd::apply(project, sceneId, entity, *preset, error);
        if (!cmd && !error.empty()) {
            call->fail(error + ".");
            return;
        }
        if (cmd && !runSceneCommand(sceneId, cmd, error)) {
            call->fail(error);
            return;
        }
        if (!cmd) {
            call->ok("\"" + scene->scene->getEntityName(entity) + "\" already has every field of " + preset->id + ": nothing changed.",
                     {{"changed", false}, {"entity", McpRefs::entityJson(scene, entity)}, {"preset", preset->id},
                      {"fields", lightFieldsJson(project, scene->scene, entity, LightPresets::fieldNames(*preset))}});
            return;
        }
    } else {
        // a parent or a surface made or moved by the previous calls is where it is now
        McpValues::refreshTransforms(scene);
        Entity parent = NULL_ENTITY;
        if (args.contains("parent") && !args["parent"].is_null()) {
            parent = McpRefs::resolveEntity(scene, args["parent"], error);
            if (parent == NULL_ENTITY) {
                call->fail("parent: " + error);
                return;
            }
            if (!scene->scene->findComponent<Transform>(parent)) {
                call->fail("parent \"" + scene->scene->getEntityName(parent) + "\" has no Transform: it cannot hold children.");
                return;
            }
        }
        if (args.contains("position") && !args["position"].is_null()) {
            if (!McpValues::parseVector3(args["position"], placement.position) || !placement.position.isValid()) {
                call->fail("position must be [x, y, z] in world units.");
                return;
            }
        } else {
            placement = LightPresetCmd::placeAtSceneView(scene);
        }
        CreateEntityCmd* cmd = LightPresetCmd::create(project, sceneId, *preset, parent, placement);
        if (!runSceneCommand(sceneId, cmd, error, "The light could not be created.")) {
            call->fail(error);
            return;
        }
        entity = cmd->getEntity();
        created = true;
    }

    std::vector<std::string> names = LightPresets::fieldNames(*preset);
    if (created) {
        names.insert(names.begin(), {"type", "range", "intensity"});
    }
    const LightComponent& light = scene->scene->getComponent<LightComponent>(entity);
    const std::string entityName = scene->scene->getEntityName(entity);
    Json data = {{"changed", true}, {"created", created}, {"entity", McpRefs::entityJson(scene, entity)}, {"preset", preset->id},
                 {"fields", lightFieldsJson(project, scene->scene, entity, names)}};
    std::string text;
    if (created) {
        data["position"] = McpValues::toJson(placement.position);
        data["on_surface"] = placement.onSurface;
        text = "Created \"" + entityName + "\" [" + std::to_string(entity) + "], a Point light with the " + preset->id + " preset" +
               (placement.onSurface ? ", 0.25 m off the surface under the Scene view's centre" : "") + " (one undo step).";
    } else {
        text = "Applied the " + std::string(preset->id) + " preset to \"" + entityName + "\" (one undo step).";
    }
    // a Mixed light's static shadows come from the scene's bake (R76); the preset's own fields need none
    if (lightmode::isMixed(light)) {
        data["next"] = "\"" + entityName + "\" is Mixed: its shadows from static geometry need a bake (bake_lighting); the preset's "
                       "fields themselves need none.";
    }
    call->ok(text, data);
}

// ------------------------------------------------------------------ get_lighting_info

// R52's effect_flash_rate: a Strobe or Flicker light dimming below half brightness more than 3 times a second
Json flashRateFinding(Project* project, SceneProject* scene, Entity entity, const LightComponent& light, float flashes) {
    const float rate = light.effectRate;
    const int saferRate = std::max(1, (int)std::floor(rate * MAX_LIGHT_FLASHES_PER_SECOND / flashes));
    const std::string name = scene->scene->getEntityName(entity);
    const std::string effect = light.effect == LightEffect::STROBE ? "Strobe" : "Flicker";
    char flashText[32];
    std::snprintf(flashText, sizeof(flashText), "%.1f", flashes);
    const std::map<std::string, PropertyData> properties = Catalog::findEntityProperties(scene->scene, entity, ComponentType::LightComponent);
    auto effectProperty = properties.find("effect");
    const Json effectName = effectProperty != properties.end()
        ? McpValues::toJson(project, ComponentType::LightComponent, "effect", effectProperty->second) : Json(effect);
    return {
        {"code", "effect_flash_rate"},
        {"severity", "info"},
        {"entity", McpRefs::entityJson(scene, entity)},
        {"message", "\"" + name + "\"'s " + effect + " falls below half brightness " + flashText +
                    " times a second: more than 3 flashes a second can trigger photosensitive seizures."},
        {"details", {{"effect", effectName}, {"flashes_per_second", roundLighting(flashes)}, {"effect_rate", roundLighting(rate)},
                     {"effect_minimum", roundLighting(light.effectMinimum)}}},
        {"fix", "Light > Effect > Rate at most " + std::to_string(saferRate) + " Hz, or Minimum 0.5: set_properties {entity: " +
                std::to_string(entity) + ", values: {light: {effectRate: " + std::to_string(saferRate) +
                "}}} or {light: {effectMinimum: 0.5}}."}
    };
}

void getLightingInfoTool(const CallPtr& call) {
    const Json& args = call->args();
    Project* project = call->ctx().project();
    SceneProject* edited = lightingScene(call);
    if (!edited) return;
    // in Play the running copy: its lights carry the frame's effect value
    SceneProject* scene = McpRefs::runtimeScene(project, edited);
    const bool playing = scene->playState != ScenePlayState::STOPPED;
    Scene* registry = scene->scene;
    std::string error;

    std::vector<Entity> lights;
    if (args.contains("lights") && !args["lights"].is_null()) {
        if (!McpRefs::resolveEntities(scene, args["lights"], lights, error)) {
            call->fail("lights: " + error);
            return;
        }
        for (Entity entity : lights) {
            if (!registry->findComponent<LightComponent>(entity)) {
                call->fail("lights: \"" + registry->getEntityName(entity) + "\" has no Light component.");
                return;
            }
        }
    } else {
        auto array = registry->getComponentArray<LightComponent>();
        for (size_t i = 0; i < array->size(); i++) {
            const LightComponent& light = array->getComponentFromIndex(i);
            if (light.bakeMode == LightBakeMode::MIXED || light.effect != LightEffect::NONE || light.pattern != LightPattern::NONE)
                lights.push_back(array->getEntity(i));
        }
        std::sort(lights.begin(), lights.end());
    }
    double seconds = 0.0;
    if (args.contains("sample_effect") && !args["sample_effect"].is_null()) {
        const Json& sample = args["sample_effect"];
        seconds = sample.is_object() ? sample.value("seconds", 0.0) : 0.0;
        if (!(seconds > 0.0) || seconds > MAX_LIGHT_EFFECT_SAMPLE_SECONDS) {
            call->fail("sample_effect.seconds must be more than 0 and at most 60.");
            return;
        }
    }

    // S104 M2 joins here, from the bake job: the `scene` block (when it was baked, quality, settings,
    // pages, channels, memory, light counts by state), each light's bake_state, stale reasons,
    // channel, texels, coverage, receivers and bounce channel, and LightBakeFindings' codes
    Json lightList = Json::array();
    Json findings = Json::array();
    std::string text;
    for (Entity entity : lights) {
        const LightComponent& light = registry->getComponent<LightComponent>(entity);
        const std::map<std::string, PropertyData> properties = Catalog::findEntityProperties(registry, entity, ComponentType::LightComponent);
        const auto field = [&](const char* name) {
            auto property = properties.find(name);
            return property != properties.end() && property->second.ref
                ? McpValues::toJson(project, ComponentType::LightComponent, name, property->second) : Json(nullptr);
        };
        Json item = {{"entity", McpRefs::entityJson(scene, entity)}, {"type", field("type")}, {"bake_mode", field("bakeMode")},
                     {"effect", field("effect")}, {"pattern", field("pattern")}};
        if (light.effect != LightEffect::NONE)
            item["effect_fields"] = lightFieldsJson(project, registry, entity, effectFieldNames(light.effect));
        if (light.pattern != LightPattern::NONE)
            item["pattern_fields"] = lightFieldsJson(project, registry, entity, patternFieldNames(light.pattern));
        if (playing)
            item["effect_value"] = roundLighting(light.effectValue);
        std::string line = registry->getEntityName(entity) + " [" + std::to_string(entity) + "] " + lightingWord(item["type"]) + ", " +
                           lightingWord(item["bake_mode"]) + ", effect " + lightingWord(item["effect"]) + ", pattern " +
                           lightingWord(item["pattern"]);
        if (seconds > 0.0) {
            const LightEffectSample sampled = sampleLightEffect(light, entity, seconds);
            item["sample"] = {{"seconds", seconds}, {"min", roundLighting(sampled.min)}, {"max", roundLighting(sampled.max)},
                              {"mean", roundLighting(sampled.mean)}, {"changes_per_second", roundLighting(sampled.changesPerSecond)}};
            char numbers[128];
            std::snprintf(numbers, sizeof(numbers), " (min %.3f, max %.3f, mean %.3f, %.1f changes/s)", sampled.min, sampled.max,
                          sampled.mean, sampled.changesPerSecond);
            line += numbers;
        }
        if (playing) {
            char value[48];
            std::snprintf(value, sizeof(value), "; now %.3f", light.effectValue);
            line += value;
        }
        text += "\n- " + line;
        lightList.push_back(std::move(item));

        const float flashes = lightFlashesPerSecond(light, entity);
        if (flashes > MAX_LIGHT_FLASHES_PER_SECOND)
            findings.push_back(flashRateFinding(project, scene, entity, light, flashes));
    }

    std::string head = lights.empty()
        ? std::string("No light has a Mixed mode, an effect or a pattern (pass lights to read others).")
        : std::to_string(lights.size()) + " light(s):";
    for (const Json& finding : findings)
        text += "\nFinding " + finding["code"].get<std::string>() + ": " + finding["message"].get<std::string>() + " Fix: " +
                finding["fix"].get<std::string>();
    Json data = {{"scene_id", edited->id}, {"playing", playing}, {"lights", lightList}, {"findings", findings}};
    call->ok(head + text, data);
}

} // namespace

void registerLightingTools(McpRegistry& registry) {
    {
        ToolDef tool;
        tool.name = "apply_light_preset";
        tool.title = "Apply Light Preset";
        tool.description = "A built-in light look (candle, fire, strobe, fluorescent...): an effect animating the intensity, with no "
                           "bake and no script. Without preset: lists them. With entity: sets the preset's fields on that Light; "
                           "else creates its Point light at position (default: on the surface under the Scene view's centre). One "
                           "undo step.";
        tool.inputSchema = object({
            {"scene", sceneRef()},
            {"preset", string("Preset id; omit to list them.")},
            {"entity", entityRef("The Light to apply it to; omit to create one.")},
            {"position", vec3("World position of the light it creates.")},
            {"parent", entityRef()}
        });
        tool.allowedWhilePlaying = false;
        tool.handler = applyLightPresetTool;
        registry.addTool(std::move(tool));
    }

    {
        ToolDef tool;
        tool.name = "get_lighting_info";
        tool.title = "Get Lighting Info";
        tool.description = "Each light with a Mixed mode, an effect or a pattern (or those given): type, mode, effect, pattern and their "
                           "fields; in Play the effect's value now. sample_effect samples each effect from time 0 without Play: min, "
                           "max, mean, changes a second. findings: problems, each with its fix.";
        tool.inputSchema = object({
            {"scene", sceneRef()},
            {"lights", entities()},
            {"sample_effect", object({{"seconds", number("Span from time 0, at most 60.", 0.01, 60)}}, {"seconds"})}
        });
        tool.annotations.readOnly = true;
        tool.annotations.idempotent = true;
        tool.handler = getLightingInfoTool;
        registry.addTool(std::move(tool));
    }
}

}
