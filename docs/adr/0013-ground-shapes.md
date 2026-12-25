# 13. Shapes in the ground, several textures, and building sites

Date: 2026-12-24. State: accepted.

## Decisions

- **Shapes change the points of the ground that is there.** Road, ditch, ridge, hill, plateau, crater and rough ground move heights with a soft edge and paint. After placing one, its settings still change it: the edit is undone and done again, so it stays one step in the history.
- **Holes and tunnels take whole blocks of ground away.** A patch cannot have a hole, so only the pieces that the cut touches are split (`cut_patch` in `src/map/landscape.cpp`), exactly along the same curve, and the blocks inside go away. The others keep their points and still fit to their neighbours. The walls are brushes with a rim that hides the edge. The hidden floor below the ground stays, so the map stays closed, and nothing goes deeper than it. Tests walk through 24 tunnels: three sizes of cells, level ground and a hill, round and square, straight and bent.
- **A piece of the ground can blend up to six textures.** The comment in the patch from ADR 12 now lists several: `// blend tex1 tex2 0120...`, where 0 is the first texture. Files with one second texture are the same as before. Older versions of the editor do not know the new form.
- **q3map2 takes one shader for a whole patch** (`GetIndexedShader` in `surface.cpp`), made for the lowest and the highest layer on it. So a piece with three or more textures is split for the compiler into patches of 3 by 3 points, and each pair of layers has a shader.
- **Building sites are found, not stored.** `building_site` in `src/map/site.cpp` follows the keys that the game itself uses: `target` and `targetname` between the crates, the area and the `func_constructible`. So it also works for maps made with other editors. The area has one box around the crates and one around the thing, because an engineer only builds inside of it (`TryConstructing` in `g_weapon.c`).
- **A model can be what engineers build.** It gets the key `target`, and q3map2 puts it into the brush entity with that name (`InsertModel` in `model.cpp`). A small hidden brush inside makes that entity valid.
- **Models with `rgbGen lightingDiffuse` get a copy of their shader** when they are part of the map. The game computes that light only for things that move (`R_SetupEntityLighting` in `tr_light.c`), so they were black. The copy uses the light from the compiler, and the key `_remap` in the compiler's copy of the map points to it.
