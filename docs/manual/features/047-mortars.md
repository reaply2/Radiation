# Mortars and the sky
group: Things in the map
text: Lets mortar shells fly above the sky and land on the other side of the map.
also: Mortar, Shell, mapcoordsmins, mapcoordsmaxs, tracemap

A mortar shell leaves the map through the sky, flies on where nobody sees it, and comes down through the sky again. The game only allows this when it knows how large the map is. Without that, the shell is gone as soon as it touches the sky.

**The editor does this for you.** Each time that you press **Play** or **Compile only**, it tells the game the area of the map and how high the sky is everywhere. Maps that you compiled with an older version need to be compiled once more.

## What your map needs

1. **A sky texture on the ceiling.** Select the lower side of the ceiling and choose a texture from the group **Skies**. A shell that hits any other ceiling explodes there.
2. **Nothing above the sky.** A block, a roof or a mountain that is higher than the sky and lies above it deletes the shells that fly below it. After compiling, the editor warns you and names a place.
3. **Sky above the target.** Shells only come back through a sky. Under a roof, a bridge or in a tunnel, players are safe.
4. **Room to fly.** Look at the distances below. A shell that leaves the map at its side is lost, and that is right: there is nothing to hit.

The sky does not need to be very high. It can also have different heights in different parts of the map.

## How far a shell flies

The player only turns the mortar up and down. Looking straight ahead already means a long shot, because the mortar points up by itself.

| The player looks | On flat ground, the shell lands after about |
|---|---|
| Straight ahead | 5900 units |
| 10 degrees up | 4400 units |
| 15 degrees up | 3400 units |
| 20 degrees up | 2300 units |
| 25 degrees up | 1200 units |
| 30 degrees up | Close to the player |

So on a map that is 2000 units wide, most shots leave the map, also when everything is right. Players must look up far. For a good mortar match, make the open part of the map at least 4000 units long, and give the mortar a place under the open sky.

## If you set the area by hand

The area is in the settings `mapcoordsmins` (upper left corner) and `mapcoordsmaxs` (lower right corner) of the map itself. **Make the command map** in the [Release window](release) writes them too. When they are there, the editor keeps them. If you build more afterwards, make the command map again, or shells vanish over the new part. **Problems** tells you when the map has become larger than its area.

## The two games

| | ET: Legacy | Original game 2.60b |
|---|---|---|
| Needs the area | Yes | Yes |
| Needs the heights of the sky, `<map>_tracemap.tga` | Only for the sound of falling shells and the warning before they hit | Yes, or every shell ends at the sky |
| Something solid above the sky | Deletes the shell | No problem |

The editor makes the file with the heights beside the compiled map, and puts it into the pk3. If you have your own beside your map file, it uses that one.
