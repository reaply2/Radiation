# Stairs and ramps
group: Build
text: Drag in the direction that goes up.
also: Stairs, Ramp

![The arrow shows where up is, while you drag.](stairs-drag.png)

1. Press **Stairs** or **Ramp**.
2. Set the **Height**: how far up it goes. For the floor above, that is the height of the room and the thickness of the floor.
3. Drag from the foot to the top.

![Stairs, a ramp beside them.](stairs.png)

## Settings above the map

- **Height:** from the ground to the top.
- **Steps fit the size:** the stairs make new steps when you scale them. See below.
- **Step:** how high one step is at most. The number of steps follows from it. Players walk up steps of at most 18. With 8 or 10 it feels natural.
- **Railing:** posts and a handrail on both sides. See below.
- **Texture:** what it is made of. Click the small picture to use the one from Assets.

## Make them higher or longer

![The same stairs, dragged higher: more steps, and none is higher than before.](stairs-higher.png)

With **Steps fit the size**, drag a white dot or use **Scale**, and the stairs get as many steps as the new height needs. Without it, the steps are stretched, and may become too high for players. You can turn it on and off at any time while the stairs are selected, above the map or in the Inspector. There you can also type how high a step may be.

Stairs from older maps have the switch too, but it is off until you turn it on. While the switch is on, a click always takes all of the stairs. Turn it off to select single steps. If you changed single steps by hand, the editor leaves them alone. **Make the steps new** in the Inspector builds them again.

## A railing

![The railing goes along with the steps.](stairs-railing.png)

Tick **Railing**, before you draw the stairs or while they are selected. It follows the steps, and is made again with them when you scale the stairs. Untick it to take it away. For a railing somewhere else, use [Fence](fence).

## Good to know

- The stairs are a group of blocks.
- Players slide down on ramps that are steeper than about 45 degrees.
- To go around a corner, build two flights with a block between them as a landing, or use [Spiral stairs](spiral-stairs).
- For steps in one direction with a shape of your own, use [Repeat](repeat) with a number at **Up**.
- A ramp hidden in stairs makes walking smoother and helps vehicles: draw a **Ramp** in the same place and give it the texture `common/clip`. Nobody sees it, but players walk on it.

