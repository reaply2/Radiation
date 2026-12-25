# Holes in the map
group: Windows
text: How to find the place where a map is open, and how to close it.
also: Leak, Leak line, Follow the leak line, Follow the red line, Show the leak line, Go back on the leak line, Hole in the map

![The red line leads from a thing in the map through the hole to the outside.](leak.png)

A map must be closed all around, like a submarine. If there is one gap to the empty space outside, the compiler cannot find out what is inside. Then the game draws everything all the time, and the light is wrong. Mappers call it a leak.

## Find it

1. Compile. The editor says that the map has a hole, and shows a red line.
2. Press L several times. The camera flies along the line, from a thing in your map to the outside. Shift+L goes back.
3. The hole is where the line leaves the map.

## Close it

- Put a block into the gap. It must be a normal, structural block.
- These do **not** close a map: detail blocks, curves, models, doors, and blocks with `clip` or `trigger` on them.
- Is the gap very narrow? Then two walls do not touch. Make one larger with [Faces](faces), and use a [grid](grid) of 8.

Compile again. Sometimes there is a second hole behind the first.

## If you cannot see a gap

- **A thing stands outside.** The line begins at a thing that is not in the map at all, such as a light that you moved by accident. Delete it or bring it back.
- **The line goes straight through a wall:** that wall is detail, or not a block of the world. Select it and choose **Change > Make structural**.

> Do not build one big box around the whole map to get rid of it. The hole is then hidden, but the game still draws far too much.

