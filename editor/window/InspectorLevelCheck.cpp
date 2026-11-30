// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// Check Level in the Inspector (docs/specs/S104-level-design.md R123, R128): a button on the Level,
// Level World and Grid Inspectors runs check_level's default rules (tilemap/LevelCheck.h) on that
// GameObject and lists the findings in the Console, one line each; a click on a line selects the
// GameObject it is about, and frames its cells in the Scene view when it names cells.

#include "InspectorWindow.h"

#include "App.h"
#include "Backend.h"
#include "Out.h"
#include "component/GridComponent.h"
#include "component/Transform.h"
#include "external/IconsFontAwesome6.h"
#include "math/AABB.h"
#include "mcp/McpRefs.h"
#include "tilemap/LevelCheck.h"
#include "tilemap/TileGridLayout.h"
#include "util/UIProbe.h"
#include "window/ConsoleWindow.h"
#include "window/SceneWindow.h"

#include "imgui.h"

#include <algorithm>
#include <limits>
#include <map>
#include <string>
#include <vector>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    constexpr const char* kLevelCheckPrefix = "Check Level ";

    // what a finding's Console line goes to
    struct LevelCheckTarget {
        uint32_t sceneId = 0;
        Entity entity = NULL_ENTITY;
        Entity layer = NULL_ENTITY;
        std::vector<CellCoord> cells;
    };

    // the last check's findings by id: a click on an older line of the same finding still works
    std::map<std::string, LevelCheckTarget>& levelCheckTargets() {
        static std::map<std::string, LevelCheckTarget> targets;
        return targets;
    }

    // the world box of cells of the Grid at or above `layer`
    bool levelCheckCellBounds(Scene* scene, Entity layer, const std::vector<CellCoord>& cells, AABB& out) {
        Entity grid = layer;
        while (grid != NULL_ENTITY && !scene->findComponent<GridComponent>(grid)) {
            const Transform* transform = scene->findComponent<Transform>(grid);
            grid = transform ? transform->parent : NULL_ENTITY;
        }
        const Transform* transform = grid != NULL_ENTITY ? scene->findComponent<Transform>(grid) : nullptr;
        if (!transform || cells.empty()) return false;
        const TileGridSpec spec = gridSpecOf(scene->getComponent<GridComponent>(grid));
        Vector3 low(std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max());
        Vector3 high(-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max());
        for (const CellCoord& cell : cells) {
            TilePoint min, max;
            tilegrid::cellBounds(spec, cell, min, max);
            for (const TilePoint& corner : {min, max}) {
                float local[3] = {0.0f, 0.0f, 0.0f};
                tilegrid::planeToLocal(spec, corner, local);
                const Vector3 world = transform->modelMatrix * Vector3(local[0], local[1], local[2]);
                low = Vector3(std::min(low.x, world.x), std::min(low.y, world.y), std::min(low.z, world.z));
                high = Vector3(std::max(high.x, world.x), std::max(high.y, world.y), std::max(high.z, world.z));
            }
        }
        out = AABB(low, high);
        return true;
    }

    void levelCheckShow(const std::string& message) {
        // "Check Level [FAIL] <id>: <message>"
        const size_t open = message.find("] ");
        const size_t colon = open == std::string::npos ? std::string::npos : message.find(": ", open + 2);
        if (colon == std::string::npos) return;
        const std::string id = message.substr(open + 2, colon - open - 2);
        auto it = levelCheckTargets().find(id);
        if (it == levelCheckTargets().end()) return;
        const LevelCheckTarget& target = it->second;
        editor::Project* project = editor::Backend::getApp().getProject();
        editor::SceneProject* sceneProject = project ? project->getScene(target.sceneId) : nullptr;
        if (!sceneProject || !sceneProject->scene) return;
        Scene* scene = sceneProject->scene;
        const Entity select = target.entity != NULL_ENTITY ? target.entity : target.layer;
        if (select == NULL_ENTITY || !scene->isEntityCreated(select)) return;
        project->setSelectedEntity(target.sceneId, select);
        editor::SceneWindow* sceneWindow = editor::Backend::getApp().getSceneWindow();
        if (!sceneWindow) return;
        AABB bounds;
        if (target.layer != NULL_ENTITY && scene->isEntityCreated(target.layer) && levelCheckCellBounds(scene, target.layer, target.cells, bounds))
            sceneWindow->frameBounds(target.sceneId, bounds);
        else
            sceneWindow->frameEntities(target.sceneId, target.sceneId, {select});
    }

    void levelCheckRun(editor::Project* project, editor::SceneProject* sceneProject, Entity entity) {
        namespace lc = editor::levelcheck;
        lc::Options options;
        options.scope = entity;
        const lc::Result result = lc::run(project, sceneProject->id, options);
        static bool registered = false;
        if (!registered) {
            editor::ConsoleWindow::setMessageAction(kLevelCheckPrefix, levelCheckShow);
            registered = true;
        }
        const std::string where = "\"" + editor::mcp::McpRefs::entityPath(sceneProject, entity) + "\"";
        if (!result.ok()) {
            Out::error(std::string(kLevelCheckPrefix) + where + ": " + result.error.message + " (" + result.error.fix + ")");
            return;
        }
        levelCheckTargets().clear();
        for (const lc::Finding& finding : result.findings) {
            levelCheckTargets()[finding.id] = LevelCheckTarget{sceneProject->id, finding.entity, finding.layer, finding.cells};
            const std::string line = std::string(kLevelCheckPrefix) + "[" + lc::statusName(finding.status) + "] " + finding.id + ": " + finding.message +
                                     " (fix: " + finding.fix + ")";
            if (finding.status == lc::Status::Fail) Out::error(line);
            else Out::warning(line);
        }
        std::string rules;
        for (const lc::RuleSummary& rule : result.rules) rules += (rules.empty() ? "" : ", ") + rule.rule + " " + lc::statusName(rule.status);
        const std::string summary = std::string(kLevelCheckPrefix) + where + ": " + lc::statusName(result.verdict) + ", " +
                                    std::to_string(result.count(lc::Status::Fail)) + " FAIL, " + std::to_string(result.count(lc::Status::Warn)) +
                                    " WARN (" + rules + ")";
        if (result.verdict == lc::Status::Pass) Out::success(summary);
        else Out::info(summary);
        if (editor::ConsoleWindow* console = Out::getConsoleWindow()) console->requestFocus();
    }

}

void editor::InspectorWindow::drawLevelCheckButton(SceneProject* sceneProject, const std::vector<Entity>& entities) {
    if (entities.size() != 1 || !sceneProject || !sceneProject->scene) return;
    if (ImGui::Button(ICON_FA_LIST_CHECK " Check Level")) levelCheckRun(project, sceneProject, entities[0]);
    UIProbe::item("level.check_level");
    ImGui::SetItemTooltip("Runs the level checks (references, fields, bounds, coverage, collision, seams, limits) and lists the findings in the Console");
}

void editor::InspectorWindow::drawLevelComponent(ComponentType cpType, SceneProject* sceneProject, std::vector<Entity> entities) {
    drawDefaultComponent(cpType, sceneProject, entities);
    drawLevelCheckButton(sceneProject, entities);
}

void editor::InspectorWindow::drawLevelWorldComponent(ComponentType cpType, SceneProject* sceneProject, std::vector<Entity> entities) {
    drawDefaultComponent(cpType, sceneProject, entities);
    drawLevelCheckButton(sceneProject, entities);
}
