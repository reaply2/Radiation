# Blocks
group: Build
text: The basic shape for walls, floors, crates and everything else.
also: Block

A block is a solid body with flat sides. Mappers call it a brush. Almost everything in a map is made of them.

![Crates and a column made from blocks and a cylinder, beside models of furniture.](window.png)

1. Press **Block** (B).
2. Click the texture that it should have in **Assets**.
3. Drag on the ground, or on top of another block, to draw its base. It gets the height that stands above the map.
4. Pull the upper white dot to change the height.

You can begin on any surface: on the ground, on a crate, or on a wall.

## What to do with it

- Change its shape with [Corners](corners), or cut it with [Cut](cut).
- Give each side its own texture: [Textures](texture).
- Turn it into something that moves or reacts: right-click it and choose **Make it a...**. See [Things in the map](things).

## Detail or structural

The compiler divides the map along large blocks to find out what can be seen from where. Small things only make this harder.

- **Structural** is for walls, floors and ceilings that close the map. New blocks are structural.
- **Detail** is for everything small: crates, beams, trims, furniture. Select them and choose **Change > Make detail**, or tick **Detail** in the Inspector.

A map with thousands of small structural blocks compiles slowly and runs slowly. A hole cannot be closed with detail.

## Good to know

- Blocks may touch, but two blocks in the same place flicker. [Problems](problems) finds them.
- If you chose a sky texture last, a new block gets the last texture that can be seen instead, because the game does not draw sky on most things.

