# print
Writes a line to the console of the server. Players do not see it. You see it when you press the key for the console in the game, and in the log. It answers the most important question of a script that does not work: does the script come here at all?

When the first word is a number behind a slash, such as `/1`, the line appears only from that level on. **Set the debug level** chooses the level. You can so leave the lines in the script and switch them off.

- **Watch in the game**, a box above the nodes, shows the same without any node: each node lights up when it runs.
- The **Test run** needs no game at all.
see: setdebuglevel, printaccum

# setdebuglevel
Decides which lines of **Write to the console** appear. A line with `/2` comes only when the level is 2 or higher. Lines without a number always come.

- Put it under **When the map starts** while you look for a mistake, and set it to 0 for the release.
see: print

# printaccum
Writes the value of a number of this thing to the console of the server. When a script stops at a comparison, this shows why.

- The test run and **Watch in the game** show the numbers as well.
see: printglobalaccum, print, accum inc

# printglobalaccum
Writes the value of a shared number to the console of the server.

- The test run and **Watch in the game** show the numbers as well.
see: printaccum, print, globalaccum inc

# comment
A note on the canvas, for you and for those who work on the map after you. It does nothing in the game.

Write why something is as it is, not what the nodes do, because one can see that. "The wait of 0.2 seconds lets the lamp exist first" helps more than "wait a moment". The values of a number are the best thing to write down: 0 closed, 1 open, 2 moving.

- Notes are kept in the file `<map>.script.graph` beside your map, together with the places of the nodes.
- Every node also has a **Comment** in its settings. That one goes into the script file, at the end of its line.
see: frame

# frame
A coloured box with a name around nodes that belong together: the gate, the tank, the rules of the match. When you move it by its title, everything in it comes along. A click on the small arrow in the title collapses it to one small box.

Click a node and press **Group** above the nodes, or Ctrl+G. Everything that is connected with it goes into the box. A large script then looks like a map with districts, also in the small overview in the corner. More about it is in [Groups of nodes](script-groups).

- It does nothing in the game and is kept in `<map>.script.graph`.
- For nodes that you want to use again in another place make a function.
see: comment, call, sequence

# abortifnotsingleplayer
This node comes from the time when the game was planned with a part for one player. In every match it ends the event at once. Whatever stands below it never runs.

- When you find it in an old script, the nodes below it were never used. You can take it away together with them.
- To stop during the warmup use **Stop during warmup**.
see: abortifwarmup

# aiscriptname
In the planned part for one player it chose the script for a computer opponent. In a match it does nothing. Only the original game knows the name, and ET: Legacy does not load a map that has it.

- Bots of today get their orders in the **Bots** window.
see: entityscriptname

# botgebugging
It showed what the unfinished bots of the original game were thinking. The odd spelling is the one of the game. ET: Legacy does not load a map that has it.

- For the bots of today, the **Bots** window shows the ways and the goals.
see: removebot, spawnbot

# disablemessage
Older bots listened to messages of the map, and this node switched one of them off. ET: Legacy still accepts it, so that old maps work, and does nothing.

- Leave it out in a new map.
see: wm_announce

# entityscriptname
Sets the server setting `g_scriptName`, which is the name of the script file that the server loads. It is not about this thing, although it sounds like that, and it stays for the maps that come after yours.

- The game finds the script of your map by itself, because it has the same name. This editor saves it that way.
- In a map that others play it would make the next map load the wrong script. Leave it out.
see: aiscriptname, spawn

# removebot
Took one of the unfinished bots of the original game out of the round. No bot of today listens to it, and ET: Legacy does not load a map that has it.

- The number of bots is set in the **Compile** window, or by the server.
see: spawnbot

# spawnbot
Put one of the unfinished bots of the original game into the round. No bot of today comes from it, and ET: Legacy does not load a map that has it.

- The number of bots is set in the **Compile** window, or by the server.
see: removebot

# setaasstate
Told the unfinished bots of the original game to avoid an area. ET: Legacy does not load a map that has it.

- In the **Bots** window you decide where bots go, with waypoints, goals and reactions.
see: setbotgoalstate

# setbotgoalpriority
Said how important a goal was for the unfinished bots of the original game. ET: Legacy does not load a map that has it.

- The goals in the **Bots** window have the same setting, and it works.
see: setbotgoalstate, setaasstate

# setbotgoalstate
Switched a goal for the unfinished bots of the original game on or off. ET: Legacy does not load a map that has it.

- **Reactions** in the **Bots** window switch goals on and off when the map announces something.
see: setbotgoalpriority, setaasstate

# setinitialcamera
Placed the view of a player at the beginning of a camera flight, in the planned part for one player. A match has no camera flights, and ET: Legacy does not load a map that has it.

- What players see before they join is the view of the `info_player_intermission` in the map.
see: startcam, stopcam

# startcam
Began a camera flight in the planned part for one player. A match has none, and ET: Legacy does not load a map that has it.

- To show something to all players, let something large happen where they are.
see: setinitialcamera, stopcam

# stopcam
Ended a camera flight in the planned part for one player. A match has none, and ET: Legacy does not load a map that has it.
see: startcam

# event playerstart
This event sounds like what everybody looks for, a player who comes into the game. The game sends it only to a player who has a script name, and in a match no player has one. So it never runs.

You will find it in tutorials for the older game Return to Castle Wolfenstein, where one player has a script.

- **When a player spawns** does what you want, and it works in every match.
see: player_spawned, spawn

# event message
The game knows this name and never sends the event. No line in the source of either game does it. What stands below it never runs.

- To let one script answer to another use **When it is told to**.
see: trigger, trigger#action

# event stopcam
Was meant for the end of a camera flight. No line in the source of either game sends it, so what stands below it never runs.

- For something at a certain time use **After some time**.
see: after
