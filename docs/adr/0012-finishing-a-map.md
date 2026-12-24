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
- **Groups and the light of the sky are keys as well** (2026-12-24): `_group` on every part of a group, `_group_world` on the `func_group` that holds brushes of the world, and `_sky_light_1` and so on in the world for changed skies. Compiling puts a copy of the sky shader with the new lines beside the shaders for painted ground, under a name made from its contents. The skies of the game are never changed.
- **Collision of models is made at compile time** (2026-12-24) from the key `_solid` on a `misc_model` (`shape` or `box`), as detail brushes with `common/clipweap` or its wood and metal kinds. The game frees a `misc_model` when it loads (`SP_misc_model` in `g_misc.c`). q3map2 can clip models by itself with a flag, but makes one brush for each triangle (`ClipModel` in `model.cpp`), which is many and bumpy to walk along. We split the model into cells, cut it where that saves the most air, and take a hull with at most 26 sides for each part. The map holds only the key, so the shapes always fit the model.
- **The view "As in the game" draws the compiled map,** not the open one, with its own small shader, so that the normal view does not get slower. The pictures for loading and command map come from it.
- **Watching the script reads the console log** that the game writes with `logfile 2` and `g_scriptDebug 1`. The game itself is not changed. It is off by default, because the messages also fill the console of the player.
- **Our own small installer for Windows.** NSIS or WiX would be another tool to install and trust. `tools/setup/setup.cpp` uses only what Windows has, installs for one person without an administrator, and removes only the files on its own list.
