# Third-party work

## Libraries

Versions are pinned by the vcpkg baseline in `vcpkg.json`. vcpkg downloads them, and nothing is copied into this repository.

| Library | Licence | Used in |
|---|---|---|
| libdeflate | MIT | all programs that read pk3 files |
| nlohmann/json | MIT | `spline-mcp`, `spline_bench` |
| Google Benchmark | Apache-2.0 | `spline_bench`, `spline-mcp` |
| Catch2 | BSL-1.0 | tests only |
| Dear ImGui (docking) | MIT | `Radiation` |
| SDL3 | Zlib | `Radiation` |
| stb_image, stb_image_write, stb_vorbis | MIT or public domain | all programs that read pictures and sounds |
| miniaudio | MIT-0 or public domain | `Radiation` |
| opengl-registry (`glcorearb.h`) | MIT | `Radiation` |
| Tracy | BSD-3-Clause | profiling builds only, never in a release |

## Files in this repository

| File | Licence | Source |
|---|---|---|
| `data/fonts/Roboto-Medium.ttf` | Apache-2.0 | Google Fonts, copied from the Dear ImGui repository. The licence text is beside it |
| `data/catalogue/entities.json` | GPL-3.0-or-later | Made by `tools/make_catalogue.cpp` from the `QUAKED` comments in the source of id-Software/Enemy-Territory and etlegacy/etlegacy. It holds text of those comments |
| `data/catalogue/script_source.json` | GPL-3.0-or-later | Made by `tools/read_script_source.cpp` from `g_script.c` and `g_script_actions.c` of id-Software/Enemy-Territory and etlegacy/etlegacy. It holds names and words that the game compares with |
| `data/catalogue/script.json` | GPL-3.0-or-later | Our own descriptions of these events and actions |

## Built from source, not in this repository

| Program | Licence | How it is used |
|---|---|---|
| q3map2 from Garux/netradiant-custom | GPL-2.0-or-later, with BSD parts | `tools/q3map2` builds it from a copy that you provide. It runs as a separate program. The installer contains it when it was built. Whoever gives that installer away must offer this source as well. The Releases page has it as `q3map2-source.tar.gz`. `tools/q3map2/CMakeLists.txt` moves one call in a copy of `bsp.cpp`. The replacements in `tools/q3map2/shim` are our own |
| Assimp and Crunch, part of the same source | BSD-3-Clause, Zlib | Linked into that q3map2 |

## Sources we read

No code was copied. These sources were read to learn how the games and tools behave, and comments in the code name the file and function.

| Source | Licence | What for |
|---|---|---|
| etlegacy/etlegacy | GPL-3.0-or-later | file search order, script rules, limits, shaders, models, sky |
| id-Software/Enemy-Territory | GPL-3.0-or-later with additional terms | the same for the original game |
| Garux/netradiant-custom | GPL and BSD parts | `.map` format, q3map2 tokenizer and limits, texture coordinates, light rules |
| jswigart/omni-bot | no clear terms | waypoint file format only |

## Data that users get while they work

Nothing of it is in this repository. The window **Real place** gets it when the user asks for a place, from the addresses in `data/places.json`.

| Data | Licence | What for |
|---|---|---|
| OpenStreetMap, through Nominatim and Overpass | ODbL 1.0. Maps made of it must name "OpenStreetMap contributors" | Buildings, streets, water, trees |
| Map pictures of OpenStreetMap, `tile.openstreetmap.org` | ODbL 1.0 for the data. The credit is on the map | World tab |
| EOxCloudless 2017 (Sentinel-2) by EOX | CC BY 4.0. The credit is on the map | World tab, satellite |
| Terrain Tiles (Mapzen, Tilezen joerd) on Amazon | Several open licences, see `docs/attribution.md` of tilezen/joerd | Heights |
