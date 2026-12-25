# Doors and windows
group: Build
text: Cuts openings into walls with one click.
also: Door, Door or window, Window

![Drag on the wall to choose the size of the opening.](door-drag.png)

1. Press **Door** (H).
2. Choose **Door** or **Window** above the map.
3. Click the wall. The opening stands on the floor, as wide and as high as the numbers above the map say.
4. Or drag on the wall for an opening of any size, in any place.

![A door on the left and a window on the right.](door-window.png)

The opening goes through the wall and through a second wall that stands directly behind it. So it connects two rooms at once.

## A door that opens

The tool makes the opening. For a leaf that moves:

1. Draw a [block](block) into the opening, as large as it and about 8 thick.
2. For a door that swings, also draw a small block, such as 8 by 8, where the hinge should be, as high as the door. Paint it with the texture `common/origin`. The door turns around the middle of this block, and nobody sees it in the game. Select both, with Ctrl+click.
3. Right-click and choose **Make it a...**, then **Door that turns**, or **Door that slides** without a hinge.
4. Set the rest in the [Inspector](inspector), such as how far and how fast it opens.

Players open such a door with their use key. For a door that opens after an objective or with a button somewhere else, use a script: see the lessons **Moving things** and the node **Move to**.

## Good to know

- 64 wide and 96 high is a good door. A player needs at least 36 by 72, and feels trapped in it.
- To close an opening again, press Ctrl+Z, or draw a block into it.
- Windows without glass let bullets and grenades through. For glass, put a thin block with a glass texture in it.

