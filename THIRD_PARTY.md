# Third-party work

## Libraries

Versions are pinned by the vcpkg baseline in `vcpkg.json`. vcpkg downloads them, and nothing is copied into this repository.

| Library | Licence | Used in |
|---|---|---|
| libdeflate | MIT | all programs that read pk3 files |
| nlohmann/json | MIT | `spline-mcp`, `spline_bench` |
| Google Benchmark | Apache-2.0 | `spline_bench`, `spline-mcp` |
| Catch2 | BSL-1.0 | tests only |
| Tracy | BSD-3-Clause | profiling builds only, never in a release |

## Sources we read

No code was copied. These sources were read to learn how the games and tools behave, and comments in the code name the file and function.

| Source | Licence | What for |
|---|---|---|
| etlegacy/etlegacy | GPL-3.0-or-later | file search order, script rules, limits |
| id-Software/Enemy-Territory | GPL-3.0-or-later with additional terms | the same for the original game |
| Garux/netradiant-custom | GPL and BSD parts | `.map` format, q3map2 tokenizer and limits |
| jswigart/omni-bot | no clear terms | waypoint file format only |
