# Undo and history
group: Windows
text: Takes back any step, or many at once.
also: History, Undo, Redo

![Every step has a name. Click one to go back to it.](history.png)

- **Ctrl+Z** takes back the last step, **Ctrl+Y** brings it back.
- The window **History** lists all steps. Click one, and the map is as it was then. Click a later one to go forward again.

What is one step: one drag, one stroke with a brush, one value that you changed, a whole objective with its script. So Ctrl+Z never leaves half of something.

## Three histories

| Where you are | What Ctrl+Z takes back |
|---|---|
| In the map | Changes of the map |
| In the Script window | Changes of the script |
| In the Bots window, or with the Waypoints tool | Changes of waypoints and goals |

Things that belong together, such as an objective with its script, are taken back together.

## Good to know

- If you go back and then do something new, the steps that you had taken back are gone.
- Saving does not empty the history.
- Closing the map does. Older versions of the file are then in the [backups](recovery).

