# Visual Effects performance

The budget of [VFX](../specs/VFX-visual-effects.md) R54 and AC13: `vfx_ref_20`, what it measures,
and how its figures are produced. R54 makes the first figures recorded the budget; none are
recorded yet.

## `vfx_ref_20`

- **Content**: 20 instances of the two reference effects (D16), 10 of
  `tools/fixtures/vfx/reference_slash.vfx` and 10 of `tools/fixtures/vfx/reference_blast.vfx`, each
  with its Sparks Particles layer, in one scene. Their start times are spread evenly over each
  effect's duration (1.5 s and 2.2 s) so that every phase (anticipation, impact, fade) is live in
  every frame. All are Live (R37), in view, looping, with Screen Effects on.
- **CPU evaluation**: the wall time of one frame of the Visual Effect system for all 20: each
  instance's clock, `vfx::evaluate` of its layers, marker crossings and the Screen requests,
  median of the frames of a steady run.
- **Draw preparation**: the wall time of turning those frames into draws for one view: the ribbon
  windows, the per-layer uniforms and ramp rows, the particle emitters' render preparation and the
  screen pass's collection.
- **Allocations**: heap allocations of the steady-state frames, which AC12 sets at 0.
- **Draws**: the draw calls the 20 instances add to the frame (R50: one per Mesh, Ribbon and
  Particles layer), as information.
- **Platforms**: desktop (the benchmark server of [particles.md](particles.md)), web (a Release
  wasm build) and one Android device, as R54 lists.

## Results

| Metric | Desktop | Web | Android | Budget |
|---|---|---|---|---|
| CPU evaluation, 20 instances, one frame | not measured yet | not measured yet | not measured yet | the first figures (R54) |
| Draw preparation, 20 instances, one view | not measured yet | not measured yet | not measured yet | the first figures (R54) |
| Heap allocations, steady-state frames | not measured yet | not measured yet | not measured yet | 0 (AC12) |
| Draw calls added | not measured yet | not measured yet | not measured yet | information |

## Not measured yet

No benchmark produces these rows yet. The particle rows come from a benchmark executable
(`je-bench-particles`, `engine/tests/core/bench/ParticlesBench.cpp`) whose JSON
`tools/perf/check_bench.py` gates against `tools/perf/bench-thresholds.json`, and from the
`particles` test project in a web build for the web rows. `vfx_ref_20` follows the same route, so
it needs no script under `tools/perf/`:

- a `je-bench-vfx` executable beside the other core benches, writing `{"bench": "je-bench-vfx",
  "results": {...}}`, with `--count-allocs` as `je-bench-particles` has;
- a `je-bench-vfx` entry in `tools/perf/bench-thresholds.json` once the first desktop figures are
  recorded;
- for web and Android, a scene of the 20 instances in a test project, run as the particle rows are.

The cost figures the editor reports for an effect (`preview_vfx`, the Checks) are estimates from a
bench table, not these measurements (R97).

`docs/perf/particles.md`'s budgets still hold with Visual Effects merged (R54): its rows are
rerun by its own benchmark, not by this one.
