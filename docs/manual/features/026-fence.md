# Fences, walls and railings
group: Build
text: Click corner after corner, and the posts stand on the ground.
also: Fence, Planks, Picket fence, Wooden fence, Randomize, Broken fence, Missing planks, Railing, Handrail, Wall along a line, Posts

![A fence that goes up a ramp and around a corner.](fence.png)

1. Press **Fence** on the left.
2. Choose **Fence**, **Planks**, **Wall** or **Railing** above the map. **Fence** has two long boards, **Planks** has upright ones side by side.
3. Click where it begins, then each corner. The orange lines show what comes.
4. Press Enter or **Make it**. A second click on the last corner does the same.

![While you click.](fence-draw.png)

**Take back** or Backspace removes the last point. Escape drops the whole line.

## Settings above the map

| Setting | Meaning |
|---|---|
| Height | From the ground to the top. Players jump over what is up to about 48 high |
| Posts every | How far two posts are apart at most. The editor divides each side evenly |
| Follow the ground | Each post stands on what is below it, also on hills and steps. Without it, the line goes straight from one corner to the next |
| Posts fit the size | It gets more posts when you scale it. Without it, the boards are stretched |
| Randomize | Boards that are not all the same. See below |
| Texture | What it is made of. Paint it afterwards to give posts and boards different ones |

## On hills

![All four kinds on painted ground.](fence-hills.png)

The posts stand on blocks and on painted ground. Boards are straight, so where a hill or a hollow lies between two posts, the fence gets one more post there. Without that, the ground would cover the boards. A fence from an older version that is partly in the ground: select it and press **Fit to the ground again**.

## Old and uneven fences

![The same fence, even and randomized.](fence-random.png)

Tick **Randomize**. It works for **Fence** and **Planks**. **How much...** opens three sliders:

| Slider | Meaning |
|---|---|
| Heights | How many units a board can be higher or lower. The boards of a **Fence** also hang a little crooked |
| Widths | How much wider or narrower a board can be, in percent |
| Missing planks | How many boards are gone, in percent |

Put a slider to 0 to leave that part even. Each new fence gets other boards. To change one that you have, select it: the Inspector has the same switch and numbers, and **Another one** mixes the boards again.

Bullets go through where a plank is missing. Players do not fit through a single one.

## Change it later

Select it. The Inspector has all these settings, so you can also turn a fence into a wall. After you moved it or changed the ground, press **Fit to the ground again**.

To make it longer, drag a white dot. The upper dot changes the height.

## Railings on stairs

Stairs have a switch of their own: **Railing**. It follows the steps, also when they become more. See [Stairs](stairs) and [Spiral stairs](spiral-stairs).

## Good to know

- It is a group of detail blocks, so it does not slow the map down much. It cannot close a hole in the edge of the map.
- While **Posts fit the size** is on, a click takes the whole fence. Turn it off and click again to select a single board.
- If you change a single part by hand, the editor keeps your work. **Make it new** in the Inspector builds it again.
- The posts reach 8 units into the ground, so that no gap shows on a slope.
