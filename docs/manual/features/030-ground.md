# Ground
group: Landscape
text: Hills, valleys and fields that you shape with a brush.
also: Raise, Lower, Smooth, Flatten, Finer, Landscape

![A landscape with a road, a pond, hills and trees, all made in the editor.](landscape.png)

## Lay out the ground

1. Press **Ground** (M). The Ground window opens at the side.
2. Click a texture for it in **Assets**, such as grass or sand.
3. Drag on the grid for the size of the ground, or click once for a large piece.

![New ground, with its points shown as lines.](ground-new.png)

| Setting | Meaning |
|---|---|
| Points every | The distance between two points that can move. 64 is a good start. Smaller gives finer ground and more work for the game |
| Texture | What it is covered with |
| Sky around it | Also makes a box of sky around everything. This closes the map, so that it can be compiled at once |

Below the ground is a hidden floor. It closes the map from below, so do not delete it.

## Shape it with the brush

![Raising a hill. The circle shows the size of the brush.](ground-raise.png)

Choose one of these and hold the left button on the ground. The longer you hold, the more happens.

| Brush | What it does |
|---|---|
| **Raise** | Pulls the ground up |
| **Lower** | Presses it down |
| **Smooth** | Takes away bumps. Use it at the end, everywhere |
| **Flatten** | Makes it level, at the height where you began. For the place where a house will stand |

- **Size** is the width of the brush in units. Large brushes for hills, small ones for details.
- **Strength** is how fast the ground moves.
- **Shift** turns Raise into Lower, and Lower into Raise.

One stroke, from pressing to letting go, is one step for undo.

## More at once

For roads, tunnels, craters and hills with one click, read [Shapes in the ground](ground-shapes). For grass, rock and paths, read [Paint the ground](ground-paint).

## Good to know

- **Finer** makes the points twice as dense. Everything gets sharper edges, and the game has four times as much to draw. Do it once, not three times.
- A tool for the whole ground works on the ground under the mouse. You can have several grounds in one map.
- Players walk up slopes of about 45 degrees. Steeper ones are a natural border for the map.
- To build a house: **Flatten** the place, then draw the floor of the house a little into the ground, so that no gap is left.
- Performance: the game draws all ground that can be seen. Hills and walls that hide the rest help more than anything else.


- To begin with a finished landscape and change it, see [A whole landscape](landscape).
