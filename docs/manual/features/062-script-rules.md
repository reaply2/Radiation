# Rules that surprise everybody
group: Scripts
text: How the game really runs a script. Five things to know, so that you need not wonder.

These rules are not from this editor. The game works like this, in both versions. We looked them up in its source.

## 1. A thing runs only one event at a time

![The gate was told "alarm" while it was still waiting. The rest of "open" never ran, so the gate stays open.](cut-short.png)

If a second event of the same thing comes while the first one waits, the first one stops.

- If the second event finishes at once, the first one goes on afterwards.
- If the second event also **waits**, the rest of the first is thrown away. It never runs.

This is the reason for most scripts that "sometimes do not work". An example: the gate opens, waits 5 seconds, and closes. After 2 seconds somebody lets it sound an alarm that waits a second. Now the gate never closes.

**What to do:** give the second job to another thing. `game_manager` can say messages while the gate moves. Or use the nodes **At the same time** and **Now and later**, which do this for you. **Problems** warns you where it can happen.

## 2. The first event wins

If a script has the same event twice for the same thing, the game takes the first one, and the second never runs. The editor marks this. Put everything below one event.

## 3. There is no "if" in the game

The game can only stop an event when a number does not fit. The node **If** exists only in this editor. When you save, it is turned into several small events with names that begin with `_sp_`. You need not care about them, but you will see them under **Script text**.

## 4. Nobody is there when the map starts

**When the map starts** runs before any player has joined. A message there is seen by nobody. Wait first, or use **When a player spawns**.

After the warmup the map starts again, and so does every script. This is right, and nothing is wrong with your map.

And the other things in the map may not be ready in the first moment. If you want to tell them something at the start, put a **Wait** of half a second before it. Only the rules of the match must come at once, without a wait.

## 5. One wrong word stops the whole map

If the game finds a word that it does not know, it stops loading the map with an error. The editor writes only words that the game knows, and checks scripts that you wrote as text. So look at the line above the nodes before you play. If it is green, the map loads.

## Some limits

| What | How many |
|---|---|
| Nodes below one event | 195 |
| Own numbers of a thing | 10 |
| Shared numbers | 8 in the original game, 10 in ET: Legacy |

The editor counts for you, and says when it becomes too much.

