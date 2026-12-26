# What the map holds
group: Windows
text: How many blocks, things, models and sounds there are, how many the game takes, and all limits in one list.
also: What the map holds..., Limits, Statistics, Count, Engine limits, Texture limits, Entity limit, G_FindConfigstringIndex overflow, MAX_GAMESTATE_CHARS, MAX_SUBMODELS, G_Spawn: no free entities

![A map with a landscape and three objectives.](numbers.png)

Choose **View > What the map holds...**. A bar shows how near you are to a limit of the game. It turns to another colour when it gets close.

Hold the mouse over a line to read what counts for it and what happens above the limit.

You do not have to look here all the time. When something is too much, [Problems](problems) shows it in red and says what helps.

## Limits where the game stops

The original game and ET: Legacy have the same limits here. One more than this, and the map does not load, or the game ends.

| What | At most | Good to know |
|---|---|---|
| Things in the running game | 950 | The game has 1024 places. 64 are for players, 8 for bodies and 2 for itself. Bullets and dropped weapons need places too |
| Shapes that belong to entities | 511 | Doors, areas, things to build and everything else made of blocks that is not a part of the world |
| Different models in the running game | 255 | The same model twice counts once |
| Different sounds | 255 | Speakers, doors and the script. A door with sounds has 11. The game adds some of its own |
| Lights that move or flicker | 15 | Only the kind `dlight`. Usual lights have no limit |
| Objective areas | 18 | Objectives, things to build, and signs of cabinets |
| Places in the spawn list | 16 | |
| Own pictures of objectives, and `remapshader` | 31 | `remapshader` needs two |
| Cameras of the spawn list | 32 | |
| Pieces of curved paths | 512 | |
| Models that only players see | 1024 | Kind `misc_gamemodel`, without a name or a script |
| Settings of one thing | 64 | With 2048 characters together, and 1023 for one |
| Text for joining players | 16000 | See below |

Lights and models that are built in do not count, because the compiler puts them into the map.

## Stay below this for busy servers

- **About 300 things** in the running game at the start work well with many players. From about 480 on, servers get slow. The bar gets another colour at 400.
- A player hears of at most 512 things at once.
- Close rooms and use [hint blocks](words), so that players do not see everything at once.

## Text for joining players

The game sends all names to somebody who joins: sounds, models, objectives, spawn areas. The settings of the server, the names of its pk3 files and about 140 characters for each player go into the same 16000. When it is full, nobody can join, and the game says `MAX_GAMESTATE_CHARS exceeded`.

The window shows about how much your map needs. Stay below 8000. Short names help: `sound/bank/door.wav` instead of `sound/my_first_map_2026/bank/heavy_door_opens.wav`.

## Limits of blocks and textures

The numbers of the map file stand in the source of the game. Older compilers stop there. The compiler of this editor and the game do not check them, so the editor only warns.

| What | At most |
|---|---|
| Blocks | 16384 |
| Sides of blocks | 1048576 |
| Textures in one map | 1024 |
| Text of all things | 262144 characters |
| Points of one curve | 31 in each direction |
| Pictures with light, 128 x 128 each | 256. The editor looks at the compiled map and tells you |

## Pictures and shaders

| What | The rule |
|---|---|
| Width and height | 64, 128, 256, 512, 1024 or 2048. The game stretches others, and they get blurry |
| Kinds of files | TGA and JPG work in both games |
| Name with its folder | At most 63 characters |
| Layers of a shader | 8. With more, ET: Legacy does not draw it, and the original game can crash |
| Pictures of an `animMap` | 16. The game leaves out the others |

[Imported assets](import-assets) get the right size and kind by themselves.

Some shaders that come with the game name pictures that do not exist, mostly decals. **Problems** lists them as missing files.

## Limits of scripts

| What | At most |
|---|---|
| Actions in one event | 195 |
| Events of one thing | 196 |
| Settings of one action | 1023 characters |
| Shared numbers (`globalaccum`) | 8 in the original game, 10 in ET: Legacy |
| Numbers of one thing (`accum`) | 10 |
| Objectives in the list | 8 |

The script window checks these while you work. See [Problems of a script](script-problems).

## Look at it in the running game

Open the console of a server that runs ET: Legacy and type:

| Command | Shows |
|---|---|
| `entitylist` | All things that exist now |
| `csinfo` | How much text is used. The last line has the sum |

## Where the numbers come from

From the source code of both games. The wiki of ET: Legacy, on the pages "Game Limits" and "Mapping and Textures", has the advice about servers. Some limits are one lower here than there, because the game never uses the first place of its lists.
