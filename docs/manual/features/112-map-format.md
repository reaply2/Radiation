# Map format
group: Settings and help
text: Classic Quake 3 or Valve 220, and converting a map.
also: Map format..., Convert to Valve 220, Valve 220, q3-220, Brush primitives, brushDef, NetRadiant, File format

![The window Map format.](map-format.png)

**File > Map format...**

A `.map` file can store the textures of blocks in different ways. The shapes, things and curves are the same in all of them, and the map compiler reads all of them.

| Format | What it is |
|---|---|
| Classic Quake 3 | Shift, turn and scale. The usual format for Enemy Territory |
| Valve 220 | Two directions for each side, called q3-220 in some programs. Textures on slopes stay exact when you turn blocks |
| Brush primitives | Another way of NetRadiant. Radiation opens and saves such maps, but does not make new ones |

## New maps

Choose the format under **New maps**. It is kept for later. If the map that is open is still empty, it changes too.

## Convert a map

Press **Convert to Valve 220**. Every texture stays where it is. **Undo** brings the old format back, and your file only changes when you save.

There is no way back after you closed the map, because the classic format cannot hold everything that Valve 220 can. If other people work on the map with another editor, ask them first, and keep a copy.

Parts that you paste or place from [prefabs](prefabs) are converted by themselves, from classic to Valve 220 and back. That does not work with brush primitives.
