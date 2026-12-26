# win
Ends the round, and this team has won. It is the last node of most maps: the documents are delivered, the gate is blown up, the time is over.

It does the two things that belong together, **Set the winner** and **End the round**, in the right order.

The round ends at once, and the players see the table with the points. When you want them to see the explosion, or read a last message, put a **Wait** of a few seconds above it. In that time the script must not be cut short, so put it into the script of `game_manager`.

- The other scripts end with the round as well.
- When both teams could reach it in the same second, the first one counts.
see: wm_setwinner, wm_endround, all, trigger timelimit_hit

# wm_setwinner
Decides who wins when the round ends. It does not end it. The number is remembered, and you can change it as often as you like while the round is played.

Nearly every map begins with this node under **When the map starts**, with the defenders as winner. If nothing happens until the time is over, they have held their position and won. When the attackers reach their goal, the script sets them as winner and ends the round.

- In a map with flags, set it again with each flag to the team that has more.
- "Nobody" means that the round ends in a draw.
see: wm_endround, win, wm_set_defending_team

# wm_endround
Ends the round now. The winner is the one that was set last with **Set the winner**.

- Without a winner the round ends in a draw, so set it before.
- It does nothing when the round is over already, for example during the table with the points.
- **A team wins** does both.
see: wm_setwinner, win

# wm_set_round_timelimit
Says how many minutes the round lasts. It stands under **When the map starts** in the script of `game_manager`.

12 minutes are enough for a small map with one objective, 20 for a long one with a tank, and 30 for a very long way. In stopwatch the second team has only as long as the first one needed, and the game takes care of that by itself.

- Half minutes are possible, such as 12.5.
- An administrator can set another time for the server, and that one counts more.
- The game reads it when the round begins. Later in the round it can change the rest of the time, for example two minutes more when the first gate falls.
see: trigger timelimit_hit, wm_axis_respawntime, wm_allied_respawntime

# wm_axis_respawntime
Dead players do not come back one by one but all together in waves. This is the number of seconds between two waves of the Axis.

No other number changes a map as much. When the Axis defend, they are close to their objective and come back quickly by foot, so 30 seconds against 20 for the attackers is a usual beginning. When the attackers lose every time, make the time of the defenders longer. When they win every time, make it shorter.

- It must be a whole number and at least 1. Zero or 12.5 stop the game. The editor does not let you type them.
- You can change it in the round. Many maps give the defenders a shorter time when they fall back to the last objective.
- A server can have its own times, which count more.
see: wm_allied_respawntime, wm_set_round_timelimit

# wm_allied_respawntime
The number of seconds between two waves in which the Allies come back into the game.

When the Allies attack, 20 seconds are a usual beginning. The longer the way from their spawn point to the objective, the shorter the time should be, because the way is a waiting time too.

- It must be a whole number and at least 1. Zero or 12.5 stop the game. The editor does not let you type them.
- You can change it in the round, for example when they take a flag that is closer to the objective.
- A server can have its own times, which count more.
see: wm_axis_respawntime, wm_set_round_timelimit

# wm_number_of_objectives
Says how many objectives the map has, from 1 to 8. The game shows that many lines in the list which players open with their key for objectives.

It must come first of all, under **When the map starts** of `game_manager` and before any wait. An objective with a higher number than this does not appear in the list. The editor puts it into the right place when you press **Fix**.

- The texts of the objectives do not stand in the script. You write them in the **Release...** window, together with the briefing.
- The ready-made objectives count it for you.
see: wm_objective_status, wm_set_main_objective

# wm_objective_status
Puts a mark behind an objective in the list of a team: open, done or lost.

Each team has a list of its own, so a change nearly always needs two nodes. The bridge is built: for the Allies objective 2 is done, for the Axis objective 2 is lost. When the bridge is blown up again, both are open.

- The number must not be higher than the one in **Set the number of objectives**.
- The bots learn about it as well.
- It is only a mark. Nobody wins by it.
see: wm_number_of_objectives, built, destroyed, wm_announce

# wm_set_main_objective
Tells the game which objective is the most important one for a team at the moment. ET: Legacy marks it. The original game reads the node and does nothing with it.

You name the objective by the key `target` of its `trigger_objective_info`, which is the area around the thing. The list of the setting shows the ones in your map.

- When no area fits, nothing happens and nobody complains.
- Change it when the attack moves on, for example from the gate to the documents.
see: wm_objective_status, wm_number_of_objectives

# wm_set_defending_team
Says which team defends. The game needs this for stopwatch, where the teams change sides after the first round and the time of the attackers is measured.

- One node under **When the map starts** is enough.
- It does not decide who wins when the time is over. **Set the winner** does that.
see: wm_setwinner, wm_set_round_timelimit

# setautospawn
Players who did not choose a spawn point come into the game where the game thinks best. This node says where that is for one team from now on. When the attackers take the old city, their reinforcements arrive there, and nobody has to open a menu.

The name is the one that players read on the map, which is the key `message` of the spawn area (`team_WOLF_objective`), not its targetname. The list of the setting shows them.

The node waits until the area is ready, because spawn points are counted a moment after the start of the map. That is normal and takes a blink.

- The spawn points there must already belong to the team. A flag that is captured, or a script that shows and hides them, takes care of that.
- When no area has this name, the game stops with an error, and the editor warns before.
- Players who chose another spawn point themselves keep it.
see: trigger allied_capture, setstate, wm_allied_respawntime

# sethqstatus
Tells the game that a team has a command post, or has none any more. The game keeps this as a mark for each team and does nothing else with it. What a command post is good for comes from other nodes: **Change the charge time** fills the power bars faster, and **Move the default spawn** brings players closer.

The post itself is a construction in the map. This node only tells the game about it, so it belongs below **When it is built** with 1 and below **When a construction is blown up** with 0.

- The ready-made objective **Command post** has all of it for both teams.
see: built, destroyed, setchargetimefactor

# setchargetimefactor
Changes how fast the power bar of a class fills. The power bar pays for dynamite, supplies, artillery and building. 1 is the normal time, 0.5 is half the time, so twice as fast.

Use it as a reward that players notice: whoever holds the depot plants dynamite more often.

- Values above 1 count as 1. A bar can only get faster.
- One node changes one class of one team.
- `lieutenant` is the old name of field ops. Take `fieldops`.
see: sethqstatus, constructible_chargebarreq
