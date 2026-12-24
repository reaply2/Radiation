# Status

Last update: 2026-12-23. Milestones 1 (Foundation), 2 (See a map), 3 (Edit a map), 4 (Play a map), 5 (Script a map) and 6 (Bots) are built and tested on Windows. A room from the editor, and a map with all ready-made objectives and their script, run in ET: Legacy 2.83.2. **Linux and the original game 2.60b have never been tried.** The project is local only, without a remote repository.

## Works, checked on Windows 11 with Visual Studio 2022

- **Build:** debug, release and address sanitizer presets build without warnings, and the 177 tests pass in debug and release. The address sanitizer ran 176 of them, and after the last changes only those for building and bots. The one that needs the scripts of the real game was only run in debug. Seventeen of them drive the real window while it is hidden, with a simulated mouse and keyboard, and check the map or the pixels.
- **Building** (see [editor.md](editor.md)): room, block, ramp, stairs, cylinder, cone, arch, curves, doors and windows, cut, hollow, cut out, join, corners and edges, rotate, mirror, painting, texture fit and shift with texture lock, typed sizes, copy and paste, groups. All of it is on visible buttons, in menus and in the command palette.
- **Entities:** spawn points, lights, models, sounds and all 234 classes from the source of both games, with their settings explained. Links and paths are drawn, and a path can be played.
- **Around it:** inspector, outliner with layers and sets, hide and lock, history, problem list with safe fixes, autosave and recovery, changeable shortcuts with a NetRadiant choice.
- **Faces:** sides can be selected one by one or by sweeping, pushed, and textured. The arrows can be grabbed from any distance.
- **Scripts** (see [editor.md](editor.md) and [ADR 10](adr/0010-script-graph.md)): a node graph with search in plain words, settings with explanations and pickers, flow nodes, named numbers, functions, text view, test run with breakpoints and a time line, problems, separate undo, saving with the map, crash copies, and a bar when another program changed the file.
- **The list of script events and actions** has 17 events and 94 actions for the original game, and 18 and 86 for ET: Legacy. The names come from the source of both. A test fails when one has no description, no example that passes the checks, or cannot be compiled.
- **Real scripts:** 59 map scripts, from the installed game and the game sources, keep every byte when they are opened and saved, also through the graph.
- **Ready-made objectives:** match rules, wall, documents, bridge, command post, flag, vehicle. Unit tests check them for both games and both attackers.
- **Objectives in the real game:** a dedicated ET: Legacy 2.83.2 server without a window ran a compiled map with all seven for 40 seconds, without script errors. The script log shows the wall falling, the flag changing hands, the truck driving to both stops, the Allies winning, and the next round starting. A test script started these events, not players.
- **The tour:** with textures of the installed ET: Legacy 2.83.2, a test builds two rooms with a door between them, stairs, a spawn point and a light with the mouse. The pictures were looked at.
- **Bots** (see [editor.md](editor.md#bots) and [ADR 11](adr/0011-bots.md)): waypoints from the map, the Waypoints tool, goals, reactions to announcements, routes, checks, versions 8 and 9, a table for spreadsheets, undo, saving with the map and crash copies. Play installs a copy of Omni-bot outside of the game folder.
- **Real bot files:** all 1,101 waypoint files (945,239 points) of Omni-bot 0.92 are the same after writing them as version 8, version 9 and table. All 902 goal files keep every byte, and 1,134 scripts are not touched.
- **Bots in the real game:** eight bots of Omni-bot 0.92 played on a hidden ET: Legacy 2.83.2 server, on small maps with generated waypoints and suggested goals. They fought, carried the documents to the end, planted dynamite at the wall, and the other team defused it.
- **Fuzzing of bot files** with the address sanitizer, two and a half minutes, no crash.
- **Compile** with a q3map2 that `tools/q3map2` builds from the source of netradiant-custom: presets, own presets, skipped stages, live log, cancel, clickable problems, the leak line, and the copy to the home folder of the game.
- **Play in the real game:** Play and Play here compiled the ready room, started ET: Legacy, and the player joined the team. The game ran on an invisible desktop, with its own test home folder. A picture from inside the game shows the room with textures and light. Bots joined on oasis, with the same arguments that the editor uses.
- **Assets by folder**, and what each map of the game uses.
- **spline-mcp --attach** works with a running editor: build, undo, compile, play, pictures of the map and the window, frame times. It is off until the user allows it.
- **Random mixes** of 60 building steps, eight times: all brushes stay valid, undo leads back to the exact start and redo to the exact end.
- **Assets, pictures of the map, map files:** as in milestones 1 and 2.
- **spline-mcp:** without a window, and in the open editor. `run_self_test` covers every tool. Five tools for scripts and four for bots work in both ways.
- **Fuzzing of scripts and graph files** with the address sanitizer, four minutes in two runs, no crash.
- **Fuzzing** with the address sanitizer, two minutes each for compiler output, leak files, game logs, and assets including compiled maps, no crash. Maps, the entity list and sounds were fuzzed before and did not change.

## Not verified

- **Bots:** no bot was seen to blow the wall up completely, because the Axis bots defused the dynamite each time. Building, checkpoints, vehicles, routes, and reactions to announcements were not seen in the game. Waypoints for water, ladders and jumps were only tested in our own maps. Nobody has looked at how well bots play on a large map.
- **By hand:** no person has used the new tools yet. Whether they are easy is for a person to say.
- **Objectives with players:** bots planted dynamite and carried documents, but nobody built the bridge or the command post, or walked beside the truck. Messages, sounds and the command map were not seen.
- **Live view of the script of a running game** does not exist. The plan calls it optional.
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

Release build, the new rows are from milestone 6 and the others from milestone 5, AMD Ryzen 9 8945HS, 32 GB, GeForce RTX 4070 Laptop (driver 610.62), Windows 11, milliseconds. This laptop is faster than the mid-range desktop that the targets are meant for.

With a window of 1920x1080, hidden, waiting for the graphics card after each picture (`SplineEditor --bench`). The table shows the second of three runs:

| Benchmark | Median | p99 | Samples | Target |
|---|---|---|---|---|
| Start until the first picture | 326 | 342 | 20 | 1500 |
| Open map L until it is on screen | 206 | 230 | 15 | 2000 |
| Fly through map L, textured | 1.1 | 2.9 | 1200 | 8 |
| The same with the lit preview | 1.0 | 2.7 | 600 | |
| The same as wireframe | 0.7 | 1.1 | 600 | |
| The same with four views | 1.2 | 2.6 | 600 | |
| Drag one brush, with the picture | 2.0 | 4.1 | 300 | 16 |
| Drag 1,000 brushes, with the picture | 9.1 | 14.4 | 200 | 16 |
| Draw a new room | 6.7 | 11.6 | 200 | 16 |
| Everything selected | 8.6 | 14.3 | 100 | 16 |
| Processor time in an idle second | 0 | 6.2 | 6 | 10 |
| Move over a script with 2,000 nodes | 1.1 | 3.5 | 400 | 8 |
| The same, so far away that all nodes show | 0.8 | 1.3 | 400 | 8 |
| Drag 20 nodes of it | 1.9 | 3.3 | 300 | 8 |
| Fly over map L with 10,000 waypoints | 0.7 | 3.9 | 600 | 8 |
| Move one of them (on battery) | 7.5 | 12.5 | 200 | 16 |

**At the limit:** in earlier runs of the same build, the p99 of dragging 1,000 brushes was once 16.4, over its target of 16, and the idle second once 12.5, over its target of 10. Milestone 4 did the same (16.6 and 18.7 in two of three runs today).

**Against milestone 5:** the two versions ran in turns, three times each, first plugged in and then on battery. Plugged in, the medians are flying 0.92 before and 0.84 now, dragging 1,000 brushes 8.9 and 8.9, drawing a room 6.3 and 4.7, everything selected 8.5 and 8.1. In one series on battery dragging one brush seemed 15% slower (4.9 and 5.6). Three more pairs in the other order gave 1.9 and 1.9, so that was noise.

**On battery** everything takes about twice as long. Dragging 1,000 brushes is then over its target of 16, with 18 in both versions and a p99 of 25.

Without a window (`spline_bench`):

| Benchmark | Median | p99 | Samples | Target |
|---|---|---|---|---|
| Open map M | 66 | 78 | 30 | |
| Open map L | 110 | 135 | 30 | 2000 |
| Save map L, with verification | 157 | 192 | 20 | |
| Check map L | 32 | 42 | 20 | |
| Drag 1,000 brushes, map L, without drawing | 2.0 | 3.7 | 100 | 16 |
| Undo or redo moving all world brushes, map L | 0.09 | 0.12 | 100 | 16 |
| Read the list of 50,000 assets | 38 | 43 | 15 | |
| Search 50,000 assets | 1.0 | 2.4 | 100 | 50 |
| Turn a graph with 2,000 nodes into a script | 2.0 | 3.0 | 200 | 50 |
| Find its problems | 1.9 | 2.8 | 100 | |
| Read script and graph file | 7.4 | 12.1 | 100 | |
| Test run of one minute | 0.1 | 0.4 | 50 | |
| Make waypoints for map M with a ground of 16,384 units | 568 | 599 | 5 | 10000 |
| Check 10,000 waypoints | 11 | 15 | 20 | |

Saving map L was 140 in milestone 4. Three runs now gave 167, 157 and 143. That code did not change, and it depends on the disk.


## Known gaps

- ASE and OBJ models and `.sps` files are not read.
- The lit preview has no shadows, spotlights or sky light. Shaders show one layer. Fog is a tint.
- Prefabs and terrain belong to milestone 7.
- A wall that an earlier version made has health 0, and bots leave it alone. Generating waypoints says so.
- Bots in the original game were never tried, because no install was there. The editor looks for Omni-bot in the same places.
- The vehicle has no health and cannot be damaged or repaired, unlike the tanks of the stock maps.
- The server of ET: Legacy 2.83.2 sometimes crashes (signal 11) while it restarts a map a moment after starting. It did so in 2 of 11 starts with the stock map goldrush in the same setup, so the cause is not in our maps.
- The problem list finds holes only by compiling.
- In the original game the player chooses the team by hand.
- On Linux a saved file gets default permissions, not those of the old file.

## Next

Milestone 7 in `PROMPT.md`.
