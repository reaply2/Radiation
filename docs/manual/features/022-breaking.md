# Walls and windows that break
group: Build
text: Makes a window, a crate or a wall that explodes, also with a ragged hole while the rest of the wall stays.
also: Make it break..., Destroyable, Breakable, func_explosive, Hole

![A wall of which only a hole breaks out. The marked part is what explodes.](break.png)

1. Select a wall, a window, a crate or a model. Several blocks together work too.
2. Press **Break...** above the map, or Ctrl+B.
3. The settings already fit the texture: glass breaks from a bullet, bricks need dynamite. Change what you like. The map shows it at once.
4. Press **Keep it**. It is one step for undo. **Cancel** or Escape takes it away again.

## Settings

| Setting | Meaning |
|---|---|
| What breaks it | From bullets to only dynamite. Each choice also allows everything that is stronger |
| Strength | Only for "Anything, also bullets": how many health points it has |
| Pieces of | How the flying pieces look and sound |
| Only a hole breaks out of it | The wall stays, and a ragged piece in it explodes |
| Hole width, Hole height | How large the hole is. A player needs at least 48 by 80 |
| Where | At one end, in the middle or at the other end |
| Another edge | Makes other ragged corners |
| Rubble stays behind | Stones lie on the floor after the explosion. They are low enough to walk over |
| It is an objective of the match | Adds the area for dynamite, the entry in the list of objectives and the script |

![Before the explosion nobody sees the hole, only a wall. The little arrow is the rubble that waits.](break-done.png)

## Good to know

- With **Only a hole**, the pieces that stay are ordinary blocks. You can paint them, or move them on their own.
- Put a room behind the wall before you test. Behind the hole there must be a floor to walk on.
- To let something else happen when it breaks, open the script and add **When something is used** for its name, or use the ready-made script [Ambush after something breaks](recipes).
- The ground cannot break. For a way below the ground take a [tunnel](tunnel).
- Things that engineers can build again after they were destroyed are made with [Buildable](buildable).
