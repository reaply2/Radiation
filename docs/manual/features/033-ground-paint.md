# Paint the ground
group: Landscape
text: Paths, rocks and sand that blend softly into the grass.
also: Erase paint, Paint steep places

![A path was painted on the grass. The border is soft in the game.](ground-paint.png)

1. Press **Ground** (M) and choose **Paint**.
2. Click another texture in **Assets**.
3. Hold the button and draw on the ground.

**Erase paint** brings the first texture back. **Size** is the width of the brush.

## Rock on all steep places

![Everything that is steeper than the angle has rock.](ground-steep.png)

1. Click a rock texture in **Assets**.
2. Set **Steeper than**. 40 degrees is a good start.
3. Press **Paint steep places**.

This makes a landscape look real in one second. Do it before you paint the paths, so that they lie on top.

## Good to know

- Each piece of the ground (8 by 8 cells) can have six textures.
- In the editor the border between two textures looks grainy. In the game it is smooth, because the compiler mixes the two.
- Paint follows the points of the ground. For a sharp border the ground must be finer.
- NetRadiant does not know the paint. If you save the map there, the hills stay and the paint is lost.

