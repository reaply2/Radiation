# Problems
group: Windows
text: Lists what is wrong with the map, and repairs much of it with one click.
also: Fix all that is safe, Fix, Missing files

![Problems of a map that has some mistakes on purpose.](problems.png)

Look here before you play, and each time that something looks strange in the game. The number behind the name of the tab says how many there are.

- **Click** a line, and the camera flies to the place and selects the thing.
- **Fix** repairs it. You can take that back with Ctrl+Z.
- **Fix all that is safe** repairs everything that cannot destroy anything.

| Colour | Meaning |
|---|---|
| Red | The game does not start the map, or something does not work |
| Yellow | Works, but probably not as you want |

## What it finds

| Problem | What it means |
|---|---|
| No spawn points, no spawn area, no view for spectators | The game stops when a player joins. **Fix** adds them |
| Two blocks in the same place | They flicker, because the game cannot decide which one to draw |
| Players walk through this model | It has no collision. See [Models](models) |
| Cannot be seen in the game | Its texture is one that the game does not draw, such as sky or caulk on a door |
| A name that leads nowhere | A button starts something that does not exist |
| Crates outside of their area | Engineers could not build there |
| The map is larger than its command map | Mortar shells vanish over the new part. See [Mortars](mortars) |
| More than the game takes | Too many things, sounds, shapes and so on. All limits are in [What the map holds](numbers) |
| Missing files | Textures and models that nobody can find. They are at the end of the list |

## Something is in the editor, but not in the game?

These are the usual reasons:

1. Its texture is not drawn by the game. **Problems** finds this.
2. Engineers must build it first. The crates beside it show the place.
3. It is dark there. Look with **Lit preview** (2).
4. You see an old version of the map. See [Play your map](play).
5. The script removed it or hid it. Use a [test run](test-run).

