<p align="center"><img src="data/icon/radiation.png" width="128" alt="The icon of Radiation"></p>

# Radiation

**A modern map editor for Wolfenstein: Enemy Territory (2.60b) and ET: Legacy.** Build a map, give it a script and bots, compile it, play it in the game, and pack it for others, all in one program for Windows and Linux.

![The window of Radiation](docs/manual/pictures/window.png)

[Download](https://github.com/reaply2/Radiation/releases/latest) · [Features](#features) · [Screenshots](#screenshots) · [System requirements](#system-requirements) · [Compile it](#compile-it) · [Guide](docs/editor.md) · [Licence](#licence)

> **State of the project:** version 0.8.2. It is built and tested on Windows 11. The Linux version has not been used by anyone yet, so expect problems there and please report them. [docs/STATUS.md](docs/STATUS.md) says exactly what was checked and what was not.

## Download

Get it from the [Releases page](https://github.com/reaply2/Radiation/releases/latest):

| System | File |
|---|---|
| Windows 10 or 11 | `Radiation-…-setup.exe` installs without an administrator. `Radiation-…-win64.zip` only needs to be unpacked |
| Ubuntu 24.04 or newer, Debian 13 | `Radiation-…-linux-x64.deb` |
| Other 64-bit Linux with glibc 2.39 or newer | `Radiation-…-linux-x64.tar.gz`, then start `bin/radiation` in it |

The map compiler `q3map2` is included. Windows may warn about an unknown program, because the setup is not signed. The same page has the checksums.

## Features

### Build
- Rooms, blocks, doors, windows, stairs, spiral stairs, arches, curves, cylinders and fences, each with its own button. Drag them out in the map.
- Stairs get new steps when you change their size. Fences follow the ground, and can be a little uneven or have missing planks.
- Classic and Valve 220 `.map` files, as in NetRadiant-custom. **File > Map format...** converts a classic map to Valve 220 with every texture in place.
- **Mirror the map** makes the second half of a symmetrical map for the other team, as a mirror image or turned around.
- Four views or one, a grid, layers, groups, prefabs, and undo for everything.
- **Invisible** draws blocks that stop players, bullets or grenades, as you choose.

### Land and real places
- Paint and shape the ground: hills, craters, ditches, roads and tunnels. Whole landscapes with trees and plants in a few clicks.
- **World** shows the map of the Earth. Put a frame on a town, and Radiation builds its ground, streets, houses, bridges and water from OpenStreetMap. Files from QGIS work too.

### Things of the game
- Team bases, command posts, MG42 nests, supplies, roadblocks and gold as one-click sets.
- Trucks and tanks to escort, with their way, script and damage.
- Things that break, and constructions for engineers to build.

### Script without typing
- Connect nodes to say what happens and when. The text and the nodes always show the same script.
- Events and actions are checked against the source of both games, so a wrong name does not first show up in the game.
- **Test run** plays the script in the editor. Lessons and ready-made ideas help you start.

### Bots
- Waypoints, goals, routes and reactions for Omni-bot, with checks for places that bots cannot reach.

### Finish and play
- **Play** compiles the map and starts the game in it.
- **Problems** finds holes, missing textures and limits of the game, and a click goes to the place.
- **Release** writes the text for the limbo screen, makes the loading picture and the command map (also a styled one, drawn as in Counter-Strike 2), and packs one pk3 with everything it needs.
- See the compiled light, and what the game draws, inside of the editor.

### Assets
- Textures, shaders, models and sounds of your game, sorted by what they are and searchable. Import your own by dragging them in.

### For everyone
- A manual with pictures in **Help**, that works without internet, a tutorial for the first map, and lessons for scripts.
- Large text, high contrast, colours for colour-blind people, and keys like those of NetRadiant if you want them.
- AI assistants can work in the open editor through [`spline-mcp`](docs/mcp.md), if you allow it. It is off at first.

## Screenshots

The pictures use small textures and models made for this project. With your game set up, you see the textures and models of the game.

| | |
|---|---|
| ![A room with a preview of its light](docs/manual/pictures/lit.png) **A preview of the light** | ![A landscape with trees](docs/manual/pictures/landscape.png) **Landscapes with plants** |
| ![Nodes of a script](docs/manual/pictures/script-window.png) **Scripts from nodes** | ![Waypoints for bots](docs/manual/pictures/bots-waypoints.png) **Waypoints for bots** |
| ![A made-up town in the World tab](docs/manual/pictures/world.png) **Choose a real place** (here a made-up town) | ![Houses made from map data](docs/manual/pictures/real-place-street.png) **and walk through it** |
| ![The same room in four views](docs/manual/pictures/four-views.png) **Four views** | ![The Release window](docs/manual/pictures/release-window.png) **Everything for a release** |

## System requirements

| | |
|---|---|
| System | Windows 10 or 11, 64-bit, or a 64-bit Linux with X11 or Wayland |
| Graphics | A card and driver with **OpenGL 4.5** |
| Memory and processor | No lowest value was measured. The speed targets are for a processor with 6 cores, a GTX 1660, 16 GB of memory and an SSD |
| Game | Your own copy of **Wolfenstein: Enemy Territory 2.60b** or **ET: Legacy**, for its textures and models and to play the map. No files of the game are in this repository |
| Internet | Only for real places and the World tab |
| To compile maps | `q3map2`. The downloads include it. If you compile the editor yourself, see [below](#the-map-compiler) |

## Compile it

You only need this to change the editor. The [downloads](#download) are ready to use. The first time takes long, because [vcpkg](https://github.com/microsoft/vcpkg) also builds the libraries.

### Windows

1. Install [Visual Studio 2022](https://visualstudio.microsoft.com/) with **Desktop development with C++**, [CMake](https://cmake.org/download/) 3.28 or newer, and [git](https://git-scm.com/).
2. Open PowerShell and run:

```powershell
git clone https://github.com/reaply2/Radiation.git
cd Radiation
git clone https://github.com/microsoft/vcpkg.git .vcpkg
.vcpkg\bootstrap-vcpkg.bat -disableMetrics
cmake --preset windows-release
cmake --build --preset windows-release
```

3. Start `build\windows-release\bin\Radiation.exe`.

### Linux

You need GCC 13 or newer, or Clang 17 or newer, and CMake 3.28 or newer. On Ubuntu 24.04:

```sh
sudo apt install build-essential git cmake ninja-build pkg-config curl zip unzip tar python3-venv \
  autoconf autoconf-archive automake libtool libltdl-dev \
  libx11-dev libxext-dev libxft-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev libxss-dev libxtst-dev \
  libwayland-dev libxkbcommon-dev libegl1-mesa-dev libibus-1.0-dev
git clone https://github.com/reaply2/Radiation.git
cd Radiation
git clone https://github.com/microsoft/vcpkg.git .vcpkg
.vcpkg/bootstrap-vcpkg.sh -disableMetrics
cmake --preset linux-release
cmake --build --preset linux-release
./build/linux-release/bin/Radiation
```

### The map compiler

Radiation starts `q3map2` as a separate program. Use the one that comes with [NetRadiant-custom](https://github.com/Garux/netradiant-custom), or build it from that source with GCC 14 or newer. `STB` is a folder with `stb_image.h`:

```sh
cmake -S tools/q3map2 -B build/q3map2 -DCMAKE_BUILD_TYPE=Release -DNETRADIANT=<source> -DSTB=<folder>
cmake --build build/q3map2
```

### An installer

```sh
cmake --build --preset windows-release --target package_all    # or linux-release
```

It writes into `build/<preset>/packages`: on Windows an installer that needs no administrator, a `.zip` and the plain folder, on Linux a `.tar.gz` and a `.deb`. If `q3map2` was built before, it is included. Then its licence asks you to offer its source too.

## For developers

For a new release, raise the version in `CMakeLists.txt`, `vcpkg.json`, `data/places.json`, `src/app/radiation.rc` and here, write [docs/release-notes.md](docs/release-notes.md), and push to `main`. [release.yml](.github/workflows/release.yml) then builds and tests the Windows and Linux downloads and puts them on the Releases page. A version that is already there is never replaced.

```sh
cmake --preset windows-debug                   # or linux-debug
cmake --build --preset windows-debug
ctest --preset windows-debug --output-on-failure
```

Add `-DSPLINE_EDITOR=OFF` to the first command to leave out the window and build only the tools that work without a display.

| Program | What it does |
|---|---|
| `Radiation` | The editor. See [docs/editor.md](docs/editor.md) |
| `spline-mcp` | Lets an AI agent open, edit, test and benchmark. See [docs/mcp.md](docs/mcp.md) |
| `spline_bench` | Measures speed. `--check-budgets` compares with the targets in `PROMPT.md` |
| `spline_tests` | Unit tests |
| `spline_window_tests` | Tests with a hidden window. They need OpenGL 4.5 and skip themselves without it |
| `fuzz_map`, `fuzz_pk3`, `fuzz_asset`, `fuzz_sound` | Parser fuzzers, in the `windows-asan` and `linux-fuzz` presets |

The rules for working on the code are in [AGENTS.md](AGENTS.md), and the reasons behind larger decisions in [docs/adr](docs/adr).

## Licence

Radiation is free software under the [GNU General Public License](LICENSE), version 3 or later. You may use, change and share it. If you give a changed version to others, give them its source under the same licence. Other people's work is listed in [THIRD_PARTY.md](THIRD_PARTY.md).

Wolfenstein: Enemy Territory belongs to its owners. This project is not connected with id Software, Splash Damage, Activision or the ET: Legacy team.
