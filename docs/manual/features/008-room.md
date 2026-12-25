# Rooms
group: Build
text: Drag on the ground to get walls, a floor and a ceiling at once.
also: Room, Hollow, Ready room

![Drag from one corner to the other. The size is written beside it.](room-drag.png)

1. Press **Room** (O).
2. Choose the height, the thickness of the walls and the textures above the map, if you like.
3. Drag on the ground from one corner to the other, and let go.

![The finished room.](room-done.png)

A click instead of a drag makes a room of a standard size. While you drag you can type the size.

## Settings above the map

| Setting | Meaning |
|---|---|
| Height | From the floor to the ceiling |
| Walls | How thick walls, floor and ceiling are. 8 or 16 is usual |
| Wall, Floor, Ceiling | The textures. Click one of the small pictures to put in the texture that is chosen in **Assets** |
| Open sky | Gives the ceiling a sky, so that the room becomes a yard |
| Make several | Stays with this tool, to draw one room after the other |

## Rooms beside each other

Start the second room at the wall of the first. Walls that touch are fine. Then connect the two with a [door](door), which cuts through both walls at once.

## Change a room later

- A room is a group of six blocks. One click selects all of it, and the white dots change its size: the walls keep their thickness.
- Click a second time to select one wall only.
- To make it higher, drag the upper dot.

## A room from a block

**Hollow** turns a selected block into a room with the same outer size. Use it for shapes that are not a box, such as a round tower made from a [cylinder](round-shapes).

## Good to know

- The outer sides get the texture `common/caulk`. The game does not draw it, which saves time, and in the editor you can look through it.
- A map must be closed all around. Rooms are closed by themselves. If you take a wall away, something else must close the gap, or the compiler reports [a hole](leak).
- **Build > Ready room** makes a closed room with light and spawn points for both teams, for quick tests.

