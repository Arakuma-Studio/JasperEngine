// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Level checks (docs/specs/S106-level-design.md R123, R128, R129, §6.7): what check_level, the
// "Check Level" button of the Level, Level World and Grid Inspectors and the final flow tests
// report about a scene, a Level World, a Level or a Grid. Each rule gives findings, each PASS, WARN
// or FAIL; the worst is the verdict. Reads only: nothing here writes the scene or the project.
//
// Rules, in their run (and result) order:
//   references  a `required` script property left unset, a reference to a GameObject that no longer
//               exists (FAIL); a reference into another scene (WARN)
//   fields      an enum name its list lacks, a number outside min/max (FAIL)
//   bounds      an object, a value or a tile outside its Level's rectangle; an object whose cell holds
//               a `solid` value (WARN)
//   coverage    a Rule layer's cells with a value no rule drew a tile for, and the tile ids its rules
//               name that its tileset lacks (WARN)
//   collision   a Values layer whose table has colliding values (solid, one way) and no Tilemap
//               Collider 2D with source Values (FAIL)
//   seams       neighbouring Levels whose touching edge cells disagree on `solid` (WARN)
//   limits      more instances of a prefab in a Level (in the scene outside every Level) than its
//               placement block's maxPerLevel (FAIL)
//   reachable   only when asked for by name (§6.7): each target `start` cannot reach under
//               `movement`, with the nearest cell it reaches (always WARN: the model is an
//               approximation)
//
// Determinism (R129): findings come in rule order, then in the scene's hierarchy order (cells in row
// order from the bottom); a finding's id is made of its rule, kind and GameObject paths, so the same
// problem keeps its id from run to run and while other findings come and go.
//
// Main thread (ECS, the project's pools).

#include "ecs/Entity.h"
#include "math/Vector3.h"
#include "pixelart/PixelProblem.h"
#include "tilemap/TileTypes.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace jasperengine {
    class Scene;
}

namespace jasperengine::editor {
    class Project;
}

namespace jasperengine::editor::levelcheck {

    enum class Status { Pass, Warn, Fail };
    // "PASS", "WARN", "FAIL"
    const char* statusName(Status status);

    // every rule id in run order; the default set is all of them but "reachable"
    const std::vector<std::string>& ruleIds();
    bool isRule(const std::string& id);

    // ---- §6.7: the reachable model on a grid of cells, pure

    enum class MovementMode { Platformer, TopDown };
    // "platformer", "top_down"; false for any other name
    bool movementModeFromName(const std::string& name, MovementMode& out);

    struct Movement {
        MovementMode mode = MovementMode::Platformer;
        int jumpHeight = 3;      // rows up
        int jumpDistance = 4;    // columns across
    };

    // what a cell is to the model: blocked (a solid value), a one-way platform, or open
    enum class ReachCell : uint8_t { Open, Solid, OneWay };

    // the cells the model reads, inside `area`; every cell outside it is Open, and the search never
    // leaves it
    struct ReachMap {
        CellRect area;
        std::vector<ReachCell> cells;     // row by row from area.minY, x ascending

        explicit ReachMap(CellRect area = {});
        ReachCell at(CellCoord cell) const;
        void set(CellCoord cell, ReachCell kind);
        bool blocked(CellCoord cell) const { return at(cell) == ReachCell::Solid; }
        // platformer: not blocked, and the cell below it is solid or a one-way platform
        bool standable(CellCoord cell) const;
    };

    struct Reach {
        CellRect area;
        std::vector<uint8_t> reached;     // per cell of area, as ReachMap::cells
        // where the search began: the start cell, or (platformer) the standable cell it falls to;
        // none when the start is blocked, outside the area or falls out of it
        std::optional<CellCoord> start;

        bool has(CellCoord cell) const;
    };

    // Top-down: a 4-neighbour flood over cells that are not blocked. Platformer: from a standable
    // cell an agent walks to a horizontally adjacent standable cell, and jumps or drops to a
    // standable cell at most jumpDistance columns away and at most jumpHeight rows up (any number
    // down) when the column above the start, up to the higher of the two rows plus one, and that row
    // from the start column to the target column hold no blocked cell
    Reach reachFrom(const ReachMap& map, const Movement& movement, CellCoord start);
    // whether a target counts as reached: its cell is reached, or (platformer) a reached standable
    // cell lies at most jumpHeight rows below it in its column with nothing blocked between
    bool targetReached(const ReachMap& map, const Movement& movement, const Reach& reach, CellCoord target);
    // the reached cell nearest to `target` (squared distance, then row, then column); none when
    // nothing was reached
    std::optional<CellCoord> nearestReached(const Reach& reach, CellCoord target);

    // ---- the checks on a scene

    struct Finding {
        std::string id;                    // stable: "<rule>/<kind>/<GameObject path>[...]"
        std::string rule;
        std::string kind;                  // "required_unset", "no_tile_for_value", ...
        Status status = Status::Warn;
        Entity entity = NULL_ENTITY;       // the GameObject it is about (an object, a layer, a Level)
        std::string property;              // references and fields: "Enemy.door", "Enemy.waypoints[2]"
        Entity layer = NULL_ENTITY;        // the layer (or Grid) whose cells `cells` are
        std::vector<CellCoord> cells;      // at most Options::cellLimit, row order from the bottom
        uint64_t cellCount = 0;            // all of them
        Entity otherLayer = NULL_ENTITY;   // seams: the neighbouring Level's layer and its cells
        std::vector<CellCoord> otherCells;
        std::optional<CellCoord> nearest;  // reachable: the nearest cell reached
        std::string message;
        std::string fix;
    };

    struct RuleSummary {
        std::string rule;
        Status status = Status::Pass;
        size_t findings = 0;
    };

    enum class ScopeKind { Scene, LevelWorld, Level, Grid };
    // "scene", "level_world", "level", "grid"
    const char* scopeKindName(ScopeKind kind);

    struct Options {
        // a Level World, a Level or a Grid; NULL_ENTITY: the whole scene
        Entity scope = NULL_ENTITY;
        // the rules to run; empty: every rule but "reachable"
        std::vector<std::string> rules;
        // reachable (§6.7)
        Movement movement;
        Entity start = NULL_ENTITY;        // NULL_ENTITY: the object whose name or prefab is "Player"
        std::vector<Entity> targets;       // empty: every placed object of the start's Grid but the start
        size_t cellLimit = 64;             // cells listed per finding
    };

    struct Result {
        // R124: unknown_level (the scope is no Level World, Level or Grid), invalid_value (a rule
        // id, movement), unresolved_reference (no start); `findings` are empty then
        pixelart::PixelProblem error;
        ScopeKind scopeKind = ScopeKind::Scene;
        Status verdict = Status::Pass;
        std::vector<RuleSummary> rules;    // the rules that ran, in run order
        std::vector<Finding> findings;
        // the reachable rule's start and its cell, when it ran
        Entity start = NULL_ENTITY;
        std::optional<CellCoord> startCell;

        bool ok() const { return error.empty(); }
        size_t count(Status status) const;
        // the worst finding (the first FAIL, else the first WARN); null when every rule passed
        const Finding* worst() const;
    };

    // What a check of an edit to `edited` (a Grid, a layer or an object) covers: the Level holding it,
    // else its Grid, else itself (the hint other tools give, R127)
    Entity checkScopeOf(Scene* scene, Entity edited);
    // The world box of cells of the Grid at or above `layer` (a click on a finding frames it); false
    // without a Grid or cells
    bool cellsWorldBounds(Scene* scene, Entity layer, const std::vector<CellCoord>& cells, Vector3& min, Vector3& max);

    // The checks on a loaded scene of the project. Updates world transforms first (as a frame would)
    // so a scene edited this frame reads its current positions
    Result run(Project* project, uint32_t sceneId, const Options& options);

}
