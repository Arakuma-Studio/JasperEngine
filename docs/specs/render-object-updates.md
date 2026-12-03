# Render object updates in proportion to what changed

Issue #104 (10,000 moving GameObjects from Lua), the fifth round. `RenderSystem::update`'s per-object pass
("Render Objects") visits every Transform every update. For each mesh it polls its whole state: detail levels
pending, each submesh's render state, alpha mode, shadow cutout, lighting mode, texture stand-ins, then loads,
bounds, the view's matrices and bones.

## 1. Goal

A still, loaded mesh costs the main thread nothing in that pass. A moved one costs its bounds, matrices and
bones. The frame is the same.

## 2. Target for closing #104

The issue's scene as filed: 10,000 coins, each with its own Lua `onUpdate`, a shadowed directional light,
editor Play on the RTX 3080 Ti machine. It reaches 30 FPS: a main-thread frame of 33 ms or less, the mean over
300 frames of `test_many_moving_objects.py`. The bulk API (`Scene:setPositions`) reaches 60 FPS on the same
scene.

Why these numbers:
- The owner's yardstick is Unity with this scene on similar hardware: interactive rates. Assumed, not measured
  here; no Unity runs on the benchmark machine.
- 30 FPS is the lower bound of interactive.
- The per-object scripts cannot reach 60 FPS while 10,000 Lua callbacks run on one thread. They cost about
  30 ms today, 3 us a call; the last stage of #104 measures the engine's share of that.
- The bulk API has no per-object call, so its frame is the engine's own work.

## 3. Current state (measured, `test_many_moving_objects.py`, 300 frames)

- Per update and per mesh, the poll reads the MeshComponent and every Submesh: about 330 ns a mesh, cache
  misses over a large component.
  - Of that, 1.2 ms is detail levels pending and 1.9 ms is the submesh checks, for 10,000 still meshes.
- A moved mesh adds its bounds (1.0 ms for 10,000) and its view matrices (2.4 ms).
- In the editor's Play, `update` runs twice a frame: the editor's own update before the frame (gizmos), then
  the scene's. Both poll every mesh.

## 4. Requirements

- R1 With 512 objects or more, the job workers sort each Transform's object into one of three kinds.
  - Every other kind of object, a terrain, an instanced mesh, and a mesh whose state the mesh branch would act
    on (`meshStateNeedsUpdate`) go to the full branch. The state conditions are the branch's, read-only:
    - not loaded, loading, reload or variant reload asked, a failed load;
    - a texture update, an Order Independent variant building, a detail level pending;
    - the submesh's resolved queue, alpha mode, shadow cutout, shader alpha bits, lighting mode or texture
      stand-in out of date;
    - the mesh's derived transparency out of date.
  - A mesh whose state is as loaded but moved (or whose bounds or child visibility are pending) is moved only.
  - The rest need nothing.
- R2 The main thread runs the unchanged branch for the first kind.
  - A moved-only mesh gets its bounds, view matrices and bones, which is what the branch does for it.
  - A mesh that needs nothing gets only what a moved view asks of it (`updateViewDependents`).
- R3 An update that may touch every mesh checks every mesh on the main thread, as before:
  - detail levels toggled;
  - a texture made again (`rendersMayBeOutdated`);
  - a lent texture (fluids, titles);
  - fewer than 512 objects.
- R4 A script's direct write to a material is seen the same update as before (R1 polls it).
- R5 `RenderSystem::getObjectUpdateStats()` counts the meshes visited, moved only and skipped (tests).
  `JASPER_RENDER_OBJECT_SCAN=0` and `setObjectScanEnabled(false)` turn the scan off (benchmarks, tests).
- R6 No backend or platform code; jobs run on every target (a single-threaded web build runs the scan on the
  main thread).

## 5. Acceptance criteria

- AC1 (R1, R2, R5) 2,000 still boxes: 0 meshes visited once loaded, 2,000 with the scan off.
- AC2 (R2) The frame drawn right after a move is the frame drawn once everything settled, with the scan on and
  off. The moves cover a box leaving the view, a box inside it, a parent with a child, and a shadow caster.
  The moved bounds are checked the same frame. With the scan on, the five moved meshes are moved only and none
  is visited.
- AC3 (R4) A direct write of `alphaMode` and `lighting` to a loaded material reloads the mesh with the scan on.
- AC4 `test_many_moving_objects.py` before and after, per variant (per-object scripts or bulk, shadows on or
  off, still), on then off then on again in one session.

## Deviations
