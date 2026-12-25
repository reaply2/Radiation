# Rules of the match
group: Objectives
text: The time limit, how often teams come back, and who wins when the time is over.

Every map needs these rules once. The other objectives add them when they are missing, so you rarely press this yourself.

The rules are nodes in the event **When the map starts** of `game_manager`:

| Node | What it decides |
|---|---|
| **Set the Axis respawn time**, **Set the Allied respawn time** | Seconds until the dead come back. 20 for the attackers and 30 for the defenders is usual |
| **Set the time limit** | Minutes of the round |
| **Set the defenders** | Who defends. In stopwatch mode the teams change sides after a round |
| **Set the winner** | Who wins if nothing else happens until the time is over. Normally the defenders |
| **Set the number of objectives** | How many lines the list of objectives has |
| **Mark an objective** | The state of each line for each team: open, done or lost |

## Change them

Open the Script window (F4), click `game_manager` on the left, and click a node. The value is on the right.

## Good to know

- `game_manager` is a thing in your map, a `script_multiplayer`. The game looks for it. There must be exactly one.
- These nodes must run in the first moment, before any **Wait**. The editor puts them there and warns you when something is in front of them.
- Shorter respawn times make a map quicker and wilder. Change them by 5 seconds and play.

