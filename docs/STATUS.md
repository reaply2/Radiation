# Status

Last update: 2026-12-23. Milestone 1 (Foundation) is built and tested on Windows. **Linux and CI have never run.**

## Works, checked on Windows 11 with Visual Studio 2022

- **Build:** debug, release and address sanitizer presets build without warnings, and all 52 tests pass in each.
- **Core:** jobs with cancel and progress, undo history with a memory limit, logging, saves that survive a crash at any stage, five rotating backups, and a refusal to replace a file that changed on disk.
- **Asset files:** pk3 archives and folders in the search order of each game, search, and checks for missing textures and models. Tried read-only on an installed ET: Legacy 2.83.2: 7,778 files and 2,264 shaders.
- **Maps:** all three brush formats, patches, layers, comments and unknown blocks. An unedited map is written back byte for byte. The 19 maps in the NetRadiant-custom source pass `roundtrip_file`.
- **Edits:** entities, keys, boxes, brushes, move, texture, layer, delete. Each is one undo step, and random edit sessions undo back to the exact original file.
- **spline-mcp:** headless, 19 tools, protocol 2026-07-28 and the older handshake. `run_self_test` passes: 12 passed, 0 failed, 16 skipped because they belong to later milestones.
- **Fuzzing:** five minutes for each parser with the address sanitizer, no crash. The pk3 fuzzer is slow (about 80 runs a second), because it goes through a file.

## Not verified

- **Linux:** nothing was built or run there. GCC 15 on Windows compiles every file without warnings, except the fuzzers and the Linux-only parts of `platform.cpp` and `file_io.cpp`.
- **CI:** `.github/workflows/ci.yml` has never run, because there is no remote repository.
- **Thread sanitizer:** exists only on Linux, so the job system was not checked with it.
- **The real game and q3map2:** no map from this program was compiled or loaded in either game.
- **Original game:** its search order follows the source and is tested with made-up files, not with a real 2.60b install.
- **MCP clients:** tried with our own test client only.
- **Tracy:** the profiling build option was not tried.

## Benchmarks

Release build, commit `a0e4f7b6a689`, AMD Ryzen 9 8945HS, 32 GB, Windows 11, milliseconds. This laptop is faster than the mid-range desktop that the targets are meant for.

| Benchmark | Median | p95 | p99 | Samples | Target |
|---|---|---|---|---|---|
| Open map M | 121 | 147 | 153 | 30 | |
| Open map L | 247 | 272 | 284 | 30 | 2000 |
| Save map L, with verification | 297 | 389 | 423 | 20 | |
| Check map L | 63 | 69 | 75 | 20 | |
| Drag one brush, map L | 0.004 | 0.005 | 0.007 | 200 | 16 |
| Drag 1,000 brushes, map L, without drawing | 4.7 | 7.0 | 9.5 | 100 | 16 for the whole frame |
| Undo or redo one brush, map L | < 0.001 | < 0.001 | < 0.001 | 200 | 16 |
| Undo or redo moving all world brushes, map L | 0.18 | 0.22 | 0.26 | 100 | 16 |
| Read the list of 50,000 assets | 77 | 91 | 91 | 15 | |
| Search 50,000 assets | 2.1 | 3.5 | 4.6 | 100 | 50 |

The other targets need a window, scripts or waypoints, so they cannot be measured yet.

## Known gaps

- Moving a brush does not keep its texture in place. Texture lock is part of milestone 3.
- Edits cannot create, rename or delete layers.
- On Linux a saved file gets default permissions, not those of the old file.
- `data/catalogue/` does not exist yet. It belongs to milestone 5.

## Next

1. Run the Linux presets and CI, and fix what they show.
2. Milestone 2 in `PROMPT.md`.
