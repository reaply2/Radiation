# Status

Last update: 2026-12-23. Milestones 1 (Foundation), 2 (See a map) and 3 (Edit a map) are built and tested on Windows. **Linux has never been tried, and no map from this program was compiled or loaded in the game.** The project is local only, without a remote repository.

## Works, checked on Windows 11 with Visual Studio 2022

- **Build:** debug, release and address sanitizer presets build without warnings, and all 118 tests pass in each. Nine of them drive the real window while it is hidden, with a simulated mouse and keyboard, and check the map or the pixels.
- **Building** (see [editor.md](editor.md)): room, block, ramp, stairs, cylinder, cone, arch, curves, doors and windows, cut, hollow, cut out, join, corners and edges, rotate, mirror, painting, texture fit and shift with texture lock, typed sizes, copy and paste, groups. All of it is on visible buttons, in menus and in the command palette.
- **Entities:** spawn points, lights, models, sounds and all 234 classes from the source of both games, with their settings explained. Links and paths are drawn, and a path can be played.
- **Around it:** inspector, outliner with layers and sets, hide and lock, history, problem list with safe fixes, autosave and recovery, changeable shortcuts with a NetRadiant choice.
- **The tour:** with textures of the installed ET: Legacy 2.83.2, a test builds two rooms with a door between them, stairs, a spawn point and a light with the mouse. The pictures were looked at.
- **Random mixes** of 60 building steps, eight times: all brushes stay valid, undo leads back to the exact start and redo to the exact end.
- **Assets, pictures of the map, map files:** as in milestones 1 and 2.
- **spline-mcp:** headless, 19 tools. `apply_edits` has 12 new operations for building, each with a self-test.
- **Fuzzing** with the address sanitizer, two minutes each for maps and the entity list, no crash. Pictures, models and sounds were fuzzed in milestone 2 and did not change.

## Not verified

- **By hand:** no person has used the new tools yet. Whether they are easy is for a person to say.
- **The real game and q3map2:** nothing was compiled or loaded. Whether rooms are tight and entities behave is unknown until milestone 4.
- **Pasting into NetRadiant** and its shortcuts were not tried in NetRadiant. The shortcuts come from its source.
- **A crash of the real program:** recovery is tested with a copy left behind by a made-up program, not by ending the editor by force.
- **Sound output, OGG with a real file, a real large ET map, Intel graphics:** as in milestone 2.
- **Linux:** nothing was built or run there, so the thread sanitizer was not used either. GCC 15 on Windows compiles the files without warnings.
- **Original game:** no 2.60b install was available.
- **`SPLINE_EDITOR=OFF`** and the Tracy profiling option were not tried.

## Benchmarks

Release build, commit `79a04f94cfef`, AMD Ryzen 9 8945HS, 32 GB, GeForce RTX 4070 Laptop (driver 610.62), Windows 11, milliseconds. This laptop is faster than the mid-range desktop that the targets are meant for. Many numbers are lower than in milestone 2 without a reason in the code, so the laptop itself was faster this time.

With a window of 1920x1080, hidden, waiting for the graphics card after each picture (`SplineEditor --bench`). The table shows the second of three runs:

| Benchmark | Median | p95 | p99 | Samples | Target |
|---|---|---|---|---|---|
| Start until the first picture | 310 | 317 | 320 | 20 | 1500 |
| Open map L until it is on screen | 206 | 224 | 224 | 15 | 2000 |
| Fly through map L, textured | 0.9 | 2.4 | 3.1 | 1200 | 8 |
| The same with the lit preview | 0.9 | 1.1 | 1.3 | 600 | |
| The same as wireframe | 0.6 | 0.8 | 0.9 | 600 | |
| The same with four views | 1.1 | 1.4 | 1.7 | 600 | |
| Drag one brush, with the picture | 2.3 | 3.5 | 4.2 | 300 | 16 |
| Drag 1,000 brushes, with the picture | 9.3 | 13.4 | 14.6 | 200 | 16 |
| Draw a new room (new) | 6.3 | 9.6 | 10.0 | 200 | 16 |
| Everything selected (new) | 9.7 | 13.5 | 15.8 | 100 | 16 |
| Processor time in an idle second | 0 | 3.1 | 3.1 | 6 | 10 |

**At the limit:** the p99 of dragging 1,000 brushes was 13.6, 14.6 and 16.2 in the three runs, so it sometimes misses its target of 16. The time goes to rebuilding shapes (1.5), the search tree (1.1) and sending meshes to the graphics card (1.8).

Without a window (`spline_bench`):

| Benchmark | Median | p95 | p99 | Samples | Target |
|---|---|---|---|---|---|
| Open map M | 64 | 71 | 76 | 30 | |
| Open map L | 106 | 117 | 122 | 30 | 2000 |
| Save map L, with verification | 149 | 161 | 167 | 20 | |
| Check map L | 30 | 33 | 34 | 20 | |
| Drag one brush, map L | 0.002 | 0.002 | 0.003 | 200 | 16 |
| Drag 1,000 brushes, map L, without drawing | 2.0 | 2.4 | 2.5 | 100 | 16 |
| Undo or redo one brush, map L | < 0.001 | < 0.001 | < 0.001 | 200 | 16 |
| Undo or redo moving all world brushes, map L | 0.09 | 0.10 | 0.11 | 100 | 16 |
| Read the list of 50,000 assets | 37 | 49 | 49 | 15 | |
| Search 50,000 assets | 1.0 | 1.4 | 1.6 | 100 | 50 |

The remaining targets need scripts or waypoints.

## Known gaps

- ASE and OBJ models and `.sps` files are not read.
- The lit preview has no shadows, spotlights or sky light. Shaders show one layer. Fog is a tint.
- Prefabs and terrain belong to milestone 7, templates for objectives to milestone 5.
- The problem list cannot find leaks before the compiler of milestone 4 runs.
- On Linux a saved file gets default permissions, not those of the old file.

## Next

Milestone 4 in `PROMPT.md`.
