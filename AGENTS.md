# AGENTS.md: SplineEditor

SplineEditor is a modern map editor for Wolfenstein: Enemy Territory (ET 2.60b) and ET: Legacy. It is C++ with an OpenGL renderer, for Windows and Linux.

- **What to build:** `PROMPT.md` (features, milestones, acceptance tests, ET reference appendix).
- **How to work here:** this file. If the two conflict, follow this file and point out the conflict.
- **Where things stand:** `docs/STATUS.md`. Read it first every session and update it last.

## Priorities, in order

1. Never lose or corrupt a user's map, script or waypoint file.
2. Output must load and behave correctly in the real game.
3. Stay fast on large maps.
4. Be easy to use without reading a manual.
5. Add features.

## Stack

Change these only with a written decision in `docs/adr/`.

| Area | Choice |
|---|---|
| Language | C++20, no compiler extensions |
| Build | CMake presets + vcpkg manifest, pinned baseline |
| Compilers | MSVC 2022 and GCC 13+ / Clang 17+, all 64-bit |
| Window and input | SDL3 |
| Renderer | OpenGL 4.5 core, direct state access. No other graphics API |
| UI | Dear ImGui, docking branch, with our own theme and widgets |
| Audio preview | miniaudio |
| Tests / benchmarks | Catch2 / Google Benchmark |
| Profiling | Tracy, compiled out of release builds |
| Compiler for maps | `q3map2` from NetRadiant-custom, run as a separate process |

## Commands

Keep this block accurate. If a command changes, fix it in the same commit.

```sh
cmake --preset linux-debug            # or windows-debug, linux-release, windows-release
cmake --build --preset linux-debug
ctest --preset linux-debug --output-on-failure
./build/linux-release/bin/spline_bench --json out/bench.json
./build/linux-release/bin/SplineEditor --bench --json out/window.json   # needs OpenGL 4.5, shows no window
cmake --build --preset linux-release --target package_all   # the installer, in build/<preset>/packages
./build/linux-debug/bin/spline-mcp --headless --root <project>
./build/linux-debug/bin/spline-mcp --attach        # works in the open editor, see docs/mcp.md
# The names of script events and actions, from copies of the game sources. A test compares them with script.json:
./build/linux-debug/bin/spline_script_source <Enemy-Territory>/src/game <etlegacy>/src/game data/catalogue/script_source.json --check
# The pictures of the manual, after the look of the editor has changed (docs/adr/0015-manual.md):
SPLINE_MANUAL=<full path of docs/manual> ./build/windows-release/bin/spline_window_tests "[manual-pictures]"
# The map compiler, from a copy of the netradiant-custom source:
cmake -S tools/q3map2 -B build/q3map2 -DCMAKE_BUILD_TYPE=Release -DNETRADIANT=<source> -DSTB=<folder with stb_image.h> && cmake --build build/q3map2
```

Add `linux-asan` and `linux-tsan` presets. Run ASan before finishing any change to parsers, geometry, undo or threading.

## Layout

```
src/core/      math, jobs, logging, file IO, undo           (no UI, no GL)
src/vfs/       pk3 + folder search paths, asset database    (no UI, no GL)
src/map/       .map parse/write, brushes, patches, entities (no UI, no GL)
src/script/    script parser, catalogue, graph compiler     (no UI, no GL)
src/bots/      .way and .gm IO, nav generation, checks      (no UI, no GL)
src/build/     compile pipeline, packaging, game launch     (no UI, no GL)
src/render/    OpenGL renderer
src/ui/        panels, tools, node canvas
src/app/       SplineEditor executable
src/mcp/       spline-mcp executable
data/catalogue/  events, actions, entities, bot goals, per game profile (JSON)
tests/  bench/  docs/
```

The libraries marked "no UI, no GL" must build and pass tests on a machine with no display. The editor, tests, benchmarks and MCP server all call the same libraries. Never write a second implementation for the MCP server.

## Rules

### User data
- Save by writing a temporary file, flushing it, then renaming over the original. Keep rotating backups and autosaves.
- Parse → write → parse must give the same data. Keep unknown keys, comments and unsupported blocks instead of dropping them.
- If a file changed on disk since it was loaded, ask before overwriting it.
- The user's game install is **read-only**, except for the map output folder they configured. Never edit or repack stock pk3 files.
- Every edit goes through the command system so that it can be undone. That includes graph, waypoint and MCP edits.

### Correctness
- The game source is the authority, not wikis, tutorials or memory. For ET behaviour, check `etlegacy/etlegacy` and `id-Software/Enemy-Territory`, and cite file and function in a comment.
- Catalogue entries (events, actions, entities, flags) are generated or checked against that source. Never invent an event, action, key or flag.
- Tag game-specific data with its profile (`et260b`, `etlegacy`). Do not assume the two match.
- Treat every asset as hostile input: bounds-check it, limit sizes, and report an error instead of crashing. Fuzz each parser.

### Performance
- Nothing on the UI thread may block on disk, compression, compiling or search. Use the job system.
- Only the main thread touches OpenGL. Workers prepare data and the main thread uploads it.
- Redraw only when something changed. An idle editor should use almost no CPU or GPU.
- No per-frame heap allocation in viewport or canvas hot paths. No virtual call per brush face.
- Measure before and after any performance change, and put both numbers in the commit message.
- A benchmark that gets more than 10% slower blocks the change unless an ADR explains why.

### Running other programs
- Start compilers and games with an argument list. Never build a shell command string.
- Handle paths with spaces and Unicode. Stream output live, support cancel, and clean up child processes.

### MCP
- `stdout` carries protocol messages only. Send all logs to `stderr`.
- Tools only touch the project and asset folders the user has configured. No general shell or arbitrary file tool.
- Any tool that changes data is undoable and says what it changed.

### Interface
- Each action has one name, used in the menu, tooltip, command palette and docs.
- Every tool shows a short hint with its keys while it is active. All shortcuts can be changed.
- Error messages say what went wrong, where, and what to do next. Clicking one goes to the object.

## ET facts that are easy to get wrong

Details and sources are in the appendix of `PROMPT.md`.

- Map scripts are text files the **game** runs, not something NetRadiant provides. Unknown events and actions, and syntax errors, stop the map from loading.
- A script block runs one event at a time. If a second event finishes instantly, the first resumes. If the second one waits, the first is **discarded**.
- The first matching handler wins. Later duplicates never run.
- There is no if/else. `abort_if_*` ends the whole event.
- An event holds at most 195 actions, because the parser errors when the count reaches 196.
- `globalaccum` has 8 buffers in the original game and 10 in ET: Legacy.
- `attatchtotrain` really is spelled that way. Do not correct it.
- Omni-bot map scripts react to **announcement text**. Changing a `wm_announce` string can silently break the bots.
- `.way` flags are 64-bit, and packed integers end on the byte that has the high bit **set**, the reverse of the usual varint.
- Many old goal-type waypoint flags are deprecated. Goals now live in `<map>_goals.gm`.

## Licensing

- The project is GPL-3.0-or-later, so code from ET: Legacy and q3map2 may be reused. Keep the copyright headers and record the source in `THIRD_PARTY.md`.
- Never commit or bundle original game assets. Tests use small assets we made ourselves.
- NetRadiant's ET gamepack is marked proprietary. Generate entity definitions from the `QUAKED` comments in the game source instead.
- Omni-bot's licence file has no actual terms. Use it to learn file formats, and write our own code.

## Working method

1. Read `docs/STATUS.md` and the relevant part of `PROMPT.md`.
2. Work on one milestone at a time, in small steps that build and pass tests.
3. Write the test first for parsers, writers, geometry and the graph compiler.
4. Check real behaviour. Run the tool, use the MCP server, look at a screenshot.
5. Update `docs/STATUS.md` with what works, what is unverified, and what is next.

**Ask the user** before changing the stack, a file format or a milestone's scope, before adding a large dependency, or before deleting anything outside `build/` and `out/`. Settle smaller choices yourself and note them.

**Done means:** it builds without warnings on both platforms, tests pass, benchmarks are within budget, undo works, and the feature is reachable from the interface and documented. If you could not test something, such as anything needing the real game, say so plainly. Never report unverified work as working. Never weaken a test or a budget to make it pass.
