# 12. Ground, prefabs, the compiled map, and packages

Date: 2026-12-23. State: accepted.

## Decisions

- **Ground is patches** of at most 9 by 9 points, in a `func_group`. The game builds a list of planes for each patch and gives up on large ones (`MAX_FACETS` in `cm_patch.h`). Other editors can change them. A hidden floor below keeps the map closed, because patches do not close it.
- **Paint is a comment inside the patch,** one digit per control point. The format has no other room that every program leaves alone. NetRadiant drops comments when it saves, so the paint is lost there, and the shape stays. The alternative was a file beside the map that would no longer fit after an edit elsewhere.
- **Blending uses what q3map2 has:** at compile time each painted patch gets its own index map and shaders (`q3map_indexed`, `LoadEntityIndexMap` in `map.cpp`). Only the copy that the compiler sees changes. The names come from the contents, so new paint counts as a change.
- **Light on ground is smooth from piece to piece:** all of the ground gets shaders with `q3map_shadeAngle`, and the light stage gets `-shade` (`SmoothNormals` in `light_ydnar.cpp`). Textures whose shader is see-through, moving or not solid keep their own shader.
- **The preview uses a pattern of dots** instead of transparency, so it needs no sorting and stays in the fast path.
- **Prefabs are ordinary brushes and entities** with a few `_prefab` keys. The game ignores keys that begin with `_`. One file per prefab, in the `.map` format.
- **The compiled map is read by our own reader,** which checks every number. It draws the light without textures. Portals come from the `.prt` file, which `-saveprt` keeps.
- **Watching the script reads the console log** that the game writes with `logfile 2` and `g_scriptDebug 1`. The game itself is not changed. It is off by default, because the messages also fill the console of the player.
- **Our own small installer for Windows.** NSIS or WiX would be another tool to install and trust. `tools/setup/setup.cpp` uses only what Windows has, installs for one person without an administrator, and removes only the files on its own list.
