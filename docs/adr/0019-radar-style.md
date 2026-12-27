# 19. A command map in the style of Counter-Strike 2

Date: 2026-12-26. State: accepted.

## Problem

The user wants a button that makes the command map in exactly the style of the maps in Counter-Strike 2. Those are drawings and no photographs from above, so the compiled map cannot be the source.

## What the style is

The tool behind them is RadGen of the Counter-Strike 2 Workshop Tools. Its [documentation](https://www.source2.wiki/ExternalTools/radgen) names the layers: path, cover, overlap, remove, buy zone, bombsite, rescue zone and tint, with a colour for the height. The values were measured in the published pictures of Dust II, Mirage and Inferno ([cs2-map-icons](https://github.com/MurkyYT/cs2-map-icons)), pixel by pixel in the browser. No picture of Valve is in this repository.

| Part | Measured in Dust II, 1024 pixels wide |
|---|---|
| Outside, and buildings between the ways | transparent, black below |
| Ground | (44,76,85), (64,85,87), (80,89,78), (91,102,73) from low to high, blended on slopes |
| Outline | (69,69,69), about 2.3 pixels, then one lighter pixel inside |
| Cover | grey from (89,89,89) to (124,124,124), with a lighter edge |
| Shadow beside something higher | 0.72, 0.86, 0.91, 0.95, 0.975, 0.99 of the ground, one value for each pixel |
| Buy zone | (25,176,23), 2 pixels, a glow of 10 pixels inside and 6 outside, dashed below a higher way |
| Bombsite | (228,83,0), 1 to 2 pixels, a glow three quarters as strong |
| One way above another | stripes that rise to the right, every 17 pixels across and 13.5 down |
| Doors | thin lines, nearly black |

## Decisions

- **Drawn from the map, not from the compiled map** (`src/bots/radar.cpp`), with the solid shapes that the waypoint generator uses. Ground is what players reach on foot from a spawn point, so unseen rooms and the outside of the map stay empty.
- **Cover** is what stands on the ground and is at most 144 units high. Higher things are walls and are left out, as in the originals.
- **Zones:** green for the spawn points of a team that are close together, because Enemy Territory has no buy zones, and orange for each `trigger_objective_info` that is no cabinet, command post, vehicle or small thing to build. The letters A and B are not in the pictures of Counter-Strike 2 either: the game draws them.
- **The palette of Dust II** for all maps. Every map of Valve has its own, and this one is the best known.
- **The same files as the other command map**, `<map>_cc.tga` with its shader and the keys `mapcoordsmins` and `mapcoordsmaxs`. The picture has 32 bits. `<map>_cc_trans` blends it, so the small map in the corner shows the game behind it. `<map>_cc_automap` does not blend, so it is black there.

## What this costs

2 to 4 seconds for a large landscape, in a job. The outline of thin walls joins on very large maps, where one pixel is more than 10 units.
