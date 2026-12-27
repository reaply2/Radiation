# 19. A command map in the style of Counter-Strike 2

Date: 2026-12-26. State: accepted.

## Problem

The user wants a button that makes the command map in exactly the style of the maps in Counter-Strike 2. Those are drawings and no photographs from above, so the compiled map cannot be the source.

## What the style is

The tool behind them is RadGen of the Counter-Strike 2 Workshop Tools. Its [documentation](https://www.source2.wiki/ExternalTools/radgen) names the layers: path, cover, overlap, remove, buy zone, bombsite, rescue zone and tint, with a colour for the height. The values were measured in the published pictures of Ancient, Anubis, Dust II, Inferno, Mirage, Nuke, Overpass, Train and Vertigo ([cs2-map-icons](https://github.com/MurkyYT/cs2-map-icons)), pixel by pixel in the browser. No picture of Valve is in this repository.

| Part | In the originals, 1024 pixels wide |
|---|---|
| Outside, and buildings between the ways | transparent, black below |
| Ground | the colours of Mirage from low to high: blue green, slate, grey, brown, blended on slopes |
| Outline | one pixel with about 0.7 of the brightness. Dust II alone has a wide grey line |
| Along the outline | up to 6 % lighter, gone after 8 pixels |
| Cover | grey, about 104 to 140, higher things lighter |
| Shadow beside something higher | from 0.70 of the ground to nothing over 7 pixels |
| Buy zone and bombsite | muted green and orange, 1 to 2 pixels, a weak glow of about 5 pixels |
| One way above another | narrow stripes that rise to the right, with the lower way in the shade, inside of a thin rim of the upper one |
| Doors | thin lines, nearly black |

The first version followed Dust II alone, with its wide outline, strong glows and wide stripes. The user found it not good enough, and the other eight maps show that Dust II is the exception.

## Decisions

- **Drawn from the map, not from the compiled map** (`src/bots/radar.cpp`), with the solid shapes that the waypoint generator uses. Ground is what players reach on foot from a spawn point, so unseen rooms and the outside of the map stay empty.
- **Cover** is what stands on the ground and is at most 144 units high. Higher things are walls and are left out, as in the originals.
- **Zones:** green for the spawn points of a team that are close together, because Enemy Territory has no buy zones, and orange for each `trigger_objective_info` that is no cabinet, command post, vehicle or small thing to build. The letters A and B are not in the pictures of Counter-Strike 2 either: the game draws them.
- **The palette of Mirage** for all maps. Every map of Valve has its own, and blue against brown shows heights best. The usual height of the map gets the slate, and the others spread from there, so a flat map is not at the dark end.
- **Thin walls** between two ways are grey bars and no gaps of a few pixels, and fences are at least three pixels wide.
- **Objectives that overlap** share one line. One that covers more than half of the map gets none, and a message says so.
- **The same files as the other command map**, `<map>_cc.tga` with its shader and the keys `mapcoordsmins` and `mapcoordsmaxs`. The picture has 32 bits. `<map>_cc_trans` blends it, so the small map in the corner shows the game behind it. `<map>_cc_automap` does not blend, so it is black there.

## What this costs

4 to 5 seconds for a map, in a job.
