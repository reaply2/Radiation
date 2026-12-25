# Select and move
group: Build
text: The tool that you use most: choose things, drag them, resize them and copy them.
also: Select, Duplicate, Drop to the ground

Press **Select** or Q. Most other tools bring you back here after one use.

![A selected crate. The arrows move it in one direction, the white dots change its size.](select-arrows.png)

## Choose things

| Do this | What happens |
|---|---|
| Click | Selects the thing. What belongs to a group or to a door is selected as a whole |
| Click again in the same place | Goes one deeper: to one part of the group, or to what is behind it |
| Ctrl+click | Adds a thing to the selection, or takes it out again |
| Drag over empty space | Draws a box. What it touches is selected |
| Shift+click | Selects one side of a block. See [Faces](faces) |
| Ctrl+A, Ctrl+I | Everything, and everything else |
| Escape | Selects nothing |

**Edit > Select everything with the same texture** finds all blocks that use the texture of the selected one.

Three more commands of the **Edit** menu choose many things at once:

- **Select all of this kind:** all doors, all lights, or all blocks with the same texture, like the selected one.
- **Select what is inside:** everything inside the box around the selection. Draw a block around a house, use this, and delete the block.
- **Select what touches it:** also what only touches this box.

## Move

- **Drag the thing itself.** In the 3D view it slides over the ground, in a flat view in the plane that you see.
- **Drag an arrow** to move in one direction only: red is east and west, green is north and south, blue is up and down. The arrows work from any distance.
- **Arrow keys** move by one step of the grid, as seen from where you look. Page Up and Page Down move up and down.
- **Type a number while you drag** for an exact distance, then let go of the mouse button.
- Hold Ctrl while you drag to leave the [grid](grid).

## Resize

![The white dots are in the middle of each side.](select-dots.png)

Drag a white dot. The opposite side stays where it is. The new size is shown beside the mouse, and you can type a number here too. This works for blocks, doors, whole groups and models.

## Copy

- **Shift+drag** makes a copy and moves it. Hold Shift, then drag the thing or an arrow.
- **Ctrl+D** or the button **Copy** makes a copy one step beside it.
- **Ctrl+C** and **Ctrl+V** work between maps too. The text in the clipboard is that of a `.map` file, so NetRadiant can paste it.
- For many copies in a row or in a circle use [Repeat](repeat).

## Turn and mirror

The buttons above the map turn by a quarter, or mirror. For other angles use [Rotate](rotate).

## Let it fall

**Drop** (End) moves everything selected down until it stands on something. Use it for furniture, crates and trees on a hill.

## The menu of a thing

![A right click opens what you can do with the thing.](context-menu.png)

A short right click on something shows everything that fits it. **Make it a...** turns a block into a door, an elevator or a trigger. **Add script** opens the Script window with an event for it.

## Good to know

- **Textures move along** above the map decides whether the pattern moves with a block or stays in the world.
- If you cannot select something, it may be locked or hidden. See [Outliner](outliner).
- Things that are very close to each other: click several times in the same place until the right one is selected.

