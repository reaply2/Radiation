# Your first map
group: Start
text: From an empty window to a map that you play with bots, step by step.

This chapter builds a small map with two rooms, a door, light, spawn points and an objective. The window **Your first map** (menu **Help**) has the same steps and notices what you have done.

![The list of steps. The next one is open and has a button.](first-map.png)

## 1. Build a room

1. Press **Room** on the left. The key is O.
2. Put the mouse on the grid, hold the left button, and drag. The size is shown while you drag. About 500 by 400 is a nice small room.
3. Let go. The walls, the floor and the ceiling are there.

![While you drag, the room is drawn as lines with its size.](room-drag.png)

![The finished room. You look into it from outside, because the outer sides are only drawn as lines.](room-done.png)

> A player is 72 units high and 36 wide. A normal room is 128 to 192 high.

## 2. Look around

Hold the right mouse button over the map. Now the mouse turns your view, and W A S D fly. Let go to work again. Fly into your room and out again. More is in [Moving around](moving-around).

## 3. Build a second room, and a door

1. Press **Room** again and drag a second one that touches the first.
2. Press **Door** (H).
3. Click the wall between the rooms. The opening goes through both walls.

![A door is where you clicked, through both walls.](door-window.png)

## 4. Give it textures

1. Click a texture in **Assets** at the bottom.
2. Press **Paint** (U) and click the walls that should have it.

![Painting the floor and the walls.](paint.png)

## 5. Light

Without light the finished map is black. Press **Light** and click near the ceiling. One or two in each room are enough for the start. See [Lights](lights).

## 6. A start for each team

Press **Allies**, click in one room, press **Axis**, and click in the other. The arrow shows where the players will look. The editor also adds two things that the game needs: a spawn area for each team, and the view that spectators start with. See [Spawn points](spawns).

![A spawn point with its arrow.](spawn-arrow.png)

## 7. An objective

Press **Objective...** (F6), choose **Blow up a wall**, give it a name, and press **Add**. You get the wall, the area where dynamite can be planted, and the script that lets the attackers win. Move the wall to where you want it. See [Objectives](objectives).

## 8. Save

Press Ctrl+S and choose a name, such as `my_first_map`. Small letters, digits and `_` are best, because the game uses the name of the file.

## 9. Waypoints for bots

Press **Generate waypoints**. The editor looks where players can walk, so that bots find their way. See [Waypoints](waypoints).

## 10. Play it

Press the green **Play** button, or F9. The editor compiles the map and starts the game in it. Choose the number of bots in **Compile > Options** before that. See [Play your map](play).

## And then?

- Make it pretty: [Textures](texture), [Stairs and ramps](stairs), [Landscape](ground), [The sky](sky).
- Let things happen: [The Script window](script-window) and its [lessons](lessons).
- Give it to others with the orange **Release...** button: [Release your map](release).

