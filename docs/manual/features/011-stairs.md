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
- **Step:** how high one step is. The number of steps follows from it. Players walk up steps of at most 18. With 8 or 10 it feels natural.
- **Texture:** what it is made of. Click the small picture to use the one from Assets.

## Good to know

- The stairs are a group of blocks. Drag the white dots to make them longer or wider.
- Players slide down on ramps that are steeper than about 45 degrees.
- To go around a corner, build two flights with a block between them as a landing.
- For steps in one direction with a shape of your own, use [Repeat](repeat) with a number at **Up**.
- A ramp hidden in stairs makes walking smoother and helps vehicles: draw a **Ramp** in the same place and give it the texture `common/clip`. Nobody sees it, but players walk on it.

