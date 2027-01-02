Radiation 0.8.2 is a map editor for Wolfenstein: Enemy Territory (2.60b) and ET: Legacy.

| System | Download |
|---|---|
| Windows 10 or 11 | `Radiation-0.8.2-setup.exe` installs without an administrator. `Radiation-0.8.2-win64.zip` needs no installation |
| Ubuntu 24.04 or newer, Debian 13 | `Radiation-0.8.2-linux-x64.deb` |
| Other 64-bit Linux with glibc 2.39 or newer | `Radiation-0.8.2-linux-x64.tar.gz`, then start `bin/radiation` in it |

You need a graphics driver with OpenGL 4.5, and your own copy of the game for its textures and models. The map compiler `q3map2` is included, and `q3map2-source.tar.gz` is its source.

- **Windows may warn** about an unknown program, because the setup is not signed. Choose **More info**, then **Run anyway**. `SHA256SUMS.txt` has the checksums.
- **Linux is new.** It builds and passes its tests, but nobody has used it with the game yet. Please report what goes wrong.

## New in 0.8.2

- **Mirror the map.** Build one half, press **Mirror the map...**, and the other half is made for the other team, as a mirror image or turned around. Spawn points, team doors, command posts and MG42 nests change their team. You see it before you keep it, and one undo takes it back.
- Paint on the ground turns along when ground is mirrored.

## Also in 0.8.1

- **Valve 220 is supported.** **File > Map format...** converts a classic map to Valve 220 and saves it that way, and new maps can start in it. Every texture stays in place, and undo takes it back. Classic is still the usual format.
- Models that you make solid work in Valve 220 maps too.

## Also in 0.8.0

- **A styled command map**, drawn as in Counter-Strike 2, and a preview of both kinds in the Release window.
- **Import a picture** of your own for the loading screen, and texts for the limbo screen.
- **Release** has a button of its own.
- Maps that paint ground with a picture, such as goldrush, compile now.
- Fences and planks can be uneven, and follow the ground better.
- The window opens where you left it.
