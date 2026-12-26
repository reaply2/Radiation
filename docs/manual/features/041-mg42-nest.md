# MG42 nest
group: Things in the map
text: A machine gun behind sandbags, ready to use or built by engineers first.
also: MG42, MG nest, Machine gun, misc_mg42, repairmg42, Sandbags, Emplaced gun

![The gun looks to where you drag. The arc shows what it can reach.](mg42-nest-1.png)

1. Press **MG42** on the left, under Place.
2. Choose above the map if it is **Ready to use** or **Engineers build it first**.
3. Press the button on the floor, drag to where the gun shoots, and let go. A click without dragging takes the direction of the camera.

## Two kinds

| Kind | What happens in the game |
|---|---|
| Ready to use | The gun is there from the start, and players of both teams can use it. Bullets and explosives break it after a while. It smokes, and an engineer of any team repairs it with the pliers |
| Engineers build it first | At the start there are only crates. An engineer builds the gun with its sandbags there. After that it breaks and is repaired like the other kind |

![Engineers build this one. The crates stand behind the gun.](mg42-nest-2.png)

## Settings above the map

| Setting | Meaning |
|---|---|
| Built by | Which team can build it: Axis, Allies or both |
| Can be blown up | A satchel or dynamite of the other team takes the whole nest away. The crates come back, and it can be built again |
| Sandbags | Two walls in front of the gun. They stop bullets |
| Turns to each side | From 45 degrees, which is the least that the game allows, to 180 |
| Name for players | They read "Axis built the MG Nest!" |

## Change it later

Select the nest. The Inspector shows **MG42 nest** with the same settings, so a gun that is ready can become one to build, and the other way round. The script changes with it. Move and turn the nest like anything else. **Put the crates elsewhere** moves only the crates.

## Good to know

- Leave room behind the gun. The player stands there.
- On painted ground the nest gets an invisible solid floor under the gun. The game moves the player around the gun without looking at the ground, and without that floor they fall through. Choose a flat place, or make one with [Ground](ground). A nest from an older version gets its floor when you change any setting of it.
- With the whole nest selected, the Inspector shows the settings of the nest, not the single values of its parts. If **Problems** says that a part has lost its team, press **Give it its team** there.
- A gun that is ready needs no script. To let something happen with it, use its name, which ends in `_gun`.
- To put two guns at the way out of a base, use **With...** of [Team base](team-base).
- A nest to build takes one of the 18 places that the game has for objectives and signs. One that is ready takes none.
