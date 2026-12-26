# Spawn points
group: Things in the map
text: Where players of each team come into the map, and where they look.
also: Allies, Axis, Allied spawn, Axis spawn, Spawn

![Placing a spawn point for the Axis.](spawn-place.png)

> For all spawn points of a team in one click, use [Team base](team-base).

1. Press **Allies** or **Axis**.
2. Look in the direction in which the players should look.
3. Click on the floor. Hold Shift to place several.

![The arrow shows where the player will look.](spawn-arrow.png)

To turn one, use [Rotate](rotate), or the angle in the Inspector.

## How many

One for each player who can start there at the same time. Sixteen for each team are usual, eight are the least for a serious map. Leave 48 units or more between them. Two players need two places. With too few, some of them come into the map on top of each other.

> Make one, set its direction, then use [Repeat](repeat) for a row of eight.

## What the editor adds

The first spawn point of a team brings two more things that the game cannot do without:

- **A spawn area** (`team_WOLF_objective`). Players choose it on the map before they start. Its `description` is the name that they read. The game sends each player to a spawn point near the area that they chose.
- **The view for spectators** (`info_player_intermission`). What people see who have not joined yet, and everybody at the end.

If they are missing, the game stops. **Problems** shows this and has a button that adds them.

## More than one area for a team

1. Place more spawn points at the second place.
2. Add another `team_WOLF_objective` there, and give it a `description`.
3. Tick **DEFAULT_ALLIES** or **DEFAULT_AXIS** for the team that owns it at the start.

For an area that changes its owner, take the objective **Capture a flag**, which has everything. See [Objectives](objectives).

## Good to know

- A spawn point needs room: 36 by 36 and 72 high, not in a wall and not in the floor.
- **STARTACTIVE** on a spawn point must be ticked for those that work from the beginning. The editor does this for you.
- Spawn points should not be seen from the enemy's side. Nobody likes to be shot on arrival. [Balance check](balance) finds those that are.

