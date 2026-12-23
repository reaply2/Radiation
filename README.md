# SplineEditor

A map editor for Wolfenstein: Enemy Territory (2.60b) and ET: Legacy, for Windows and Linux. It is at an early stage: there is no window yet. What works today is listed in [docs/STATUS.md](docs/STATUS.md).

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

The programs end up in `build/<preset>/bin`.

| Program | What it does |
|---|---|
| `spline-mcp` | Lets an AI agent open, edit, test and benchmark. See [docs/mcp.md](docs/mcp.md) |
| `spline_bench` | Measures speed. `--check-budgets` compares with the targets in `PROMPT.md` |
| `spline_tests` | Unit tests |
| `fuzz_map`, `fuzz_pk3` | Parser fuzzers, in the `windows-asan` and `linux-fuzz` presets |

## Licence

GPL-3.0-or-later. Other people's work is listed in [THIRD_PARTY.md](THIRD_PARTY.md).
