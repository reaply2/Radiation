# The editor

Start `SplineEditor.exe` (Windows) or `SplineEditor` (Linux) from `build/<preset>/bin`. You can also give it a map: `SplineEditor my.map`, or drop a `.map` file on the window.

## First start

The window "Welcome to SplineEditor" lists the games it found. Press **Use** beside yours. If yours is not there, press **Choose another folder...** and pick the folder that contains `etmain`. The window says what is wrong when a folder does not work.

Your game files are only read. You can go on without a game, but then you see no textures and models. The window is always under **File > Game folders...**, where you can also add more games, a mod, and extra folders with textures.

## Build your first room

Everything you need is on the left under **Tools**. If you have an empty map open, the middle of the window also offers the first steps.

1. Press **Room** and drag on the ground. The walls, the floor and the ceiling come with it, and the size is shown while you drag. Or press **Start with a room**, which also adds light and spawn points.
2. Press **Room** again and draw a second one beside it.
3. Press **Door** and click the wall between them. The opening goes through both walls. Drag to choose its size, for example for a window.
4. Click a texture in **Assets**, press **Paint**, and click the walls that should have it.
5. Press **Allies**, **Axis** and **Light**, and click where each should stand.
6. Save with Ctrl+S. Ctrl+Z takes back any step.

Then press the green **Play** button, or F9. The next part explains it.

You normally see into rooms from outside, because their outer sides are caulk and drawn as lines only. The button **Look into rooms** changes that.

## Play your map

**Play** (F9) saves the map, compiles it, and starts the game in it. The **Compile** panel shows how far it is, and the whole log.

- **Play here** (Ctrl+F9) starts you where the camera is, on both teams. It uses a copy called `<map>_here`. Your map stays as it is. Fly into a room first, because from outside you fall out of the map.
- **Compile only** (Shift+F9) does not start the game. **Stop** ends a running compile.
- A second Play is quicker, because the editor skips what did not change.
- Problems are listed above the log and in the **Problems** panel. A click goes to the object.
- **If the map has a hole**, a red line leads from a thing in your map to the outside. Press L to fly along it, and Shift+L to go back. Close the hole with a block, not with detail.

Under **Options** in the same panel:

| Option | Meaning |
|---|---|
| Quality | Quick look for building, Normal, or Final for a release. **Copy and change** makes your own, with the options that q3map2 gets |
| Start as | Team and class. Only ET: Legacy can do this |
| Bots | Omni-bot players. They need waypoints for the map, which most of your own maps do not have yet |
| Screen | The game's own setting stays unless you choose one. The game then remembers your choice |
| More options | Anything else for the command line of the game |
| The exact commands | What the editor runs |

The finished map goes to `etmain/maps` in the home folder of your game, such as `Documents/ETLegacy`. You can choose another one in **File > Game folders...**. The editor warns you when a pk3 file there hides your new map.

### The compiler

The editor needs `q3map2`. It looks in the game settings, then in its own folder, then in `build/q3map2`. If you have NetRadiant-custom, choose its `q3map2.exe` in **File > Game folders... > Programs and more folders**. Or build it from a copy of the netradiant-custom source:

```sh
cmake -S tools/q3map2 -B build/q3map2 -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DNETRADIANT=<source folder> -DSTB=<folder with stb_image.h>
cmake --build build/q3map2
```

## Tools

Each tool shows what the mouse does in the bar at the bottom, and its settings above the map. After one use you are back at **Select**. Hold Shift to go on with the same tool.

| Tool | Key | What it does |
|---|---|---|
| Select | Q | Click a thing, then drag it. Arrows move it in one direction, also up and down. White dots resize it. Shift+drag makes a copy. Shift+click selects one side |
| Rotate | R | Drag a ring. Ctrl turns freely |
| Room | O | Drag on the ground |
| Block | B | Drag on the ground |
| Door | H | Click a wall, or drag an opening |
| Stairs, Ramp | | Drag in the direction that goes up |
| Cylinder, Cone, Arch, Curve | | Drag on the ground. Curve makes pipes, corners and smooth sheets |
| Paint | U | Click a side. Alt+click takes the texture from a side |
| Corners | P | Drag corners, edges or sides. On a curve, its points |
| Cut | C | Draw a line across a brush, then press Enter or choose the part to keep |
| Hollow, Cut out, Join | | Make a selected block hollow, cut its shape out of what it touches, or make one brush of several |
| Path | | Click point after point. Trains and vehicles follow it |
| More things... | E | All other entities, with a search |

A click instead of a drag makes a thing of a standard size. While you drag you can type a number for an exact size or distance. Ctrl leaves the grid, and Escape cancels.

A right click on something shows what you can do with it. In the 3D view that is a short click. Holding the button looks around.

## Changing things

- **Inspector** (right): place and size as numbers, and all settings of an entity with an explanation, taken from the source of the games. Settings that name another entity, a model or a sound have a list to choose from. For surfaces it has shift, scale, turn, fit and a picture of how the texture lies.
- **Outliner:** all objects with search, hide and lock. **Layers** and **Sets** are beside it. A set remembers a selection under a name. Hidden things are only hidden in the editor, and the game still has them.
- **History:** every step. Click one to go back to it.
- **Connect** (Ctrl+K): select a trigger, then Ctrl+click a door, and connect them. A line shows it in the map.
- **Copy and paste** use the text of `.map` files, so they also work between this editor and a text editor.

## After a crash

A copy of unsaved work is written one minute after your last change. You can change the time under **Edit > Preferences**. After a crash the editor offers the copy at the next start. Your own file never changes until you save.

## Moving around

| View | Do this | What happens |
|---|---|---|
| 3D | Hold the right button | Look around. W A S D fly, Q and E go down and up, Shift is faster, the wheel changes the speed |
| 3D | Middle button | Moves sideways |
| 3D | Alt and left button | Turns around the selection |
| 3D | Wheel | Forward and back |
| Flat | Right or middle button | Moves the view |
| Flat | Wheel | Zooms around the mouse |
| All | Click | Selects. Another click in the same place goes one deeper |
| All | Ctrl+click | Adds to the selection or takes away from it |

The bar at the bottom always shows what the mouse can do at that place.

## Keys

| Key | Command |
|---|---|
| Ctrl+P | Command palette: find any command by name |
| Ctrl+N, Ctrl+O, Ctrl+S, Ctrl+Shift+S | New map, Open map, Save map, Save map as |
| Ctrl+Z, Ctrl+Y | Undo, Redo |
| Ctrl+X, Ctrl+C, Ctrl+V, Ctrl+D, Del | Cut, Copy, Paste, Duplicate, Delete |
| Arrows, Page Up, Page Down | Move the selection by one grid step |
| Ctrl+A, Ctrl+I | Select all, Invert selection |
| Ctrl+G, Ctrl+Shift+G | Group, Ungroup |
| Ctrl+H, Ctrl+Shift+H, Shift+H | Hide, Hide everything else, Show everything |
| 1 to 5 | Textured, Lit preview, Wireframe, Flat colours, Overdraw |
| V | One view or four |
| G, [ and ] | Grid on or off, smaller, larger |
| T, I | Show or hide tool surfaces such as caulk and clip, look into rooms |
| F, Home | Look at the selection, look at the whole map |
| F9, Ctrl+F9, Shift+F9 | Play, Play here, Compile only |
| L, Shift+L | Follow the leak line, go back on it |
| Esc | Stops the drag, then the tool, then the selection |
| F5 | Reload game files |

Keys without Ctrl work while the mouse was last used in the map. Change all of them under **Edit > Keyboard shortcuts...**. Under **Edit > Preferences...** you can choose the keys of NetRadiant instead.

## Assets

The **Assets** panel shows textures, shaders, models and sounds. Search looks at names and at your own tags. On the left you choose a folder, sorted as in the game files, and above it a map of the game such as goldrush. The list then shows only what that map uses. "The open map" and "Favourites" narrow it too. Click something to see which file it comes from, and which other files it hides. A click on a sound plays it.

A click on a texture makes it the current one for building and painting. A double click puts it on everything that is selected. You can also drag it onto a surface. Drag a model or a sound into the map to place it. All of this can be undone.

The editor notices when files in the game folders change, and loads them again.

## Problems

The **Problems** panel lists what is wrong with the map, and textures and models that are missing. A click goes to the place. **Fix** solves simple problems for you, such as two brushes in the same place, and Undo takes it back. In the 3D view a missing texture is a pink checkerboard. A tool surface without a picture has a plain colour.

## What the pictures do not show

- **Lit preview** uses the 32 nearest light entities, without shadows, spotlights or light from the sky. Compile the map to see the real light.
- **Shaders** show one picture with its transparency, movement and sky. Several layers over each other are not mixed.
- **Fog** is a plain tint.
- **Models** in ASE and OBJ format are not read yet. They appear as boxes.

## Your settings

They are in `%APPDATA%\SplineEditor` on Windows and `~/.local/share/SplineEditor` on Linux, with the thumbnails beside them. `--data-dir <folder>` uses another place. `spline-mcp --config <that folder>/profiles.json` uses the same games.

## Without a window

`SplineEditor --help` lists the options for pictures and measurements, such as:

```sh
SplineEditor my.map --game "C:/Games/ET" --screenshot out/my.png --view lit
SplineEditor --bench --json out/window.json
```

`SplineEditor --serve <name>` runs without a window for `spline-mcp --attach --attach-name <name>`.

All of them need a graphics driver with OpenGL 4.5, but show nothing on the screen.
