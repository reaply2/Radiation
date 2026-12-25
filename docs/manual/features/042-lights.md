# Lights
group: Things in the map
text: Lamps, their brightness and colour, spotlights and shining surfaces.
also: Light

Without light the compiled map is black. There are four kinds of light, and good maps mix them.

## Lamps

![A light and its settings in the Inspector.](inspector-light.png)

1. Press **Light** and click on the floor or on a wall. Move it up, near to the ceiling.
2. In the Inspector set how it shines:

| Setting | Meaning |
|---|---|
| `light` | How bright, and so how far. 300 is the normal value. 150 is a candle, 800 a floodlight |
| `_color` | Red, green and blue from 0 to 1. `1 0.8 0.6` is warm like a lamp, `0.7 0.8 1` cold like the moon |
| `target` | Name another thing here, and the light becomes a spotlight that points at it |
| `radius` | How wide a spotlight is at its target |

A light cannot be seen in the game, only what it shines on. Put a model of a lamp or a bright texture at its place, so that players know where the light comes from.

## Surfaces that shine

Some textures shine by themselves: lamps, windows, fire. The compiler takes care of it. You find them in **Assets** when you search for `light`.

## The sky

See [The sky and the sun](sky).

## A little light everywhere

The world itself has the setting `_ambient`. Select nothing, and add it in the Inspector under **World settings**. Values of 5 to 15 keep corners from being pitch-black. More makes everything flat and boring.

## Look at it

![Lit preview: quick, without shadows.](lit.png)

- **Lit preview** (2) shows the light at once while you build. It has no shadows, and takes the 32 nearest lights.
- **Compiled light** (6) and **As in the game** (7) show the real thing after compiling. See [The light of the finished map](compiled-light).

## Good to know

- Several weak lights look better than one strong light. Give each room a main light and one or two small ones with another colour.
- Shadows need things that throw them: beams, columns, frames.
- For a light that a script switches on and off, take a `dlight`. Ordinary lights are baked into the map and never change.

