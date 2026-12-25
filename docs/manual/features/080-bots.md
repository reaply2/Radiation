# Bots
group: Bots
text: Computer players for your map: what they need, and in which order to make it.
also: Omni-bot

![The Bots window with the waypoints of a small map. Blue lines are ways that bots walk.](bots-waypoints.png)

Omni-bot is a program with computer players. ET: Legacy brings it along. Bots know nothing about a new map. They need two things: **waypoints**, which say where they can walk, and **goals**, which say what there is to do.

## The quick way

Choose a number of bots under **Compile > Options** and press Play. If your map has no waypoints, the editor makes some just for this time.

## The good way

Open the Bots window with Shift+F4 and go through its pages from left to right:

1. [Waypoints](waypoints): press **Generate waypoints**.
2. [Goals](bot-goals): take the suggestions.
3. [Reactions](bot-reactions): what bots do when something was announced.
4. [Routes](bot-routes): look which ways they take.
5. [Checks](bot-checks): repair what is wrong.

Then save. Do this when the walls of your map stand. When you change the map later, generate again: what you made yourself stays.

## The files

They are saved beside your map, with its name.

| File | What it has |
|---|---|
| `.way` | Waypoints |
| `_goals.gm` | Goals |
| `.gm` | Reactions and routes. If you wrote code of your own in it, it stays |
| `.bots` | What only the editor needs, such as which waypoints were generated |

## Good to know

- Your game folder is not changed. For **Play** the editor makes its own copy of Omni-bot, about 80 MB, at the first use.
- To give a map with bots to others, tell them to put the three files for Omni-bot into its folder `et/nav`.
- Undo works for all of this. Ctrl+Z means the waypoints as long as the Bots window or its tool is active.

