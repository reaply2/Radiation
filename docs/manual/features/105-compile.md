# Compile
group: Windows
text: Shows how compiling goes, with the options and the whole log.
also: Quality, Stop compiling, Compile everything again

![After a compile. Green means that all went well.](compiled.png)

The buttons and options are explained in [Play your map](play). This page is about what happens behind them.

## Three stages

| Stage | What it does | What makes it slow |
|---|---|---|
| Shapes | Makes the surfaces and divides the map into parts | Many structural blocks |
| Visibility | Finds out what can be seen from where | Large open maps with many small structural blocks |
| Light | Calculates the light of every surface | Many lights, a sky with soft shadows, high quality |

When you change only things, such as a spawn point, the editor needs none of the slow stages again.

## Small blocks

Crates, pillars, beams, steps and fences hide nothing behind them, but as structural blocks they divide the map into more parts. That makes the visibility slow, and the game too. So the editor finds them, and lets them count as **detail** when it compiles. The first line of the log says how many. In a test with 24 pillars, stairs and fences, the map had 147 passages between its parts instead of 1,240.

- Only small blocks inside of the map count. One that could close a hole stays as it is. If the compiler finds a hole after all, it runs again with the blocks as they are in your map.
- Your map file is not changed. It happens only in the copy for the compiler.
- To turn it off, untick **Count as detail** under **Options** in the Compile window.
- When the map has a hole, nothing is changed. See [Leaks](leak).

## Quality

| Preset | For | Light |
|---|---|---|
| **Quick look** | Building | Rough shadows, quickly done |
| **Normal** | Tests with others | Good |
| **Final** | The version for players | Best, with light that bounces off walls. May take long |

**Copy and change** makes a preset of your own, with the options of q3map2 for each stage. If you leave a stage empty, it is not run.

## Messages that you may see

- **"The map has a hole":** see [Holes in the map](leak).
- **"Couldn't find image for shader":** a texture has no picture. It looks broken in the game, so choose another.
- **"MAX_..." and a number:** the map has more of something than the game allows. The text says of what.
- **Warnings in yellow:** the map works. Read them once.

The map itself is compiled in a folder of its own, and copied to the game when everything went well. A stopped compile leaves the last good version alone.

