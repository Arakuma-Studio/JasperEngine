# Layered PSDs as importer 1 made them

Written by the editor whose `kPsdLayerImporterVersion` was 1 (main at 3aacedd9ce), which packed a
document's layers into pages of up to 8192 px. Never write these files again with a newer editor:
`PsdLayerImportTest` checks that a project of that importer keeps its sprites.

- `project/`: a project with `assets/art/poster.psd` imported as Layers: its prefab as importer 1
  wrote it, and a scene with a Sprite per layer ("Scene <layer>") and an instance of the prefab.
  The PSD is not here (over a megabyte): the test makes it (`poster()`).
- `cache/psd/`: that document's import, `sheet.json` without its page: one page over 4096 px high.
- `hero-sheet.json`: the sheet of the test's small document (`character("Hat", false)`).
