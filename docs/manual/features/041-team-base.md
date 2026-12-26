# Team base
group: Things in the map
text: All spawn points of a team with one click, and with them cabinets, a command post, guns or a flag.
also: Spawn points in one step, 16 spawn points, Base, Change the team, Capture a base, Forward base

![Sixteen spawn points for the Allies.](team-base.png)

1. Press **Team base** on the left, under Place.
2. Press **Axis** or **Allies** above the map. The button of the team is red or blue.
3. Click on the floor, in the middle of the base.

The editor finds the free floor around that place and puts the spawn points there, in rows where they fit. Everything is one step for undo.

## Settings above the map

| Setting | Meaning |
|---|---|
| For the | Axis or Allies. After a base, the other team is chosen for the next one |
| With... | What else comes with it, see below |
| Players | How many spawn points. Sixteen are usual |
| Look to the way out | Each player looks where one leaves the base. Without it, all look the same way as the camera does now |
| Name for players | What they read when they choose where to start. Without one it is "Axis Base" or "Allied Base" |

## With...

![Everything that a base can have.](team-base-with.png)

| Setting | What it makes |
|---|---|
| Health and ammo | The two [cabinets](cabinets) at the closest wall with room |
| Command post | A [command post](objective-post) at a wall. Only this team can build it |
| MG42 nests at the way out | One or two [guns](mg42-nest) beside the way out. They are ready and look away from the base |
| The other team can capture it | A flag in the middle. Who touches it gets the base, so there are spawn points for both teams. The team that you chose has it at first |

When something finds no good place, the editor says so and makes the rest.

## Change the team later

Select the base. One click selects all its spawn points, because they are a group. The Inspector on the right shows **Team base** with **Axis**, **Allies** and the name. The other team gets the spawn points, the area, and the command post that came with it. The usual name changes too, and a name of your own stays.

A base with a flag belongs to whoever took it last, so it has no such switch. Who has it at first is in the script, in the event **spawn** of the flag.

## What you get

- The spawn points, at least 56 apart, away from walls, cabinets and other spawn points.
- The spawn area of the team with its name, in the middle of them.
- The view for spectators, if the map has none yet.

If there is too little room, the editor makes as many as fit and says how many are missing.

## Good to know

- The way out is the way to the farthest place that one can walk to from here. When it is not the one you mean, turn the points with [Rotate](rotate).
- A second base for the same team gets another name and becomes one more choice for the players. The game takes up to 16 such areas.
- Check afterwards with [Balance check](balance) if the enemy can see the base.
- To move or turn a single point, click a second time on it. See [Groups](groups).
- For single points see [Spawn points](spawns).
