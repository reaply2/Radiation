# Release your map
group: Windows
text: Makes one file for players, with everything that your map needs.
also: Release..., Import a picture..., Own loading picture, Levelshot, Objectives in the limbo screen, Limbo screen, Limbo menu, Objective texts, objdata, Make a release..., Take the loading picture, Make the command map, Make the styled command map, Radar, Overview, CS2, Compile and make the pk3, pk3

![The four steps of a release.](release-window.png)

Save the map first. The name of its file is its name in the game. Then press the orange **Release...** button beside **Play**. It is also in the **Compile** window and in the menu **File**.

## 1. What players read

| Field | Where it is shown |
|---|---|
| Name | In the list of maps, for example "Hillside" |
| Minutes | The time limit |
| Briefing | The text on the loading screen: what the match is about |
| When Axis win, When Allies win | At the end of the round |

The editor writes these texts into a small file, the arena file, which the menus of the game read. It offers the map for objective matches, stopwatch and last man standing.

## 2. Objectives in the limbo screen

The limbo screen is where players choose their team and class. It also tells them what to do, on several pages that they turn with arrows. Without these texts it says "No Information Supplied".

| Tab | Who reads it |
|---|---|
| Axis, Allies | The players of this team |
| Spectators | Who has no team yet |

- **Overview** is the first page: what the match is about.
- Below it is one field for each objective of your script, with its name. Tell each team what **they** have to do. The Axis stop what the Allies want.
- Press Enter for a new line.
- The number beside a field says how many letters are left. The game cuts off what is longer.

A field is saved when you leave it. The texts are in a small file beside your map, such as `hillside.objdata`. You can also write that file by hand: the editor changes only the text that you typed. Compile the map once, and the game has them.

For last man standing the game reads another file, `hillside_lms.objdata`. The window does not write that one. Copy the first file and change it, if you want texts there.

If a new objective has no field yet, see [Objectives](objectives).

## 3. Pictures

![The loading picture shows what the 3D view shows, as it looks in the game.](release.png)

1. Fly to a place that looks good.
2. Press **Take the loading picture**. It shows the compiled map, without markers. If something changed, the map is compiled first.
3. Or press **Import a picture...** and choose a PNG, JPG or TGA file of your own. It replaces the loading picture.
4. Press **Make the command map**. This is the map from above that players open with G. It also writes into the map which area the picture shows, so that players are drawn in the right place.
5. Or press **Make the styled command map** for a drawn one, in the style of Counter-Strike 2. It needs no compiled map.

The last one that you made is the one in the game. You see it below the buttons, with its kind. Put the mouse on it to see it large.

The game shows the loading picture 4 wide and 3 high. **Imported picture** says what happens to one with another shape. You can change it after the import too:

| Choice | What happens |
|---|---|
| Fill | What is too wide or too high is cut off at both sides |
| Show all of it | Black bars fill the rest |
| Stretch | It is pulled into shape. Choose it for pictures that were made for the game, which are often square |

### The styled command map

![A made-up town with one of everything.](radar.png)

| In the picture | What it is in your map |
|---|---|
| Blue green, slate, grey, brown | Ground that players reach from a spawn point, from low to high |
| Empty | Buildings, walls higher than 144 units, rocks at the edge, and everything that nobody reaches |
| Grey | Things to hide behind, such as crates, fences and low walls. Lighter ones are higher |
| Stripes | A way above another one, such as a bridge |
| Green line | Where a team begins. Spawn points close together share a zone |
| Orange line | An objective: its `trigger_objective_info`. Those that overlap share one line, and one that covers more than half of the map is left out. A small one gets a zone of 224 units, so that one sees it |
| Black line | A door |

If it says that nobody can stand anywhere, place Allies or Axis on the ground first. If something is missing, players cannot get there on foot, on a ladder or with a jump. Press the button again after you changed the map.

## 4. The file for players

1. Choose the quality **Final** in **Compile > Options**.
2. Press **Compile and make the pk3**.

The file is now in the folder `release` beside your map. The window lists what is in it, and what is missing:

- Files that come with the game are left out, because everybody has them.
- Files from other people's maps are named. Ask them before you give them away.
- **Missing** means that nobody has this file. Replace the texture or the model.

## Test it as a player would

Put the pk3 alone into a clean copy of the game, and start the map there. On your own computer everything works, because you have all files. This is the only honest test.

## Good to know

- Write a version into the name of the map file, such as `hillside_b1`. If two versions have the same name, players with the old one cannot join.
- Use only small letters, digits and `_`.
- The waypoints for bots go to the people who run a server with bots. See [Bots](bots).

