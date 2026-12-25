# 14. Our own trees, bushes, grass and rocks

Date: 2026-12-24. State: accepted.

## Problem

The game has pictures of leaves, bark and grass, but only three plant models. The trees of its maps are inside of the compiled maps. So there was nothing to scatter.

## Decisions

- **The editor makes the models itself.** `make_plant` in `src/vfs/plants.cpp` builds 32 kinds from numbers, always the same ones. They name shaders and pictures of the installed game, and nothing of the game is copied or shipped.
- **They look like files.** The asset database lists them as `models/spline/<name>.md3` behind everything else, so Assets, pictures, solid shapes and the package check need no special case. A kind is left out when the game does not have its pictures. A real file with the same name wins.
- **The compiler gets them as files.** Before a compile, those that the map uses are written into the work folder, where q3map2 finds them. It puts a `misc_model` into the compiled map, so players need no extra files.
- **Pictures with leaves are not solid**, trunks and rocks are. That is the rule from ADR 12, which goes by the name of the shader and its see-through parts.
- **Rocks use pictures of the ground** and not `models/mapobjects/rocks_sd`, because those shaders have `q3map_clipModel`, which would add a second set of solid shapes for each triangle.

## What this costs

NetRadiant does not know these models. A map with them shows boxes there, and compiling it outside of this editor leaves them out.
