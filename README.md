# SplineEditor

A map editor for Wolfenstein: Enemy Territory (2.60b) and ET: Legacy, for Windows and Linux. You can build a map with its script and bots, compile it, play it in the game, and pack it for others. What works today is listed in [docs/STATUS.md](docs/STATUS.md).

## Build

You need CMake 3.28 or newer, git, and Visual Studio 2022 (Windows) or GCC 13+ / Clang 17+ with Ninja (Linux). Get vcpkg once, in the repository folder:

```sh
git clone https://github.com/microsoft/vcpkg.git .vcpkg
.vcpkg/bootstrap-vcpkg.sh -disableMetrics      # .vcpkg\bootstrap-vcpkg.bat on Windows
```

Then:

```sh
cmake --preset windows-debug                   # or linux-debug, windows-release, linux-release
cmake --build --preset windows-debug
ctest --preset windows-debug --output-on-failure
```

The programs end up in `build/<preset>/bin`. Add `-DSPLINE_EDITOR=OFF` to the first command to leave out the window and build only the tools that work without a display.

| Program | What it does |
|---|---|
| `SplineEditor` | The editor. See [docs/editor.md](docs/editor.md) |
| `spline-mcp` | Lets an AI agent open, edit, test and benchmark. See [docs/mcp.md](docs/mcp.md) |
| `spline_bench` | Measures speed. `--check-budgets` compares with the targets in `PROMPT.md` |
| `spline_tests` | Unit tests |
| `spline_window_tests` | Tests with a hidden window. They need OpenGL 4.5 and skip themselves without it |
| `fuzz_map`, `fuzz_pk3`, `fuzz_asset`, `fuzz_sound` | Parser fuzzers, in the `windows-asan` and `linux-fuzz` presets |

## Installer

```sh
cmake --build --preset windows-release --target package_all    # or linux-release
```

It writes into `build/<preset>/packages`. On Windows that is `SplineEditor-<version>-setup.exe`, a `.zip`, and the plain folder. The installer needs no administrator, and **Settings > Apps** takes the editor away again. On Linux it is a `.tar.gz` and a `.deb`. The map compiler is included when `build/q3map2` was built before. Then GPL-2.0 asks you to offer its source too.

## Licence

GPL-3.0-or-later. Other people's work is listed in [THIRD_PARTY.md](THIRD_PARTY.md).
