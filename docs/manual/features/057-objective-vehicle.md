# Escort a vehicle
group: Objectives
text: A truck that waits at each stop until an attacker comes to it.

![The truck, its path and its stops.](objective-vehicle.png)

![Its script.](objective-vehicle-script.png)

## What players do

The truck waits at its first stop. When one of the attackers comes near, it drives to the second stop by itself. There it waits again until an attacker is beside it, and drives on to the end of its path. When it arrives, the objective is done. The defenders keep the attackers away from the stops.

## What you get

| Thing | Its job |
|---|---|
| `script_mover` | The truck. It is a block at first |
| `info_train_spline_main` | The points of its path |
| `trigger_multiple` | The areas at the two stops that notice players |
| The script | Starts it at each stop, remembers how far it is, and tells everybody |

## Change it

- Give the truck a better shape: build one from blocks, or place a model, select it, and add the objective with **Use the shapes that are selected now**.
- Drag the points of the path. See [Paths](path) for curves.
- The speed is in the nodes **Follow a path**.

## Good to know

- It has no health, so it cannot be destroyed, and needs no repairs.
- Keep its way wide: the truck pushes players aside, and hurts those who stand between it and a wall.
- Its way should be level from left to right. A [road](ground-shapes) is.
