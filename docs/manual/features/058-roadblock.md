# Roadblocks
group: Objectives
text: Barriers on the way of a truck or a tank. One team builds them, and the other blows them up.
also: Roadblock, Barrier, Tank barrier, Dynamite

![A roadblock on the way of the truck, with the crates beside it.](roadblock.png)

## Make one

![The box shows where the barrier stands, and the small one where the crates are.](roadblock-draw.png)

1. Make a [truck or a tank](objective-vehicle) first.
2. Press **Roadblock** on the left, or **Add a roadblock...** in the Inspector of the vehicle.
3. Move the mouse to the way of the vehicle. The box snaps to it and turns with it. It is red where there is no room, and the line at the bottom says why.
4. Click. Click again for another one, or press Escape.

A vehicle can have eight.

| Setting above the map | Meaning |
|---|---|
| Width | As wide as the street, so that nobody drives or walks past |
| Crates on the other side | Engineers build beside the crates. Put them where there is room |
| Name for players | They read "Axis built the Roadblock!" |

## What players do

1. At the start of the match the way is free, and only the crates are there.
2. An engineer of the team that defends builds the barrier at the crates.
3. The vehicle stops in front of it and waits.
4. An engineer of the other team blows it up with dynamite. Other weapons do nothing.
5. The vehicle can drive on, and the crates are back. The defenders can build it again.
6. Once the vehicle is past, the crates disappear, and nobody can build here any more.

## Change it later

- Click the vehicle. The Inspector has a list of its roadblocks, with **Select** and **Remove** for each.
- Drag a selected roadblock to another place on the way. Then click the vehicle and press **Fit roadblocks to the way**, so that it stops at the new place.
- When you change the way of the vehicle, its roadblocks move with it.

## What you get

| Thing | Its job |
|---|---|
| `func_constructible` | An invisible block that stops players and can be blown up |
| `misc_gamemodel` | The barriers that players see |
| `trigger_objective_info` | The area where engineers work, and the mark on the command map |
| The crates | They show where to build |
| The script | Shows and hides them, and tells the vehicle |

![Its part of the script.](roadblock-script.png)

## Good to know

- Leave a way around for players, or they stand in front of it too. That can be what you want.
- Do not put one right at the start or at the end. The vehicle needs room to stop, and the tool tells you.
- Bots do not know roadblocks yet.
