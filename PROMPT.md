# Build SplineEditor

You are the lead engineer on **SplineEditor**, a modern map editor for Wolfenstein: Enemy Territory (ET 2.60b) and ET: Legacy. It should replace NetRadiant for ET mappers: as capable, much easier to learn, and fast on large maps. It runs on Windows and Linux, is written in C++, and renders with OpenGL.

Read `AGENTS.md` before anything else and follow it throughout. It holds the stack, the rules and the definition of done. This file says what to build.

## The one workflow that matters most

A mapper who has never used the editor can do this without a manual:

1. Point SplineEditor at their game folder.
2. Block out a room, texture it, and add spawns and an objective.
3. Wire up the objective in the node graph.
4. Generate bot waypoints.
5. Press **Play** and be standing in the map, with bots, in ET: Legacy.

Test every design decision against that path.

## How to start

1. Create the repository skeleton, build presets, CI for both platforms, and `docs/STATUS.md`.
2. Shallow-clone these outside the repository for reference: `etlegacy/etlegacy`, `id-Software/Enemy-Territory`, `Garux/netradiant-custom`, `jswigart/omni-bot` (use both the `master` and `stable` branches).
3. Check the appendix below against that source and correct anything that has changed.
4. Post a short plan for Milestone 1, then start building. Do not wait for approval unless something in this brief is contradictory.

Work through the milestones in order. At the end of each one, stop and report what works, what you could not verify, and the benchmark results.

---

## Features

### 1. Game folders and assets

- A first-run screen where the user picks their game folder. Detect common install locations and offer them. Check the choice by looking for `etmain/pak0.pk3`, and explain clearly what is wrong if it is missing.
- Support several **game profiles**, such as original ET and ET: Legacy. Each has a base path, home path, mod folder, executable, compiler and Omni-bot path. Allow extra asset folders.
- Read pk3 files and loose folders with the same priority order the game uses. Show which file each asset came from and which one it overrides.
- One asset browser for textures, shaders, models, sounds and prefabs. It needs instant search, tags, favourites, "used in this map", and drag into the viewport.
- Load thumbnails in the background and cache them on disk. Never freeze on a large asset library.
- Formats: `.shader`, TGA, JPG, PNG; MD3, MDC, ASE, OBJ; WAV and OGG; `.sps` speaker scripts. Preview sounds with volume and range shown in 3D.
- Watch folders and hot-reload changed textures, shaders and models.
- Show missing assets clearly, with a list that jumps to each use.

### 2. Map editing

- Load and save ET `.map` files with brushes, `patchDef2` patches, `brushDef` brush primitives and entities. Maps must still open in NetRadiant.
- Tools: create, move, rotate, scale, clip, hollow, CSG subtract and merge; vertex, edge and face editing; patch editing including caps, bevels, cylinders and thickening; terrain sculpting and texture blending.
- Texture tools: fit, align, lock, copy and paste across faces, and a UV view.
- One 3D view by default, with optional 2D views and a four-way layout. Use a direct-manipulation gizmo with snapping, typed numeric input and live dimensions.
- Entity inspector built from entity definitions, with the right control for each key: colour picker, target picker, model picker, angle dial, spawnflag checkboxes. Raw keys always stay editable.
- Draw target links between entities. Edit ET spline paths (`path_corner_2`, `info_train_spline_main` and control points) directly as curves with a moving preview.
- Layers, groups, hide, lock, selection sets, prefabs with live links, and a searchable outliner.
- Full undo history shown as a list. Autosave and crash recovery.
- A command palette that finds every action, plus shortcut presets for "SplineEditor" and "NetRadiant".
- A live problem list: leaks, microbrushes, invalid brushes, missing targets, missing spawns, engine limits. Provide one-click fixes where the fix is safe.
- Starter templates for common ET objectives: dynamite objective, document steal, tank escort, command post, constructible bridge, capturable spawn flag. Each includes entities, script graph and bot goals.

### 3. Renderer

- OpenGL 4.5 core. Provide textured, lit preview, wireframe, flat, lightmap and overdraw modes.
- Preview ET shaders usefully: blending, alpha test, `tcMod`, sky, fog, cull and `qer_*` editor directives.
- Load the compiled BSP to show real lightmaps, portals, vis clusters and the leak line over the editable map.
- Batch by material, use multi-draw indirect and persistent buffers, cull with a BVH, and rebuild only what changed.
- Pick by ray-casting on the CPU. Draw outlines and grids cleanly at any zoom.
- Log driver and capability details. If OpenGL 4.5 is missing, show a clear message instead of crashing.

### 4. Node graph scripting

ET map scripts are text files (`maps/<map>.script`) that the game runs. NetRadiant has no scripting system of its own, so the target here is **everything the game can do**: every event and every action in the appendix, for the active game profile.

**Easy**
- Right-click an entity and choose "Add script". Create nodes by dragging a wire into empty space, which opens a list of nodes that fit.
- Search by plain words. "When dynamite is planted" finds `dynamited`. Show the plain name with the script name beside it.
- Pick entities, sounds, splines and shaders with pickers, or by clicking them in the viewport.
- Every node explains itself: what it does, its arguments, an example, and which profiles support it.

**Powerful**
- Event nodes, action nodes, comments, reroute points, groups, reusable subgraphs with parameters, and variables.
- Named variables that map onto `accum` and `globalaccum` buffers. Allocate them automatically, show how many are left, and report when they run out.
- Friendly flow nodes (Branch, Sequence, Wait, Random, Counter, Gate, Loop) that compile to real script. The language has no if/else, so these become helper `trigger` handlers with reserved names. Respect the event interruption rules in the appendix, and warn when a construct can be cut short.
- Any script the game accepts can be expressed. Unknown or mod-specific actions become a raw-text node, never an error or silent loss.

**Trustworthy**
- Split view of graph and generated script, highlighting matching parts in both.
- Import existing `.script` files into a tidy graph. Importing then exporting without edits must behave the same in game and keep comments. Store node positions in a separate sidecar file, so the script works without it.
- If the script was edited outside the editor, detect it and offer to merge.
- Live checks: missing entities or sounds, wrong arguments, unreachable or duplicate handlers, too many actions, handlers that never fire, and features the active profile lacks.
- A **simulator** that steps through the graph: fire any event, watch variables, scrub time, set breakpoints. It must follow the real interruption rules. Label it as a simulation of script logic, not of the game.
- Optional live debugging using the game's `g_scriptDebug 1` console output to highlight nodes as they run.

### 5. Omni-bot waypoints

- Load and save `.way` files, reading versions 7, 8 and 9. **Write version 8 by default**, since every waypoint file shipped with Omni-bot uses it, and offer version 9. Read and write the `.way.csv` text format too.
- Edit waypoints in the same viewport with the same tools and undo as everything else: add, move, connect one-way or both ways, split, merge, set radius and facing, multi-select, mirror, and paint flags with a brush.
- **Generate a first pass** from the map: find walkable surfaces using the player's real size, place points, connect them, and mark jumps, drops, ladders, doors, crouch spaces and water. The result is normal waypoints that can be edited. Regenerating an area keeps hand-made points.
- Suggest goals from map entities (dynamite, build, steal, flags, mounted guns, health and ammo cabinets, mines, sniping and camping spots), and let the user accept, adjust or add their own. Write them to `<map>_goals.gm`.
- Create the map script `<map>.gm` with event handlers, goal availability and routes. Preserve hand-written code when regenerating.
- **Connect it to the script graph.** Omni-bot reacts to the text of announcements, so when a graph node announces "Allies have breached the wall", let the user pick that event for bots to react to. When the text changes, update the bot script or warn.
- Preview routes for each team and class, and for each map state, such as before and after a bridge is built. Colour by travel cost and show unreachable goals.
- Checks: disconnected areas, one-way traps, points inside solids, links through walls, goals no team can reach, radii that overlap walls, and use of deprecated flags.

### 6. Compile and play

- One **Play** button and one shortcut. It saves, compiles, writes the script and bot files, and launches the game straight into the map.
- Run `q3map2` in stages: BSP, VIS, light. Presets: **Quick look**, **Normal**, **Final**, and custom. Show the exact commands and let advanced users edit them.
- Skip stages when nothing relevant changed. A script-only or waypoint-only edit should not recompile geometry, and an entity-only edit can use `-onlyents` when that is safe.
- Live progress, readable log, cancel. Turn errors and leaks into clickable items that take you to the spot.
- Launch options per profile:
  - ET: Legacy and original ET, on Windows and Linux.
  - Windowed or full screen, resolution, extra arguments, team, class, start at the camera position, number of bots.
- "Play here" starts at the current camera position. Implement it using a temporary copy of the map, never by changing the user's file.
- Warn before launching if a file in the home folder would override the one just built.
- **Package** creates a release pk3 with only the needed files, including the arena file, command map, level shot, script, sounds and bot files. Report anything missing, and exclude stock assets.

### 7. MCP server for testing and benchmarking

Build `spline-mcp`, a separate executable that lets an AI agent check that SplineEditor really works. You will use it yourself while developing.

- Speak MCP over stdio. Target protocol revision **2026-07-28**, which is stateless: there is no `initialize` handshake, each request carries its version and capabilities in `_meta`, and clients probe with `server/discover`. Also answer the older `initialize` handshake (2025-11-25) so existing clients work. Check the current spec before coding. The official Tier 1 SDKs do not include C++, so compare the community C++ libraries against a small implementation of your own and record the choice in an ADR.
- Two modes: **headless**, which loads the core libraries directly with no display, and **attached**, which talks to a running editor over a local socket or named pipe that only the same user can open.
- Since the protocol keeps no session, tools take and return explicit `document_id` and `job_id` values. Long tasks return a job that can be polled and cancelled.
- Return structured results with an output schema. Mark read-only and destructive tools with annotations.

| Group | Tools |
|---|---|
| Info | `get_capabilities`, `get_status`, `list_profiles`, `validate_assets` |
| Documents | `open_map`, `create_map`, `save_map`, `query_map`, `apply_edits`, `undo`, `redo` |
| Script | `list_script_nodes`, `import_script`, `compile_graph`, `validate_script`, `simulate_event` |
| Bots | `load_waypoints`, `generate_waypoints`, `validate_waypoints`, `find_route` |
| Build | `compile_map`, `launch_game`, `get_job`, `cancel_job` |
| Verify | `run_self_test`, `roundtrip_file`, `take_screenshot`, `compare_screenshot`, `list_editor_actions`, `invoke_editor_action` |
| Benchmark | `run_benchmark`, `list_benchmarks`, `compare_benchmarks`, `capture_frame_stats` |

- `run_self_test` exercises **every** tool in the editor at least once and reports pass, fail or skipped with a reason. A new editor tool without a self-test fails CI.
- Benchmark results include median, 95th and 99th percentile, sample count, hardware, driver, build type and commit. `compare_benchmarks` refuses to compare results from different machines or build types unless forced.
- `launch_game` only starts the executables set in a game profile, and is off until the user turns it on.
- Provide a ready-to-paste client configuration and a short guide in `docs/mcp.md`.

---

## Performance targets

Measure these in release builds on a mid-range desktop (6-core CPU, GTX 1660 class GPU, 16 GB RAM, SSD) at 1920×1080. They are starting targets. Record the first real measurements and propose changes if one proves unrealistic, but do not quietly lower them.

Generate the test maps in code so they can be shared: **S** has 1,000 brushes, **M** 10,000, and **L** 16,000 brushes with 1,000 patches and 1,500 entities. The game allows 16,384 brushes, so L is close to the largest map that can exist.

| Measure | Target |
|---|---|
| Start to usable window, warm | under 1.5 s |
| Open map L | under 2 s |
| Frame time, map L, 99th percentile while flying | under 8 ms |
| Drag one brush, input to updated geometry | under 16 ms |
| Drag 1,000 selected brushes, frame time | under 16 ms |
| Undo or redo one edit on map L | under 16 ms |
| Search 50,000 assets | under 50 ms |
| Script graph with 2,000 nodes, frame time | under 8 ms |
| Compile that graph to script | under 50 ms |
| Show 10,000 waypoints with links, frame time | under 8 ms |
| Generate waypoints for map M | under 10 s, cancellable |
| Idle CPU use | under 1% of one core |

---

## Milestones

Each one ends with something usable, and with tests and benchmarks in CI.

1. **Foundation.** Build system, CI, math, jobs, logging, undo, pk3 file system, `.map` read and write with round-trip tests and fuzzing, a headless `spline-mcp` with file, self-test and benchmark tools.
2. **See a map.** Window, theme, docking, renderer, textures and shaders, first-run game folder setup, asset browser, camera, picking.
3. **Edit a map.** Brush, patch, entity and texture tools, gizmos, inspector, outliner, command palette, autosave, problem list.
4. **Play a map.** Compile pipeline, log parsing, leak display, launching both games, the Play button. Attached MCP mode and screenshots.
5. **Script a map.** Catalogue, parser, graph editor, compiler, import, checks, simulator, objective templates.
6. **Bots.** Waypoint reading, writing and editing, generation, goals, bot scripts, route preview, links to script events.
7. **Polish and release.** Terrain, prefabs, BSP overlays, live script debugging, packaging, tutorial, accessibility pass, installers for both platforms.

### Acceptance tests

- Every `.map`, `.script` and `.way` file in the test set survives load → save → load unchanged in meaning.
- Every event and action in the appendix has a node, documentation and a compile test. CI fails if the catalogue and the game source differ.
- A generated test map with an objective, script and waypoints compiles, and loads in ET: Legacy without script errors. Where the game cannot run in CI, keep a written manual checklist and mark the result as unverified until someone runs it.
- A crash during save never loses the previous good file.
- `run_self_test` passes on Windows and Linux.
- All performance targets are measured and reported.

## Not in scope for version 1

macOS, other games, multi-user editing, writing our own BSP, VIS or light compiler, editing compiled BSP files, and Lua mod scripting.

---

# Appendix: ET reference

Moved to [docs/et-reference.md](docs/et-reference.md) after it was checked against the game source, as the brief asked.
