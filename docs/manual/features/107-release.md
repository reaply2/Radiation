# Release your map
group: Windows
text: Makes one file for players, with everything that your map needs.
also: Release..., Make a release..., Take the loading picture, Make the command map, Compile and make the pk3, pk3

![The three steps of a release.](release-window.png)

Save the map first. The name of its file is its name in the game. Then choose **File > Release...**.

## 1. What players read

| Field | Where it is shown |
|---|---|
| Name | In the list of maps, for example "Hillside" |
| Minutes | The time limit |
| Briefing | The text on the loading screen: what the match is about |
| When Axis win, When Allies win | At the end of the round |

The editor writes these texts into a small file, the arena file, which the menus of the game read. It offers the map for objective matches, stopwatch and last man standing.

## 2. Pictures

![The loading picture shows what the 3D view shows, as it looks in the game.](release.png)

1. Fly to a place that looks good.
2. Press **Take the loading picture**. It shows the compiled map, without markers. If something changed, the map is compiled first.
3. Press **Make the command map**. This is the map from above that players open with G. It also writes into the map which area the picture shows, so that players are drawn in the right place.

## 3. The file for players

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

