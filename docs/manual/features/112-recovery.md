# Backups and crashes
group: Settings and help
text: How the editor protects your work.
also: Backup, Autosave, Crash, Copies, Files

## Older versions

Each time you save, the version before is kept. The folder `.spline-backup` beside your map has the last five, for the map, for its script and for the waypoints. `mymap.map.1` is the newest of them.

To go back: close the map, copy the old file out of that folder, and give it the name of your map.

## After a crash

One minute after a change, a copy of your unsaved work is written to another place. After a crash or a power cut, the editor offers this copy at the next start. Your own file only changes when you save.

Change the time under **Edit > Preferences... > Keep a copy**.

## If the file changed meanwhile

If another program changed your map since you opened it, saving asks first: **Save as another file...**, **Replace it** or **Cancel**. If you replace it, the other version goes to the backups.

## Which files belong to a map

| File | What it is | Needed |
|---|---|---|
| `mymap.map` | The map | Yes |
| `mymap.script` | What the game reads as the script | Yes, if it has one |
| `mymap.script.graph` | The nodes of the Script window | Yes, for the editor |
| `mymap.way`, `mymap_goals.gm`, `mymap.gm`, `mymap.bots` | Everything about bots | Only for bots |
| `.spline-backup` | Older versions | No, but keep it |

To give a map to another mapper, send all files with its name.

## Work with other editors

The files are the same as in NetRadiant, so you can use both. What NetRadiant does not know stays in the file as text or is ignored: groups, collision and prefabs survive, but the paint on the ground is lost when NetRadiant saves.

