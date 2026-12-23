# Status

Last update: 2026-12-23. Milestones 1 (Foundation), 2 (See a map), 3 (Edit a map) and 4 (Play a map) are built and tested on Windows. A room from the editor runs in ET: Legacy 2.83.2. **Linux and the original game 2.60b have never been tried.** The project is local only, without a remote repository.

## Works, checked on Windows 11 with Visual Studio 2022

- **Build:** debug, release and address sanitizer presets build without warnings, and all 132 tests pass in each. Eleven of them drive the real window while it is hidden, with a simulated mouse and keyboard, and check the map or the pixels.
- **Building** (see [editor.md](editor.md)): room, block, ramp, stairs, cylinder, cone, arch, curves, doors and windows, cut, hollow, cut out, join, corners and edges, rotate, mirror, painting, texture fit and shift with texture lock, typed sizes, copy and paste, groups. All of it is on visible buttons, in menus and in the command palette.
- **Entities:** spawn points, lights, models, sounds and all 234 classes from the source of both games, with their settings explained. Links and paths are drawn, and a path can be played.
- **Around it:** inspector, outliner with layers and sets, hide and lock, history, problem list with safe fixes, autosave and recovery, changeable shortcuts with a NetRadiant choice.
- **The tour:** with textures of the installed ET: Legacy 2.83.2, a test builds two rooms with a door between them, stairs, a spawn point and a light with the mouse. The pictures were looked at.
- **Compile** with a q3map2 that `tools/q3map2` builds from the source of netradiant-custom: presets, own presets, skipped stages, live log, cancel, clickable problems, the leak line, and the copy to the home folder of the game.
- **Play in the real game:** Play and Play here compiled the ready room, started ET: Legacy, and the player joined the team. The game ran on an invisible desktop, with its own test home folder. A picture from inside the game shows the room with textures and light. Bots joined on oasis, with the same arguments that the editor uses.
- **Assets by folder**, and what each map of the game uses.
- **spline-mcp --attach** works with a running editor: build, undo, compile, play, pictures of the map and the window, frame times. It is off until the user allows it.
- **Random mixes** of 60 building steps, eight times: all brushes stay valid, undo leads back to the exact start and redo to the exact end.
- **Assets, pictures of the map, map files:** as in milestones 1 and 2.
- **spline-mcp:** without a window, and in the open editor. `run_self_test` covers every tool. `apply_edits` has 12 new operations for building, each with a self-test.
- **Fuzzing** with the address sanitizer, two minutes each for compiler output, leak files, game logs, and assets including compiled maps, no crash. Maps, the entity list and sounds were fuzzed before and did not change.

## Not verified

- **By hand:** no person has used the new tools yet. Whether they are easy is for a person to say.
- **In the game:** nobody walked through a map by hand. Whether Play here starts exactly at the camera was only checked in the copy of the map, not in the game. Doors, sounds and other entities were not tried in the game.
- **Large maps in q3map2:** only small rooms were compiled. The presets Normal and Final were not timed on a real map.
- **Attached mode on Linux**, and whether another user is really refused on Windows.
- **Pasting into NetRadiant** and its shortcuts were not tried in NetRadiant. The shortcuts come from its source.
- **A crash of the real program:** recovery is tested with a copy left behind by a made-up program, not by ending the editor by force.
- **Sound output, OGG with a real file, a real large ET map, Intel graphics:** as in milestone 2.
- **Linux:** nothing was built or run there, so the thread sanitizer was not used either. GCC 15 on Windows compiles the files without warnings.
- **Original game:** no 2.60b install was available.
- **`SPLINE_EDITOR=OFF`** and the Tracy profiling option were not tried.

## Benchmarks

Release build, commit `4292e2b4e4d0`, AMD Ryzen 9 8945HS, 32 GB, GeForce RTX 4070 Laptop (driver 610.62), Windows 11, milliseconds. This laptop is faster than the mid-range desktop that the targets are meant for. After this commit only a message of Play here and its test changed.

With a window of 1920x1080, hidden, waiting for the graphics card after each picture (`SplineEditor --bench`). The table shows the second of three runs:

| Benchmark | Median | p95 | p99 | Samples | Target |
|---|---|---|---|---|---|
| Start until the first picture | 330 | 344 | 349 | 20 | 1500 |
| Open map L until it is on screen | 205 | 229 | 229 | 15 | 2000 |
| Fly through map L, textured | 1.0 | 2.4 | 3.0 | 1200 | 8 |
| The same with the lit preview | 0.9 | 1.2 | 1.4 | 600 | |
| The same as wireframe | 0.6 | 0.9 | 1.0 | 600 | |
| The same with four views | 1.2 | 1.5 | 2.0 | 600 | |
| Drag one brush, with the picture | 2.0 | 3.5 | 4.7 | 300 | 16 |
| Drag 1,000 brushes, with the picture | 10.2 | 13.9 | 17.1 | 200 | 16 |
| Draw a new room | 7.1 | 10.4 | 11.6 | 200 | 16 |
| Everything selected | 7.2 | 10.4 | 11.7 | 100 | 16 |
| Processor time in an idle second | 0 | 9.4 | 9.4 | 6 | 10 |

**At the limit:** the p99 of dragging 1,000 brushes was 15.2, 17.1 and 14.9 in the three runs, so it sometimes misses its target of 16. Milestone 3 did the same: 15.3, 14.6 and 16.9. The idle second was 3.1 in two runs and 9.4 in one, with a target of 10. The time goes to rebuilding shapes (1.5), the search tree (1.1) and sending meshes to the graphics card (1.8).

**Against milestone 3:** the two versions ran in turns, three times each. The medians of the middle runs are flying 0.96 before and 0.96 now, dragging 1,000 brushes 9.3 and 9.3, drawing a room 6.0 and 6.4. The runs of one version differ by up to 19%. A first comparison with the older numbers looked 10% slower, but the laptop was slower, not the program.

Without a window (`spline_bench`):

| Benchmark | Median | p95 | p99 | Samples | Target |
|---|---|---|---|---|---|
| Open map M | 65 | 69 | 70 | 30 | |
| Open map L | 106 | 112 | 115 | 30 | 2000 |
| Save map L, with verification | 140 | 149 | 149 | 20 | |
| Check map L | 31 | 36 | 36 | 20 | |
| Drag one brush, map L | 0.002 | 0.003 | 0.004 | 200 | 16 |
| Drag 1,000 brushes, map L, without drawing | 2.0 | 2.3 | 3.6 | 100 | 16 |
| Undo or redo one brush, map L | < 0.001 | < 0.001 | < 0.001 | 200 | 16 |
| Undo or redo moving all world brushes, map L | 0.09 | 0.10 | 0.10 | 100 | 16 |
| Read the list of 50,000 assets | 36 | 44 | 44 | 15 | |
| Search 50,000 assets | 1.0 | 1.6 | 2.5 | 100 | 50 |

The remaining targets need scripts or waypoints.

## Known gaps

- ASE and OBJ models and `.sps` files are not read.
- The lit preview has no shadows, spotlights or sky light. Shaders show one layer. Fog is a tint.
- Prefabs and terrain belong to milestone 7, templates for objectives to milestone 5.
- The problem list finds holes only by compiling.
- In the original game the player chooses the team by hand.
- On Linux a saved file gets default permissions, not those of the old file.

## Next

Milestone 5 in `PROMPT.md`.
