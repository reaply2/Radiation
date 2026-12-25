# Outliner
group: Windows
text: A list of everything in the map, with groups, layers and sets.
also: Objects, Layers, Sets, Hide, Hide everything else, Show everything, Lock

![The list of all things in the map.](outliner.png)

## Objects

Every thing is in this list, with its name. Click to select it, double-click to fly to it. The search finds names and values, so `gate` finds the gate and everything that points at it.

| Button | What it does |
|---|---|
| **hide** | You do not see it any more, and cannot select it by accident |
| **lock** | You see it, but a click goes through it. Good for the ground while you place things on it |

Quicker with keys: Ctrl+H hides the selection, Ctrl+Shift+H hides everything else, and Shift+H shows everything again.

> Hidden things are only hidden in the editor. The game still has them.

## Groups

All groups with their names. See [Groups](groups).

## Layers

Layers sort a large map into parts, for example "outside", "bunker" and "lights".

1. Press **New layer** and write a name.
2. Select things and choose **Put selection in the active layer**.
3. **hide** and **lock** beside a layer work on all of it.

The point beside a layer makes it the active one. New things go into it. NetRadiant can read them too.

## Sets

A set remembers a selection. Write a name, press **Keep selection**, and later get it back with one click. Sets are forgotten when you close the map. For something that lasts use a group.

