# Prefabs
group: Build
text: Keeps a part of a map in a file, and updates all copies when you change one.
also: Make prefab..., Update prefab, Unlink prefab, Refresh prefabs

A prefab is something that you build once and use often: a lamp, a bunker, a window with shutters.

## Make one

1. Select its parts.
2. Choose **Change > Make prefab...** and give it a name.

It is now a file in the folder `prefabs`, beside your settings, with a small picture. All your maps can use it.

## Use it

In **Assets**, choose **Prefabs** above the pictures. Drag one into the map, or double-click it. The first click on a copy selects all of it, the second one a single part.

## Change all copies

1. Change one copy as you like.
2. Choose **Change > Update prefab**.

The file and all other copies in this map become like it. Each keeps its own place and turn.

| Command | What it does |
|---|---|
| **Update prefab** | The file and the other copies become like the selected one |
| **Refresh prefabs** | Brings changes from the files into this map. Use it when you changed a prefab in another map |
| **Unlink prefab** | This copy becomes independent and never changes by itself again |

## Good to know

- NetRadiant and the game see ordinary blocks and entities. Nothing special is needed to play the map.
- Give your friends a prefab by sending them the file.
- A thing with a script can be a prefab, but the script stays in the map where you wrote it.


## Join two maps

**File > Add a map to this one...** puts everything of another map file into the open one, in one step for undo. The other file does not change. So several people can build parts of a map and join them at the end.
