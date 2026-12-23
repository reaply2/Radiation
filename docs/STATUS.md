# Status

Last update: 2026-12-23. Milestones 1 (Foundation) and 2 (See a map) are built and tested on Windows. **Linux has never been tried.** The project is local only, without a remote repository.

## Works, checked on Windows 11 with Visual Studio 2022

- **Build:** debug, release and address sanitizer presets build without warnings, and all 83 tests pass in each. Three of them drive the real window while it is hidden: they click, press keys and check pixels.
- **The editor** (see [editor.md](editor.md)): first start that finds the installed games, docking panels, command palette, changeable shortcuts, open and save with recent maps, undo, a question before unsaved work or a file changed by another program is lost.
- **Pictures of the map:** textured, lit preview, wireframe, flat and overdraw, one 3D view or four views, grid, see-through and masked textures, sky, tool surfaces, MD3 and MDC models, outlines of the selection.
- **Assets:** search, tags, favourites, "in this map", thumbnails kept on disk, where a file comes from and what it hides, sound preview, dragging into the map, a list of missing files that jumps to their use, and a reload when files change. Tried read-only on an installed ET: Legacy 2.83.2: 7,839 files and 2,264 shaders.
- **Core, map files, edits:** as in milestone 1. An unedited map is written back byte for byte, and random edit sessions undo back to the exact original.
- **spline-mcp:** headless, 19 tools. Nothing new in this milestone. Tools that look at the window belong to milestone 4.
- **Fuzzing** with the address sanitizer, no crash: three minutes each for pictures, scripts and models, and for sounds, started from real game files, and 2.5 minutes for maps.

## Not verified

- **By hand:** flying, dragging from the asset browser and the file dialogs were not used by a person. Tests cover clicks, keys and the result of a drop, but not the drag itself. The visible window was only started and closed.
- **Sound output:** decoding is tested, but nothing was played through the speakers.
- **OGG:** the installed game has no OGG file, so it was never tried with a real one, and the fuzzer had only WAV files to start from.
- **A real, large ET map:** none was available. Drawing was checked with a small room that uses real textures, and speed with generated maps whose textures do not exist in the game.
- **Other graphics cards:** only the NVIDIA card was used, not the AMD one in the same laptop, and no Intel card.
- **Linux:** nothing was built or run there, so the thread sanitizer was not used either. GCC 15 on Windows compiles the changed files without warnings.
- **The real game and q3map2:** no map from this program was compiled or loaded in either game.
- **Original game:** its search order follows the source and is tested with made-up files, not with a real 2.60b install.
- **`SPLINE_EDITOR=OFF`** and the Tracy profiling option were not tried.

## Benchmarks

Release build, commit `76a605720a8d`, AMD Ryzen 9 8945HS, 32 GB, GeForce RTX 4070 Laptop (driver 610.62), Windows 11, milliseconds. This laptop is faster than the mid-range desktop that the targets are meant for.

With a window of 1920x1080, hidden, waiting for the graphics card after each picture (`SplineEditor --bench`):

| Benchmark | Median | p95 | p99 | Samples | Target |
|---|---|---|---|---|---|
| Start until the first picture | 393 | 404 | 408 | 20 | 1500 |
| Open map L until it is on screen | 234 | 250 | 250 | 15 | 2000 |
| Fly through map L, textured | 2.2 | 3.0 | 3.4 | 1200 | 8 |
| The same with the lit preview | 2.4 | 4.3 | 4.8 | 600 | |
| The same as wireframe | 2.1 | 2.9 | 3.2 | 600 | |
| The same with four views | 2.3 | 3.0 | 3.5 | 600 | |
| Drag one brush, with the picture | 3.5 | 4.7 | 5.5 | 300 | 16 |
| Drag 1,000 brushes, with the picture | 10.9 | 13.5 | 14.2 | 200 | 16 |
| Processor time in an idle second | 0 | 3.1 | 3.1 | 6 | 10 |

Start times are without a game folder. The files of the game load after the window is there.

Without a window (`spline_bench`):

| Benchmark | Median | p95 | p99 | Samples | Target |
|---|---|---|---|---|---|
| Open map M | 87 | 96 | 102 | 30 | |
| Open map L | 141 | 148 | 155 | 30 | 2000 |
| Save map L, with verification | 199 | 209 | 211 | 20 | |
| Check map L | 35 | 40 | 41 | 20 | |
| Drag one brush, map L | 0.002 | 0.004 | 0.008 | 200 | 16 |
| Drag 1,000 brushes, map L, without drawing | 2.6 | 3.8 | 4.3 | 100 | 16 |
| Undo or redo one brush, map L | < 0.001 | < 0.001 | < 0.001 | 200 | 16 |
| Undo or redo moving all world brushes, map L | 0.12 | 0.18 | 0.22 | 100 | 16 |
| Read the list of 50,000 assets | 56 | 72 | 72 | 15 | |
| Search 50,000 assets | 1.8 | 3.9 | 4.5 | 100 | 50 |

The remaining targets need scripts or waypoints.

## Known gaps

- ASE and OBJ models and `.sps` files are not read, and the asset browser has no prefabs. Prefabs need the tools of milestone 3.
- The lit preview has no shadows, spotlights or sky light. Shaders show one layer. Fog is a tint. Lightmaps need the compiled map of milestone 7.
- The inspector only shows values. Changing them belongs to milestone 3.
- Moving a brush does not keep its texture in place. Texture lock is part of milestone 3.
- Edits cannot create, rename or delete layers.
- On Linux a saved file gets default permissions, not those of the old file.
- `data/catalogue/` does not exist yet. It belongs to milestone 5.

## Next

Milestone 3 in `PROMPT.md`.
