# The light of the finished map
group: Look at the map
text: Shows the light that the compiler calculated, and what the game draws from a place.
also: Compiled light, As in the game, Show portals, Only what the game draws from here

Press **Compile only** (Shift+F9) first. Then:

![Compiled light: only the light, without textures.](lightmap.png)

**Compiled light** (6) shows the light alone. It is the best view to judge it: dark corners, spots that are too bright, and hard shadows are easy to see.

![As in the game: textures and light together.](game.png)

**As in the game** (7) shows both, with the sky, and without everything that only the editor has. This is also how the pictures for your [release](release) look.

> Both show the last compile. What you changed since then is missing until you compile again.

## What the game draws

A game should not draw what nobody can see. The compiler divides the map into parts, and finds out which part can be seen from which.

![The blue frames are the openings between the parts.](portals.png)

- **Play > Show portals** draws the openings between the parts. A few large ones at doors are good. Hundreds of small ones around stairs and beams are bad: make those things [detail](block).
- **Play > Only what the game draws from here** hides everything that the game would leave out for a player who stands at the camera. The line above the map says how much is left.

## Make a map faster

1. Make small things detail.
2. Let corridors and tunnels have a bend. Nobody sees through a bend, so the game can leave out what is behind it.
3. Let hills and houses stand between the parts of an open landscape.
4. Do not put large rooms full of models in one line of sight.
