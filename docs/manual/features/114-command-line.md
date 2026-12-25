# Start options
group: Settings and help
text: For people who start the editor from a command line.
also: Command line

`SplineEditor mymap.map` opens a map. You can also drop a `.map` file on the window.

| Option | What it does |
|---|---|
| `--game <folder>` | Uses this game folder for this time only |
| `--data-dir <folder>` | Keeps settings and small pictures in another place |
| `--size <w>x<h>` | The size of the window |
| `--version` | Says which version this is |
| `--screenshot <file>` | Saves a picture as PNG and stops, without a window |
| `--view <mode>` | For the picture: `textured`, `lit`, `lightmap`, `wireframe`, `flat` or `overdraw` |
| `--four` | For the picture: four views |
| `--camera <x,y,z,yaw,pitch>` | For the picture: where the camera is |
| `--bench` | Measures how fast the editor is on this computer |
| `--help` | Lists everything |

An example, which makes a picture of a map:

```
SplineEditor mymap.map --screenshot mymap.png --view lit
```

Your settings are in `%APPDATA%\SplineEditor` on Windows, and in `~/.local/share/SplineEditor` on Linux.

