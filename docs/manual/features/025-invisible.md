# Invisible blocks
group: Build
text: Stops players, bullets or grenades where nobody sees a wall. Check marks choose what it stops.
also: Invisible block, Invisible block around it, Invisible wall, Player clip, Clip, clipweap, clipmissile, clipshot, Block players, Block bullets

![An invisible block, selected. The check marks are on the right, in the Inspector.](invisible-block.png)

## Put one down

1. Press **Invisible** on the left (Shift+B).
2. Above the map, tick what it should stop: **Players**, **Bullets**, **Grenades**.
3. Drag on the ground. The number beside **Height** says how high it gets. A click without dragging makes one of the usual size.

To cover something that is there already, select it and press **Around the selection**, or right-click it and choose **Invisible block around it**.

Move and resize it like any other [block](block).

## What it stops

| Ticked | What happens in the game | Good for |
|---|---|---|
| Players | Nobody walks or jumps through. Shots and grenades pass | Edges of the map, roofs, smooth ways along bumpy walls |
| Players, Grenades | Grenades bounce off too. Shots pass | Fences and bars that one can shoot through |
| Players, Bullets, Grenades | Nothing gets through | Glass that does not break, models without collision |
| Bullets, Grenades | Shots stop, and players walk through | Cover that one can walk into. **Only in ET: Legacy** |

Some marks belong together, because the game works like this:

- What stops bullets always stops grenades and rockets.
- In the original game 2.60b, what stops bullets always stops players.
- Something has to be ticked. To take the last mark away, tick another one first, or delete the block.

## Change it later

Select one or more invisible blocks. The **Inspector** shows the same check marks under **Invisible block**. When the blocks stop different things, one click makes them the same. Undo takes it back.

## See them

You see them in the map as long as **Tool surfaces** (T) is on. Each kind has its own colour and sign. **Assets** has them under **Invisible**.

## Good to know

- Players step up 18 units and jump over what is lower than about 60. Make a wall 128 high or more.
- An invisible block does not close the map. The compiler still needs real walls all around.
- Bullets without players works only for straight boxes. Turn one or cut it, and **Problems** tells you that it does nothing.
- This kind also needs the map to be compiled by this editor. It makes a `func_fakebrush` of the block, which other editors do not do.
- Bots know about blocks that stop players when you generate [waypoints](waypoints) after placing them.

