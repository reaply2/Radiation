# The editor

Start `SplineEditor.exe` (Windows) or `SplineEditor` (Linux) from `build/<preset>/bin`. You can also give it a map: `SplineEditor my.map`, or drop a `.map` file on the window.

## First start

The window "Welcome to SplineEditor" lists the games it found. Press **Use** beside yours. If yours is not there, press **Choose another folder...** and pick the folder that contains `etmain`. The window says what is wrong when a folder does not work.

Your game files are only read. You can go on without a game, but then you see no textures and models. The window is always under **File > Game folders...**, where you can also add more games, a mod, and extra folders with textures.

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
| 1 to 5 | Textured, Lit preview, Wireframe, Flat colours, Overdraw |
| V | One view or four |
| G, [ and ] | Grid on or off, smaller, larger |
| T | Show or hide tool surfaces such as caulk and clip |
| F, Home | Look at the selection, look at the whole map |
| Esc | Deselect |
| F5 | Reload game files |

Change them under **Edit > Keyboard shortcuts...**.

## Assets

The **Assets** panel shows textures, shaders, models and sounds. Search looks at names and at your own tags. "In this map" and "Favourites" narrow the list. Click something to see which file it comes from, and which other files it hides. A click on a sound plays it.

Drag a texture onto a surface to use it there. If the brush is selected, all selected brushes get it. Drag a model or a sound into the map to place it. All of this can be undone.

The editor notices when files in the game folders change, and loads them again.

## Problems

The **Problems** panel lists what is wrong with the map, and textures and models that are missing. A click goes to the first place that uses it. In the 3D view a missing texture is a pink checkerboard. A tool surface without a picture has a plain colour.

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

Both need a graphics driver with OpenGL 4.5, but show nothing on the screen.
