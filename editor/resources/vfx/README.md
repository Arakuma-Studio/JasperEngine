# Visual Effects library files

The built-in library of the Visual Effect Designer and `list_vfx_library`
(docs/specs/VFX-visual-effects.md R21, R22, R80-R86). Every file here is embedded in the editor at
build time; `editor/vfx/VfxLibrary.cpp` is the only reader. The same formats are read from the
project library (`<project>/EditorSettings/VfxLibrary/<folder>/`) and the user library
(`<config dir>/vfx-library/<folder>/`). `looks/` holds post-processing presets
(`editor/PostProcessingPresets.cpp` reads them) and is not part of this library.

## The `library` block

Every file carries one, as `.vfx` Starters do:

```json
"library": {"id": "shockwave", "name": {"en": "Shockwave", "ja": "衝撃波"},
            "tags": ["impact", "ring"], "synonyms": ["blast ring"],
            "provenance": {"source": "vfx-lab", "file": "js/presets.js", "commit": "336b3a5", "license": "MIT"}}
```

- `id`: Starters and Kits `<family>/<slug>` (`blast/sun_burst`, `kit/impact`); the other kinds a
  flat slug (`shockwave`, `toon_fire`, `fire`, `blood`). Without one, the file name is the id.
  Project and user items are `project/<file name>` and `user/<file name>` whatever they say.
- `provenance` is required on built-ins (AC34). No name, tag, synonym or id may hold a term of
  `denied_terms.txt` or of `tools/titleart/denied_terms.txt`.

## One file per item, by folder

- `layer-presets/<slug>.json` (R21):
  `{"format": "jasperengine.vfx.layerPreset", "version": 1, "library": {...}, "layer": {...}, "gradients": {...}}`.
  `layer` is one layer object as in a `.vfx` (`type`, `duration`, `placement`, the field values);
  its `name` is the library name, `order` is ignored, `start` is a number or `{"at": "<marker>"}`
  (kept when the effect has that marker), and `placement.path` is replaced by the effect's active
  path when added. `gradients` (optional) holds the roles the layer names; they are added when the
  effect lacks them.
- `surface-styles/<slug>.json` (R22):
  `{"format": "jasperengine.vfx.surfaceStyle", "version": 1, "library": {...}, "values": {...}}`.
  `values` holds Surface-group fields (`pattern`, `tiling`, `scroll`, `contrast`, `skew`,
  `distortion`, `distortionTiling`, `distortionScroll`, `cutoff`, `fill`, `softness`, `edgeBoost`,
  `edgeWidth`, `core`, `coreThreshold`, `bands`, `gradientSource`, `additive`, `intensity`,
  `gradient`). Applying a style sets them and resets the other Surface fields to their defaults,
  except `gradient` (kept when the style has none), `patternTexture` and `softIntersection`.
- `gradients/<slug>.json` (R86):
  `{"format": "jasperengine.vfx.gradient", "version": 1, "library": {...}, "gradient": {"colorKeys": [[t, r, g, b], ...], "alphaKeys": [[t, a], ...]}}`
  (`math/CurveJson.h`'s gradient form, sRGB-encoded colours).
- `color-schemes/<slug>.json` (R85):
  `{"format": "jasperengine.vfx.colorScheme", "version": 1, "library": {...}, "hue": 355, "saturation": 0.85}`.
  `hue` in degrees; `saturation` (0 to 1) is the target weighted mean HSL saturation.
- `kits/<slug>.vfx` (R82): a `.vfx` document with a `library` member that also names its slots,
  `"slots": {"marker": "impact", "path": "swing", "role": "main"}` (each optional; else the
  document's first marker, path and role). `use` maps them onto the open effect.
- `starters/<slug>.vfx` (R80): a `.vfx` document with a `library` member.

Every file must read clean: an unknown member, a value of the wrong type or out of range is a load
problem, and the item is left out (`VfxLibrary.BuiltinsReadClean` fails).

## `denied_terms.txt`

One term per line, `#` starts a comment; matched as whole words, case-insensitive (a term with
non-ASCII characters as a substring). It holds the reference tool's product name and its starter
names, which ours must not reuse.
