// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// edit_tile_rules (docs/specs/S104-level-design.md R122, R124, R129, R130, §6.1, §6.2; group
// tilemaps; agent guide docs/mcp/guide/tilemaps.md): creates or edits a .tilerules asset. Edits run
// in order on a copy (name, values, layers, groups, rules, template, from_terrain_set, remap); any
// failure writes nothing. The result is a preview (the asset's summary, the touched groups' rules in
// §6.2's shape, the validation and an image of the built-in sample solved with the edit) until
// output: true writes it as one undo step on the project history. check: true returns only the
// validation (the asset's own checks, no scene) as PASS/WARN/FAIL. Deleting a value, group or rule
// layer something still uses returns in_use with the counts and needs force: true.
//
// New rules take salts derived from the call (the asset before it and the arguments), so a preview
// and its output, and two runs of the same call, give the same art (R129); they are not derived
// from a rule's id or position (R19).
//
// Left for the workstream that adds the Tilemap Layer's rule fields: `explain: {entity, cell,
// rule}` (R28, through tilerules::explain on the layer's Values source and context) and `check`
// with an `entity` (a Rule layer: coverage through tilerules::coverage joins the asset checks
// below, in checkReport). Both arrive as new parameters of this tool.

#include "McpTools.h"

#include "mcp/McpCall.h"
#include "mcp/McpContext.h"
#include "mcp/McpRefs.h"
#include "mcp/McpRegistry.h"
#include "mcp/McpSchema.h"
#include "mcp/McpValues.h"
#include "mcp/tools/W4Shared.h"

#include "Project.h"
#include "command/CommandHistory.h"
#include "tilemap/TileRuleTemplates.h"
#include "tilemap/TileRulesEdit.h"
#include "tilemap/TileRulesPool.h"
#include "tilemap/TilesetPool.h"
#include "util/Base64.h"
#include "util/FileUtils.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace jasperengine::editor::mcp {

// file-local, in a namespace of its own: a unity build merges the MCP tool sources
namespace tilerulestools {
namespace {

namespace fs = std::filesystem;
namespace tm = jasperengine::editor::tilemap;

constexpr const char* kRulesDoc = "jasper://docs/tilemaps";
// the rules listed per touched group (a blob template has 47)
constexpr size_t kRulesListed = 64;
// the mini document a rule is parsed in: its rule's path there
constexpr const char* kRulePath = "layers[0].groups[0].rules[0]";

struct Problem {
    std::string kind;
    std::string field;
    std::string message;
    std::string fix;
    Json counts;                     // in_use: {rules, cells}
};

Problem problem(const std::string& kind, const std::string& field, const std::string& message, const std::string& fix) {
    return Problem{kind, field, message, fix, nullptr};
}

Problem problemOf(const TilesetProblem& p) {
    return problem(p.kind, p.field, p.message, p.fix);
}

Json problemJson(const Problem& p) {
    Json j = {{"kind", p.kind}, {"message", p.message}, {"fix", p.fix.empty() ? std::string("see ") + kRulesDoc : p.fix}};
    if (!p.field.empty()) j["field"] = p.field;
    if (!p.counts.is_null()) j["counts"] = p.counts;
    return j;
}

Json problemsJson(const std::vector<Problem>& problems) {
    Json list = Json::array();
    for (const Problem& p : problems) list.push_back(problemJson(p));
    return list;
}

void failProblems(const CallPtr& call, const std::string& headline, const std::vector<Problem>& problems) {
    std::string text = headline;
    for (const Problem& p : problems) text += "\n- " + p.kind + ": " + p.message + (p.fix.empty() ? "" : " Fix: " + p.fix);
    call->fail(text, Json{{"errors", problemsJson(problems)}});
}

bool argIn(const Json& args, const char* key) {
    return args.is_object() && args.contains(key) && !args[key].is_null();
}

bool boolIn(const Json& args, const char* key) {
    return argIn(args, key) && args[key].is_boolean() && args[key].get<bool>();
}

std::string textIn(const Json& args, const char* key) {
    return argIn(args, key) && args[key].is_string() ? args[key].get<std::string>() : std::string();
}

std::string joinedNames(const std::vector<std::string>& names) {
    std::string text;
    for (const std::string& name : names) text += (text.empty() ? "" : ", ") + name;
    return text;
}

// a stream of salts fixed by the call (R129), mixed with splitmix64
class CallSalts {
public:
    explicit CallSalts(const std::string& seedText) {
        state = 1469598103934665603ull;
        for (unsigned char c : seedText) state = (state ^ c) * 1099511628211ull;
    }
    uint32_t next() {
        uint64_t z = (state += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return (uint32_t)((z ^ (z >> 31)) >> 16);
    }

private:
    uint64_t state = 0;
};

struct Edit {
    Project* project = nullptr;
    std::string stored;              // the asset, assets-relative
    TileRulesData data;
    bool force = false;
    std::shared_ptr<CallSalts> salts;
    tm::SaltSource salt;
    int previewLayer = -1;           // the layer whose sample the image shows
    int previewValue = 0;
    int previewOuter = 0;
    std::vector<std::pair<std::string, std::string>> touched;   // (rule layer, group) whose rules the result lists
    std::vector<std::string> removed;
};

void touch(Edit& e, int layer, const std::string& group) {
    const std::pair<std::string, std::string> key{e.data.layers[(size_t)layer].name, group};
    if (std::find(e.touched.begin(), e.touched.end(), key) == e.touched.end()) e.touched.push_back(key);
    if (e.previewLayer < 0) e.previewLayer = layer;
}

std::vector<std::string> layerNames(const TileRulesData& data) {
    std::vector<std::string> names;
    for (const TileRuleLayer& layer : data.layers) names.push_back(layer.name);
    return names;
}

std::vector<std::string> groupNames(const TileRulesData& data, int layer) {
    std::vector<std::string> names;
    for (const TileRuleGroup& group : data.layers[(size_t)layer].groups) names.push_back(group.name);
    return names;
}

std::vector<std::string> valueNames(const TileRulesData& data) {
    std::vector<std::string> names;
    for (const TileValueDef& value : data.values) names.push_back(value.name);
    return names;
}

// `layer` by name; without one, the asset's only rule layer
bool layerOf(const Edit& e, const Json& item, const std::string& where, int& layer, Problem& error) {
    const std::string name = textIn(item, "layer");
    if (name.empty() && e.data.layers.size() == 1) {
        layer = 0;
        return true;
    }
    layer = name.empty() ? -1 : e.data.findLayer(name);
    if (layer >= 0) return true;
    const std::vector<std::string> names = layerNames(e.data);
    error = problem("unknown_rule_layer", where + ".layer",
                    name.empty() ? "the asset has " + std::to_string(names.size()) + " rule layers: say which" : "the asset has no rule layer \"" + name + "\"",
                    names.empty() ? std::string("add one first: layers: [{\"name\": \"Walls\", \"tileset\": <path>}]") : "use one of: " + joinedNames(names));
    return false;
}

// `group` by name in a layer; without one, the layer's only group
bool groupOf(const Edit& e, const Json& item, const std::string& where, int layer, int& group, Problem& error) {
    const std::string name = textIn(item, "group");
    const TileRuleLayer& ruleLayer = e.data.layers[(size_t)layer];
    if (name.empty() && ruleLayer.groups.size() == 1) {
        group = 0;
        return true;
    }
    group = name.empty() ? -1 : e.data.findGroup(layer, name);
    if (group >= 0) return true;
    const std::vector<std::string> names = groupNames(e.data, layer);
    error = problem("unknown_group", where + ".group",
                    name.empty() ? "\"" + ruleLayer.name + "\" has " + std::to_string(names.size()) + " groups: say which"
                                 : "the rule layer \"" + ruleLayer.name + "\" has no group \"" + name + "\"",
                    names.empty() ? std::string("add one first: groups: [{\"name\": \"Ground\"}]") : "use one of: " + joinedNames(names) + ", or add it in groups");
    return false;
}

bool valueOf(const Edit& e, const std::string& name, const std::string& field, int& value, Problem& error) {
    value = e.data.findValueByName(name);
    if (value != 0) return true;
    const std::vector<std::string> names = valueNames(e.data);
    error = problem("unknown_value", field, "the table has no value \"" + name + "\"",
                    names.empty() ? std::string("add it first: values: [{\"name\": \"Solid\", \"collision\": \"solid\"}]") : "use one of: " + joinedNames(names) + ", or add it in values");
    return false;
}

TileValueDef* mutableValue(TileRulesData& data, int value) {
    for (TileValueDef& def : data.values) {
        if (def.value == value) return &def;
    }
    return nullptr;
}

std::shared_ptr<const TilesetRuntime> tilesetOf(const TileRuleLayer& layer) {
    if (layer.tileset.path.empty() && layer.tileset.guid.isNull()) return nullptr;
    return TilesetPool::get(TileRulesPool::pathOf(layer.tileset));
}

bool layerTileset(const Edit& e, int layer, const std::string& where, std::shared_ptr<const TilesetRuntime>& out, Problem& error) {
    const TileRuleLayer& ruleLayer = e.data.layers[(size_t)layer];
    out = tilesetOf(ruleLayer);
    if (out && out->data) return true;
    error = problem("tileset_missing", where,
                    ruleLayer.tileset.path.empty() ? "the rule layer \"" + ruleLayer.name + "\" has no tileset" : "the tileset " + ruleLayer.tileset.path + " does not load",
                    "set the rule layer's tileset: layers: [{\"name\": \"" + ruleLayer.name + "\", \"tileset\": <.tileset path>}]");
    return false;
}

// what a delete takes with it; false (in_use with the counts) when something uses it and force is off
bool deleteAllowed(Edit& e, const tm::TileRulesUse& use, const std::string& what, const std::string& where, Problem& error) {
    const tm::TileRulesUseCount count = tm::tileRulesUseCount(e.project, e.stored, e.data, use);
    if (count.inUse() && !e.force) {
        error = problem("in_use", where, what + " is used by " + std::to_string(count.rules) + " rule(s) of the asset and " + std::to_string(count.cells) + " cell(s) of open scenes",
                        "pass force: true to delete it with its " + std::to_string(count.rules) + " rule(s) (one undo step)");
        error.counts = {{"rules", count.rules}, {"cells", count.cells}};
        return false;
    }
    if (count.inUse()) e.removed.push_back(what + " with " + std::to_string(count.rules) + " rule(s)");
    else e.removed.push_back(what);
    return true;
}

bool parseCollision(const Json& value, TileValueDef& def, const std::string& where, Problem& error) {
    std::string kind = value.is_string() ? value.get<std::string>() : (value.is_object() ? textIn(value, "kind") : std::string());
    std::string direction = value.is_object() && argIn(value, "direction") ? textIn(value, "direction") : std::string("up");
    const TileValueCollision kinds[] = {TileValueCollision::None, TileValueCollision::Solid, TileValueCollision::OneWay, TileValueCollision::Sensor};
    bool found = false;
    for (TileValueCollision candidate : kinds) {
        if (kind == tilerules::collisionName(candidate)) {
            def.collision = candidate;
            found = true;
        }
    }
    const char* directions[] = {"up", "down", "left", "right"};
    const TileOneWayDirection values[] = {TileOneWayDirection::Up, TileOneWayDirection::Down, TileOneWayDirection::Left, TileOneWayDirection::Right};
    bool directionFound = false;
    for (size_t i = 0; i < 4; i++) {
        if (direction == directions[i]) {
            def.oneWay = values[i];
            directionFound = true;
        }
    }
    if (found && directionFound) return true;
    error = problem("invalid_value", where, "collision is none, solid, sensor, one_way or {\"kind\": \"one_way\", \"direction\": up|down|left|right}", "use one of them");
    return false;
}

bool applyValues(Edit& e, const Json& list, Problem& error) {
    if (!list.is_array()) {
        error = problem("invalid_value", "values", "values is an array of {name, rename, color, group, collision, nav_area, remove}", std::string("see ") + kRulesDoc);
        return false;
    }
    for (size_t i = 0; i < list.size(); i++) {
        const Json& item = list[i];
        const std::string where = "values[" + std::to_string(i) + "]";
        const std::string name = textIn(item, "name");
        if (name.empty()) {
            error = problem("invalid_value", where + ".name", "a value edit names its value", "add name (a new name adds the value)");
            return false;
        }
        int number = e.data.findValueByName(name);
        if (boolIn(item, "remove")) {
            if (number == 0) return valueOf(e, name, where + ".name", number, error);
            if (!deleteAllowed(e, {tm::TileRulesUse::Kind::Value, number, {}, {}}, "the value " + name, where, error)) return false;
            tm::removeTileRulesItem(e.data, {tm::TileRulesUse::Kind::Value, number, {}, {}});
            continue;
        }
        if (number == 0) {
            const std::string colour = tm::newValueColor(e.data);
            TileValueDef* added = e.data.addValue(name);
            if (!added) {
                error = problem("invalid_value", where, "the asset has used all 254 value numbers (numbers are never reused)", "remove nothing more: make a new asset");
                return false;
            }
            added->color = colour;
            number = added->value;
        }
        TileValueDef& def = *mutableValue(e.data, number);
        if (argIn(item, "rename")) {
            const std::string renamed = textIn(item, "rename");
            // template records name the value; patterns hold its number and follow by themselves
            for (TileRuleLayer& layer : e.data.layers) {
                for (TileRuleGroup& group : layer.groups) {
                    if (group.templateRef.value == def.name) group.templateRef.value = renamed;
                    if (group.templateRef.outer == def.name) group.templateRef.outer = renamed;
                }
            }
            def.name = renamed;
        }
        if (argIn(item, "color")) def.color = textIn(item, "color");
        if (item.is_object() && item.contains("group")) def.group = textIn(item, "group");
        if (argIn(item, "collision") && !parseCollision(item["collision"], def, where + ".collision", error)) return false;
        if (item.is_object() && item.contains("nav_area")) {
            const Json& area = item["nav_area"];
            if (!area.is_null() && !area.is_number_integer()) {
                error = problem("invalid_value", where + ".nav_area", "nav_area is an area index or null", "pass an integer, or null for none");
                return false;
            }
            def.navArea = area.is_null() ? -1 : area.get<int>();
        }
    }
    return true;
}

bool parseOutside(const Edit& e, const Json& value, const std::string& where, TileOutside& out, Problem& error) {
    const std::string text = value.is_string() ? value.get<std::string>() : std::string();
    if (text == "extend") out = TileOutside{TileOutside::Mode::Extend, 0};
    else if (text == "empty") out = TileOutside{TileOutside::Mode::Empty, 0};
    else if (text == "fail") out = TileOutside{TileOutside::Mode::Fail, 0};
    else {
        int number = 0;
        if (text.empty() || !valueOf(e, text, where, number, error)) {
            if (text.empty()) error = problem("invalid_value", where, "outside is extend, empty, fail or a value name", "use one of them");
            return false;
        }
        out = TileOutside{TileOutside::Mode::Value, number};
    }
    return true;
}

bool applyLayers(Edit& e, const Json& list, Problem& error) {
    if (!list.is_array()) {
        error = problem("invalid_value", "layers", "layers is an array of {name, rename, tileset, outside, remove}", std::string("see ") + kRulesDoc);
        return false;
    }
    for (size_t i = 0; i < list.size(); i++) {
        const Json& item = list[i];
        const std::string where = "layers[" + std::to_string(i) + "]";
        const std::string name = textIn(item, "name");
        if (name.empty()) {
            error = problem("invalid_value", where + ".name", "a rule layer edit names its layer", "add name (a new name adds the layer)");
            return false;
        }
        int index = e.data.findLayer(name);
        if (boolIn(item, "remove")) {
            if (index < 0) {
                Json named = {{"layer", name}};
                return layerOf(e, named, where, index, error);
            }
            if (!deleteAllowed(e, {tm::TileRulesUse::Kind::RuleLayer, 0, name, {}}, "the rule layer " + name, where, error)) return false;
            tm::removeTileRulesItem(e.data, {tm::TileRulesUse::Kind::RuleLayer, 0, name, {}});
            continue;
        }
        if (index < 0) {
            TileRuleLayer created;
            created.name = name;
            e.data.layers.push_back(std::move(created));
            index = (int)e.data.layers.size() - 1;
        }
        TileRuleLayer& layer = e.data.layers[(size_t)index];
        if (argIn(item, "rename")) layer.name = textIn(item, "rename");
        if (item.is_object() && item.contains("tileset")) {
            const std::string given = textIn(item, "tileset");
            if (given.empty()) {
                layer.tileset.clear();
            } else {
                std::string stored, pathError;
                if (!McpValues::assetPathFromJson(e.project, given, stored, pathError) || !TilesetPool::get(stored)) {
                    error = problem("tileset_missing", where + ".tileset", pathError.empty() ? "the tileset " + given + " does not load" : pathError,
                                    "pass a project-relative .tileset path (edit_tileset creates one)");
                    return false;
                }
                layer.tileset = AssetRef(stored);
            }
        }
        if (argIn(item, "outside") && !parseOutside(e, item["outside"], where + ".outside", layer.outside, error)) return false;
        if (e.previewLayer < 0) e.previewLayer = index;
    }
    return true;
}

bool applyGroups(Edit& e, const Json& list, Problem& error) {
    if (!list.is_array()) {
        error = problem("invalid_value", "groups", "groups is an array of {layer, name, rename, enabled, optional, color, move_to, remove}", std::string("see ") + kRulesDoc);
        return false;
    }
    for (size_t i = 0; i < list.size(); i++) {
        const Json& item = list[i];
        const std::string where = "groups[" + std::to_string(i) + "]";
        int layer = -1;
        if (!layerOf(e, item, where, layer, error)) return false;
        const std::string name = textIn(item, "name");
        if (name.empty()) {
            error = problem("invalid_value", where + ".name", "a group edit names its group", "add name (a new name adds the group)");
            return false;
        }
        std::vector<TileRuleGroup>& groups = e.data.layers[(size_t)layer].groups;
        int index = e.data.findGroup(layer, name);
        if (boolIn(item, "remove")) {
            if (index < 0) {
                Json named = {{"group", name}};
                return groupOf(e, named, where, layer, index, error);
            }
            if (!deleteAllowed(e, {tm::TileRulesUse::Kind::Group, 0, e.data.layers[(size_t)layer].name, name}, "the group " + name, where, error)) return false;
            tm::removeTileRulesItem(e.data, {tm::TileRulesUse::Kind::Group, 0, e.data.layers[(size_t)layer].name, name});
            continue;
        }
        if (index < 0) {
            TileRuleGroup created;
            created.name = name;
            groups.push_back(std::move(created));
            index = (int)groups.size() - 1;
        }
        TileRuleGroup* group = &groups[(size_t)index];
        if (argIn(item, "rename")) group->name = textIn(item, "rename");
        if (argIn(item, "enabled")) group->enabled = item["enabled"].is_boolean() && item["enabled"].get<bool>();
        if (argIn(item, "optional")) group->optional = item["optional"].is_boolean() && item["optional"].get<bool>();
        if (item.is_object() && item.contains("color")) group->color = textIn(item, "color");
        if (argIn(item, "move_to")) {
            if (!item["move_to"].is_number_integer()) {
                error = problem("invalid_value", where + ".move_to", "move_to is the group's new index", "pass an integer from 0");
                return false;
            }
            const int to = std::clamp(item["move_to"].get<int>(), 0, (int)groups.size() - 1);
            TileRuleGroup moved = std::move(groups[(size_t)index]);
            groups.erase(groups.begin() + index);
            groups.insert(groups.begin() + to, std::move(moved));
            index = to;
            group = &groups[(size_t)index];
        }
        touch(e, layer, group->name);
    }
    return true;
}

// A rule in §6.2's shape parsed against the table: a document holding only the table and the rule
// goes through tilerules::parse, so a rule from an agent and one from a file meet one parser
bool parseRule(const Edit& e, Json rule, const std::string& where, TileRule& out, Problem& error) {
    Json doc = Json::parse(tilerules::write(e.data));
    const int id = rule["id"].get<int>();
    doc["next_id"] = std::max(e.data.nextId, id + 1);
    doc["layers"] = Json::array({Json{{"name", "L"}, {"groups", Json::array({Json{{"name", "G"}, {"rules", Json::array({rule})}}})}}});
    TileRulesData parsed;
    std::vector<TilesetProblem> problems;
    const bool ok = tilerules::parse(doc.dump(), parsed, problems);
    if (!problems.empty() || !ok) {
        Problem first = problems.empty() ? problem("parse", where, "the rule does not parse", std::string("see ") + kRulesDoc) : problemOf(problems.front());
        if (first.field.rfind(kRulePath, 0) == 0) first.field = where + first.field.substr(std::string(kRulePath).size());
        else if (first.field.rfind("layers[0]", 0) == 0) first.field = where;
        error = first;
        return false;
    }
    out = parsed.layers[0].groups[0].rules[0];
    return true;
}

// the rule as written (§6.2), from the asset's own writer
Json ruleJson(const TileRulesData& data, int layer, int group, int index) {
    const Json doc = Json::parse(tilerules::write(data));
    return doc["layers"][(size_t)layer]["groups"][(size_t)group]["rules"][(size_t)index];
}

bool applyRules(Edit& e, const Json& list, Problem& error) {
    if (!list.is_array()) {
        error = problem("invalid_value", "rules", "rules is an array of rules in the .tilerules shape, with layer/group (new) or id (an edit)", std::string("see ") + kRulesDoc);
        return false;
    }
    static const std::set<std::string> addressing = {"layer", "group", "move_to", "remove"};
    for (size_t i = 0; i < list.size(); i++) {
        const Json& item = list[i];
        const std::string where = "rules[" + std::to_string(i) + "]";
        if (!item.is_object()) {
            error = problem("invalid_value", where, "a rule is an object", std::string("see ") + kRulesDoc);
            return false;
        }
        Json patch = Json::object();
        for (auto it = item.begin(); it != item.end(); ++it) {
            if (!addressing.count(it.key()) && it.key() != "id") patch[it.key()] = it.value();
        }
        if (argIn(item, "move_to") && !item["move_to"].is_number_integer()) {
            error = problem("invalid_value", where + ".move_to", "move_to is the rule's new index in its group", "pass an integer from 0");
            return false;
        }

        int layer = -1, group = -1, index = -1;
        TileRule rule;
        if (argIn(item, "id")) {
            const int id = item["id"].is_number_integer() ? item["id"].get<int>() : -1;
            if (!e.data.findRule(id, &layer, &group, &index)) {
                error = problem("invalid_value", where + ".id", "the asset has no rule " + item["id"].dump(), "use an id from the asset's rules (a preview lists them)");
                return false;
            }
            if (boolIn(item, "remove")) {
                e.data.removeRule(id);
                e.removed.push_back("rule " + std::to_string(id));
                touch(e, layer, e.data.layers[(size_t)layer].groups[(size_t)group].name);
                continue;
            }
            rule = e.data.layers[(size_t)layer].groups[(size_t)group].rules[(size_t)index];
            if (!patch.empty()) {
                Json merged = ruleJson(e.data, layer, group, index);
                merged.merge_patch(patch);
                merged["id"] = id;
                if (!patch.contains("salt")) merged["salt"] = rule.salt;
                if (!parseRule(e, merged, where, rule, error)) return false;
            }
            std::vector<TileRule>& from = e.data.layers[(size_t)layer].groups[(size_t)group].rules;
            from.erase(from.begin() + index);
            // another group or rule layer named: the rule moves to its end, keeping its id and salt
            const int fromLayer = layer, fromGroup = group;
            if (argIn(item, "layer") && !layerOf(e, item, where, layer, error)) return false;
            if ((argIn(item, "group") || layer != fromLayer) && !groupOf(e, item, where, layer, group, error)) return false;
            if (layer != fromLayer || group != fromGroup) {
                index = (int)e.data.layers[(size_t)layer].groups[(size_t)group].rules.size();
            }
        } else {
            if (boolIn(item, "remove")) {
                error = problem("invalid_value", where + ".id", "remove needs the rule's id", "pass id");
                return false;
            }
            if (!layerOf(e, item, where, layer, error) || !groupOf(e, item, where, layer, group, error)) return false;
            patch["id"] = e.data.nextId;
            if (!patch.contains("salt")) patch["salt"] = e.salt();
            if (!parseRule(e, patch, where, rule, error)) return false;
            e.data.nextId = std::max(e.data.nextId, rule.id + 1);
        }
        std::vector<TileRule>& into = e.data.layers[(size_t)layer].groups[(size_t)group].rules;
        if (index < 0) index = (int)into.size();
        if (argIn(item, "move_to")) index = std::clamp(item["move_to"].get<int>(), 0, (int)into.size());
        index = std::min(index, (int)into.size());
        into.insert(into.begin() + index, std::move(rule));
        touch(e, layer, e.data.layers[(size_t)layer].groups[(size_t)group].name);
    }
    return true;
}

// a tile by id, name or [column, row] in the sheet
bool tileArg(const TilesetData& tileset, const Json& value, int32_t& out) {
    if (value.is_number_integer()) out = tileset.findTile(value.get<int>()) ? value.get<int>() : NO_TILE;
    else if (value.is_string()) out = tileset.findTileByName(value.get<std::string>());
    else if (value.is_array() && value.size() == 2 && value[0].is_number_integer() && value[1].is_number_integer())
        out = tm::tileAtSheet(tileset, value[0].get<int>(), value[1].get<int>());
    else out = NO_TILE;
    return out != NO_TILE;
}

bool applyTemplateArg(Edit& e, const Json& t, Problem& error) {
    int layer = -1;
    if (!t.is_object()) {
        error = problem("invalid_value", "template", "template is {layer, group, name, origin, value, outer}", std::string("see ") + kRulesDoc);
        return false;
    }
    if (!layerOf(e, t, "template", layer, error)) return false;
    std::shared_ptr<const TilesetRuntime> tileset;
    if (!layerTileset(e, layer, "template.layer", tileset, error)) return false;
    const TilesetData& sheet = *tileset->data;

    // a group a template made remembers it: missing fields come from its record
    std::string valueName = textIn(t, "value");
    std::string groupName = textIn(t, "group");
    const int existing = e.data.findGroup(layer, groupName.empty() ? valueName : groupName);
    const TileRuleTemplateRef recorded = existing >= 0 ? e.data.layers[(size_t)layer].groups[(size_t)existing].templateRef : TileRuleTemplateRef();
    if (valueName.empty()) valueName = recorded.value;
    if (groupName.empty()) groupName = existing >= 0 ? e.data.layers[(size_t)layer].groups[(size_t)existing].name : valueName;

    tm::RuleTemplateOptions options;
    const std::string kind = argIn(t, "name") ? textIn(t, "name") : recorded.name;
    if (!tm::parseRuleTemplate(kind, options.kind)) {
        error = problem("invalid_value", "template.name", "template name is blob_47, blob_47_godot, sides_16 or block_3x3", "use one of them");
        return false;
    }
    if (valueName.empty()) {
        error = problem("unknown_value", "template.value", "the template needs its main value", "pass value: a value name of the table");
        return false;
    }
    if (!valueOf(e, valueName, "template.value", options.value, error)) return false;
    const std::string outerName = t.is_object() && t.contains("outer") ? textIn(t, "outer") : recorded.outer;
    if (!outerName.empty() && !valueOf(e, outerName, "template.outer", options.outer, error)) return false;
    bool found = false;
    if (argIn(t, "origin")) found = tileArg(sheet, t["origin"], options.originTile);
    else if (!recorded.name.empty()) found = (options.originTile = tm::tileAtSheet(sheet, recorded.originX, recorded.originY)) != NO_TILE;
    if (!found) {
        error = problem("missing_tile", "template.origin", "origin names no tile of the rule layer's tileset", "pass the block's top-left tile: an id, a name or [column, row] of the sheet");
        return false;
    }
    std::vector<TilesetProblem> problems;
    if (!tm::applyRuleTemplate(e.data, layer, groupName, sheet, options, e.salt, problems)) {
        error = problems.empty() ? problem("invalid_value", "template", "the template does not fit", "check the origin and the tileset") : problemOf(problems.front());
        if (error.kind == "unknown_tile") error.kind = "missing_tile";
        if (error.field.rfind("template", 0) != 0) error.field = "template." + error.field;
        return false;
    }
    e.previewLayer = layer;
    e.previewValue = options.value;
    e.previewOuter = options.outer;
    touch(e, layer, groupName);
    return true;
}

bool applyFromTerrainSet(Edit& e, const Json& t, Problem& error) {
    if (!t.is_object()) {
        error = problem("invalid_value", "from_terrain_set", "from_terrain_set is {layer, group, set, values, tileset}", std::string("see ") + kRulesDoc);
        return false;
    }
    int layer = -1;
    if (!layerOf(e, t, "from_terrain_set", layer, error)) return false;
    std::shared_ptr<const TilesetRuntime> tileset;
    if (argIn(t, "tileset")) {
        std::string stored, pathError;
        if (!McpValues::assetPathFromJson(e.project, textIn(t, "tileset"), stored, pathError) || !(tileset = TilesetPool::get(stored)) || !tileset->data) {
            error = problem("tileset_missing", "from_terrain_set.tileset", pathError.empty() ? "the tileset does not load" : pathError, "pass a project-relative .tileset path");
            return false;
        }
    } else if (!layerTileset(e, layer, "from_terrain_set.layer", tileset, error)) {
        return false;
    }
    const TilesetData& sheet = *tileset->data;
    int set = -1;
    const Json given = t.value("set", Json());
    if (given.is_number_integer() && given.get<int>() >= 0 && given.get<size_t>() < sheet.terrainSets.size()) set = given.get<int>();
    for (size_t s = 0; given.is_string() && s < sheet.terrainSets.size(); s++) {
        if (sheet.terrainSets[s].name == given.get<std::string>()) set = (int)s;
    }
    if (set < 0) {
        std::vector<std::string> names;
        for (const TerrainSetDef& def : sheet.terrainSets) names.push_back(def.name);
        error = problem("unknown_terrain", "from_terrain_set.set", "the tileset has no terrain set " + given.dump(),
                        names.empty() ? std::string("add one with edit_tileset terrain_sets") : "use one of: " + joinedNames(names));
        return false;
    }
    const TerrainSetDef& setDef = sheet.terrainSets[(size_t)set];
    // each terrain's value: the map's, else the value of its name, added when the table lacks it
    std::vector<int> values;
    const Json map = t.value("values", Json::object());
    for (const TerrainDef& terrainDef : setDef.terrains) {
        const std::string mapped = map.is_object() && map.contains(terrainDef.name) && map[terrainDef.name].is_string() ? map[terrainDef.name].get<std::string>() : std::string();
        int number = 0;
        if (!mapped.empty()) {
            if (!valueOf(e, mapped, "from_terrain_set.values." + terrainDef.name, number, error)) return false;
        } else if ((number = e.data.findValueByName(terrainDef.name)) == 0 && setDef.mode != TerrainMode::DualGrid) {
            if (!tilerules::isIdentifier(terrainDef.name)) {
                error = problem("unknown_value", "from_terrain_set.values", "the terrain \"" + terrainDef.name + "\" is not a value name",
                                "map it: values: {\"" + terrainDef.name + "\": <value name>}");
                return false;
            }
            TileValueDef* added = e.data.addValue(terrainDef.name);
            if (!added) {
                error = problem("invalid_value", "from_terrain_set", "the asset has used all 254 value numbers", "map the terrains to existing values");
                return false;
            }
            added->color = terrainDef.color.substr(0, 7);
            number = added->value;
        }
        values.push_back(number);
    }
    std::string groupName = textIn(t, "group");
    if (groupName.empty()) groupName = tilerules::isIdentifier(setDef.name) ? setDef.name : std::string("Terrain");
    std::vector<TilesetProblem> problems;
    if (!tm::groupFromTerrainSet(e.data, layer, groupName, sheet, set, values, e.salt, problems)) {
        error = problems.empty() ? problem("invalid_value", "from_terrain_set", "the terrain set does not convert", "check the set") : problemOf(problems.front());
        return false;
    }
    e.previewLayer = layer;
    e.previewValue = values.empty() ? 0 : values.front();
    e.previewOuter = 0;
    touch(e, layer, groupName);
    return true;
}

bool applyRemap(Edit& e, const Json& r, Problem& error) {
    if (!r.is_object()) {
        error = problem("invalid_value", "remap", "remap is {layer, group, name, values, shift}", std::string("see ") + kRulesDoc);
        return false;
    }
    tm::RuleRemapOptions options;
    if (!layerOf(e, r, "remap", options.layer, error)) return false;
    options.group = textIn(r, "group");
    options.name = textIn(r, "name");
    if (options.name.empty()) {
        error = problem("invalid_value", "remap.name", "remap names its copy", "pass name, e.g. Stone");
        return false;
    }
    const Json map = r.value("values", Json::object());
    if (!map.is_object()) {
        error = problem("invalid_value", "remap.values", "values maps value names: {\"Grass\": \"Stone\"}", "pass an object of names");
        return false;
    }
    for (auto it = map.begin(); it != map.end(); ++it) {
        int from = 0, to = 0;
        if (!valueOf(e, it.key(), "remap.values", from, error)) return false;
        if (!it.value().is_string() || !valueOf(e, it.value().get<std::string>(), "remap.values." + it.key(), to, error)) {
            if (!it.value().is_string()) error = problem("unknown_value", "remap.values." + it.key(), "map each value to a value name", "pass {\"A\": \"B\"}");
            return false;
        }
        options.values[from] = to;
    }
    if (argIn(r, "shift")) {
        const Json& shift = r["shift"];
        if (!shift.is_array() || shift.size() != 2 || !shift[0].is_number_integer() || !shift[1].is_number_integer()) {
            error = problem("invalid_value", "remap.shift", "shift is [columns, rows] in the source sheet (rows down the image)", "pass two integers");
            return false;
        }
        options.shiftX = shift[0].get<int>();
        options.shiftY = shift[1].get<int>();
    }
    std::shared_ptr<const TilesetRuntime> tileset;
    if (!layerTileset(e, options.layer, "remap.layer", tileset, error)) return false;
    // tile names resolve first: a shift moves ids
    TileRulesData resolved = e.data;
    std::vector<TilesetProblem> ignored;
    tilerules::resolveTileNames(resolved, options.layer, *tileset->data, ignored);
    std::vector<TilesetProblem> problems;
    if (!tm::duplicateAndRemap(resolved, *tileset->data, options, e.salt, problems)) {
        error = problems.empty() ? problem("invalid_value", "remap", "the copy failed", "check the map and the shift") : problemOf(problems.front());
        return false;
    }
    e.data = std::move(resolved);
    if (options.group.empty()) {
        const int copy = e.data.findLayer(options.name);
        e.previewLayer = copy;
        for (const TileRuleGroup& group : e.data.layers[(size_t)copy].groups) touch(e, copy, group.name);
    } else {
        e.previewLayer = options.layer;
        touch(e, options.layer, options.name);
    }
    if (!options.values.empty()) e.previewValue = options.values.begin()->second;
    return true;
}

// ---- validation (the asset's own checks; no scene)

void addWarning(Json& list, const std::string& kind, const std::string& field, const std::string& message, const std::string& fix) {
    list.push_back({{"kind", kind}, {"field", field}, {"message", message}, {"fix", fix}});
}

bool sameUnfilteredRule(const TileRule& a, const TileRule& b) {
    return a.pattern == b.pattern && a.mirror == TileRuleMirror::None && !a.rotate && a.chance >= 1.0f && !a.noise.enabled && a.every.isDefault() &&
           a.checker == TileRuleChecker::None && a.stop && a.outside == b.outside;
}

Json assetWarnings(const TileRulesData& data, const std::vector<std::shared_ptr<const TilesetRuntime>>& tilesets) {
    Json list = Json::array();
    std::set<int> named;
    for (size_t l = 0; l < data.layers.size(); l++) {
        const TileRuleLayer& layer = data.layers[l];
        const std::string lpath = "layers[" + std::to_string(l) + "]";
        if (layer.tileset.path.empty() && layer.tileset.guid.isNull())
            addWarning(list, "tileset_missing", lpath + ".tileset", "the rule layer \"" + layer.name + "\" has no tileset: its rules draw nothing",
                       "set it: layers: [{\"name\": \"" + layer.name + "\", \"tileset\": <path>}]");
        else if (!tilesets[l])
            addWarning(list, "tileset_missing", lpath + ".tileset", "the tileset " + layer.tileset.path + " does not load", "fix the path or the file");
        for (size_t g = 0; g < layer.groups.size(); g++) {
            const TileRuleGroup& group = layer.groups[g];
            const std::string gpath = lpath + ".groups[" + std::to_string(g) + "]";
            if (group.rules.empty()) addWarning(list, "empty_group", gpath, "the group \"" + group.name + "\" has no rules", "add rules, a template, or remove it");
            for (size_t r = 0; r < group.rules.size(); r++) {
                const TileRule& rule = group.rules[r];
                for (const TilePatternCell& cell : rule.pattern.cells) {
                    if (cell.kind == TilePatternKind::Value || cell.kind == TilePatternKind::NotValue) named.insert(cell.value);
                    if (cell.kind == TilePatternKind::Group || cell.kind == TilePatternKind::NotGroup) {
                        for (const TileValueDef& value : data.values) {
                            if (value.group == cell.group) named.insert(value.value);
                        }
                    }
                }
                // an earlier rule of the group with the same pattern, no filter and stop hides it
                for (size_t earlier = 0; earlier < r && rule.enabled; earlier++) {
                    const TileRule& before = group.rules[earlier];
                    if (before.enabled && sameUnfilteredRule(before, rule)) {
                        addWarning(list, "shadowed_rule", gpath + ".rules[" + std::to_string(r) + "]",
                                   "rule " + std::to_string(rule.id) + " never applies: rule " + std::to_string(before.id) + " above it has the same pattern, no filter and stop",
                                   "change its pattern, give the earlier rule a filter or stop: false, or remove it");
                        break;
                    }
                }
            }
        }
    }
    for (size_t v = 0; v < data.values.size(); v++) {
        if (!named.count(data.values[v].value) && !data.layers.empty())
            addWarning(list, "no_rule_for_value", "values[" + std::to_string(v) + "]", "no rule names the value " + data.values[v].name + ": its cells draw nothing",
                       "add a rule or a template for it (fine for a value that is logic only)");
    }
    return list;
}

Json summaryJson(const TileRulesData& data) {
    Json values = Json::array();
    for (const TileValueDef& value : data.values) {
        Json item = {{"value", value.value}, {"name", value.name}, {"color", value.color}, {"collision", tilerules::collisionName(value.collision)}};
        if (!value.group.empty()) item["group"] = value.group;
        if (value.navArea >= 0) item["nav_area"] = value.navArea;
        values.push_back(item);
    }
    Json layers = Json::array();
    for (const TileRuleLayer& layer : data.layers) {
        Json groups = Json::array();
        for (const TileRuleGroup& group : layer.groups) {
            Json item = {{"name", group.name}, {"rules", group.rules.size()}};
            if (!group.enabled) item["enabled"] = false;
            if (group.optional) item["optional"] = true;
            if (!group.templateRef.name.empty()) item["template"] = group.templateRef.name;
            groups.push_back(item);
        }
        layers.push_back({{"name", layer.name}, {"tileset", layer.tileset.path}, {"groups", groups}});
    }
    return {{"values", values}, {"layers", layers}};
}

// the touched groups with their rules as the file holds them
Json touchedJson(const Edit& e) {
    Json out = Json::array();
    const Json doc = Json::parse(tilerules::write(e.data));
    for (const auto& [layerName, groupName] : e.touched) {
        const int layer = e.data.findLayer(layerName);
        const int group = layer < 0 ? -1 : e.data.findGroup(layer, groupName);
        if (group < 0) continue;
        Json item = doc["layers"][(size_t)layer]["groups"][(size_t)group];
        Json rules = item.value("rules", Json::array());
        if (rules.size() > kRulesListed) {
            item["rules_omitted"] = rules.size() - kRulesListed;
            rules.erase(rules.begin() + (std::ptrdiff_t)kRulesListed, rules.end());
            item["rules"] = rules;
        }
        item["layer"] = layerName;
        out.push_back(item);
    }
    return out;
}

// the value the sample shows: the edit's, else the first value a rule of the layer names, else the first
int sampleValue(const Edit& e, int layer) {
    if (e.previewValue != 0 && e.data.findValue(e.previewValue)) return e.previewValue;
    for (const TileRuleGroup& group : e.data.layers[(size_t)layer].groups) {
        for (const TileRule& rule : group.rules) {
            const TilePatternCell& centre = rule.pattern.at(rule.pattern.side / 2, rule.pattern.side / 2);
            if (centre.kind == TilePatternKind::Value && e.data.findValue(centre.value)) return centre.value;
        }
    }
    return e.data.values.empty() ? 0 : e.data.values.front().value;
}

void editTileRulesTool(const CallPtr& call) {
    const Json& args = call->args();
    Project* project = call->ctx().project();
    const bool check = boolIn(args, "check");
    const bool output = boolIn(args, "output");
    const std::string given = textIn(args, "path");
    if (given.empty() || FileUtils::pathFromUtf8(given).extension().generic_string() != ".tilerules") {
        failProblems(call, "Which Tile Rules?", {problem("invalid_value", "path", "path is a project-relative .tilerules path", "e.g. assets/Tilesets/cave.tilerules")});
        return;
    }
    if (output && call->ctx().isPlaying()) {
        failProblems(call, "Nothing was written:", {problem("play_mode", "output", "writes are refused while a scene plays (a preview works)", "stop play, then call again with output")});
        return;
    }
    fs::path absolute;
    std::string pathError, stored;
    if (!McpRefs::resolveProjectWritePath(project, given, absolute, pathError) || !McpValues::assetPathFromJson(project, given, stored, pathError)) {
        failProblems(call, "Which Tile Rules?", {problem("invalid_value", "path", pathError, "give a path inside the project's assets")});
        return;
    }

    Edit e;
    e.project = project;
    e.stored = stored;
    e.force = boolIn(args, "force");
    bool created = false;
    std::error_code ec;
    if (fs::exists(absolute, ec)) {
        std::ifstream file(absolute, std::ios::binary);
        std::stringstream text;
        text << file.rdbuf();
        std::vector<TilesetProblem> parseProblems;
        if (!tilerules::parse(text.str(), e.data, parseProblems)) {
            std::vector<Problem> typed;
            for (const TilesetProblem& p : parseProblems) typed.push_back(problemOf(p));
            failProblems(call, "Can't read " + given + ":", typed);
            return;
        }
    } else {
        created = true;
        e.data.name = FileUtils::pathToUtf8(absolute.stem());
    }
    // the salts of new rules: fixed by the asset before the call and the call's own arguments
    Json seedArgs = args;
    for (const char* key : {"output", "check", "force"}) seedArgs.erase(std::string(key));
    e.salts = std::make_shared<CallSalts>(tilerules::write(e.data) + seedArgs.dump());
    std::shared_ptr<CallSalts> salts = e.salts;
    e.salt = [salts]() { return salts->next(); };

    Problem error;
    if (argIn(args, "name")) e.data.name = textIn(args, "name");
    if ((argIn(args, "values") && !applyValues(e, args["values"], error)) || (argIn(args, "layers") && !applyLayers(e, args["layers"], error)) ||
        (argIn(args, "groups") && !applyGroups(e, args["groups"], error)) || (argIn(args, "rules") && !applyRules(e, args["rules"], error)) ||
        (argIn(args, "template") && !applyTemplateArg(e, args["template"], error)) ||
        (argIn(args, "from_terrain_set") && !applyFromTerrainSet(e, args["from_terrain_set"], error)) || (argIn(args, "remap") && !applyRemap(e, args["remap"], error))) {
        failProblems(call, error.kind == "in_use" ? "Nothing was deleted:" : "Can't edit the Tile Rules:", {error});
        return;
    }

    // tiles written by name are stored by id (§6.2), then R32's checks against each layer's tileset
    std::vector<std::shared_ptr<const TilesetRuntime>> tilesets(e.data.layers.size());
    std::vector<const TilesetData*> sheets(e.data.layers.size(), nullptr);
    std::vector<TilesetProblem> found;
    for (size_t l = 0; l < e.data.layers.size(); l++) {
        tilesets[l] = tilesetOf(e.data.layers[l]);
        if (!tilesets[l] || !tilesets[l]->data) {
            tilesets[l] = nullptr;
            continue;
        }
        sheets[l] = tilesets[l]->data.get();
        std::vector<TilesetProblem> unresolved;
        tilerules::resolveTileNames(e.data, (int)l, *sheets[l], unresolved);
    }
    tilerules::validate(e.data, found, &sheets);
    std::vector<Problem> problems;
    for (const TilesetProblem& p : found) problems.push_back(problemOf(p));
    const Json warnings = assetWarnings(e.data, tilesets);
    const std::string verdict = !problems.empty() ? "FAIL" : !warnings.empty() ? "WARN" : "PASS";
    const Json validation = {{"verdict", verdict}, {"problems", problemsJson(problems)}, {"warnings", warnings}};
    if (check) {
        Json report = validation;
        report["path"] = w4::projectRelative(project, absolute);
        report["values"] = e.data.values.size();
        report["layers"] = e.data.layers.size();
        call->ok(verdict + ": " + std::to_string(problems.size()) + " problem(s), " + std::to_string(warnings.size()) + " warning(s).", report);
        return;
    }
    if (!problems.empty()) {
        failProblems(call, "The Tile Rules would not be valid; nothing was written:", problems);
        return;
    }

    Json result = summaryJson(e.data);
    result["path"] = w4::projectRelative(project, absolute);
    result["created"] = created;
    result["groups"] = touchedJson(e);
    result["validation"] = validation;
    if (!e.removed.empty()) result["removed"] = e.removed;
    ToolResult reply;

    // the sample solved with the edit (R122): deterministic bytes (R129)
    const int layer = e.data.layers.empty() ? -1 : std::clamp(e.previewLayer < 0 ? 0 : e.previewLayer, 0, (int)e.data.layers.size() - 1);
    std::string imageNote;
    if (layer >= 0 && tilesets[(size_t)layer]) {
        const int value = sampleValue(e, layer);
        const int outer = e.previewOuter != value && e.data.findValue(e.previewOuter) ? e.previewOuter : 0;
        tm::TilesetPagePixels pages;
        tm::PixelImage image;
        size_t missing = 0;
        if (value != 0 &&
            tm::tileRulesPreviewImage(e.data, layer, *tilesets[(size_t)layer], tm::tileRulesSampleValues(value, outer), tm::tileRulesSampleRegion(), pages, image, missing) &&
            !image.empty()) {
            const std::string png = image.encodePng();
            reply.images.push_back(ToolImage{Base64::encode(reinterpret_cast<const unsigned char*>(png.data()), png.size()), "image/png"});
            Json preview = {{"layer", e.data.layers[(size_t)layer].name}, {"value", e.data.findValue(value)->name}, {"region", {0, 0, 15, 9}}, {"missing_images", missing}};
            if (outer) preview["outer"] = e.data.findValue(outer)->name;
            result["preview"] = preview;
            imageNote = " Image: the built-in sample of " + e.data.findValue(value)->name + " solved by \"" + e.data.layers[(size_t)layer].name + "\".";
        }
    }

    const std::string summary = std::to_string(e.data.values.size()) + " value(s), " + std::to_string(e.data.layers.size()) + " rule layer(s) (" + verdict + ")";
    if (output) {
        std::string writeError;
        if (!tm::writeTileRulesFile(project, absolute, e.data, writeError, (created ? "Create Tile Rules " : "Edit Tile Rules ") + FileUtils::pathToUtf8(absolute.filename()))) {
            failProblems(call, "Nothing was written:", {problem("invalid_value", "path", writeError, "check the path is writable")});
            return;
        }
        CommandHistory* history = project->getProjectCommandHistory();
        const UndoEntry* top = history ? history->top() : nullptr;
        if (top) result["undo"] = Json{{"id", top->info.id}, {"name", top->name()}};
        result["written"] = w4::projectRelative(project, absolute);
        reply.text = "Wrote " + w4::projectRelative(project, absolute) + ": " + summary + ", one undo step." + imageNote;
    } else {
        result["next"] = "A preview: nothing was written. Pass output: true to write it (one undo step).";
        reply.text = "Preview of " + w4::projectRelative(project, absolute) + ": " + summary + ". output: true writes it." + imageNote;
    }
    reply.structured = result;
    call->reply(std::move(reply));
}

} // namespace
} // namespace tilerulestools

void registerTileRulesTools(McpRegistry& registry) {
    using namespace schema;
    ToolDef tool;
    tool.name = "edit_tile_rules";
    tool.title = "Edit Tile Rules";
    tool.description =
        "Creates or edits a .tilerules: values, layers, groups, rules (pattern token rows + tiles, by id), template "
        "(blob_47, blob_47_godot, sides_16, block_3x3), from_terrain_set, remap (copy with a value map and tile shift). "
        "A preview (result, validation, sample image) until output: true writes one undo step. check: validity only. "
        "Deleting used items needs force. Shapes: jasper://docs/tilemaps.";
    tool.inputSchema = object({
        {"path", string("Project-relative .tilerules.")},
        {"name", string("")},
        {"values", Json{{"type", "array"}}},
        {"layers", Json{{"type", "array"}}},
        {"groups", Json{{"type", "array"}}},
        {"rules", Json{{"type", "array"}}},
        {"template", anyObject("")},
        {"from_terrain_set", anyObject("")},
        {"remap", anyObject("")},
        {"check", boolean("")},
        {"force", boolean("")},
        {"output", boolean("")}
    }, {"path"});
    tool.annotations.idempotent = false;
    tool.writesFiles = [](const Json& args) { return tilerulestools::boolIn(args, "output"); };
    tool.allowedWhilePlaying = true;   // previews and checks; the handler refuses writes (play_mode)
    tool.activity = ToolActivity::Edit;
    tool.handler = tilerulestools::editTileRulesTool;
    registry.addTool(std::move(tool));
}

}
