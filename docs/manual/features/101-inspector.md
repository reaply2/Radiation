# Inspector
group: Windows
text: All settings of what is selected: place, size, textures and values.
also: Add a value..., Change class..., World settings

![A selected crate: its place, its size and its texture.](inspector-brush.png)

What the Inspector shows depends on the selection.

## Nothing is selected

You see how many things are in the map, and the **World settings**. These are for the whole map: the message that is shown while it loads, the light everywhere (`_ambient`), the gravity, and in which kinds of game the map is not offered.

## Blocks and curves

- **Place** and **Size** as numbers. Type here for exact work.
- **Detail** or structural. See [Blocks](block).
- **Textures** of its sides, with **Fit and align**. See [Textures](texture).
- **Curve** for curves: turn it inside out, fit its texture.

## Things

![A light with its settings. The explanation comes from the source of the game.](inspector-light.png)

- Each setting has a name, a value and an explanation. Hold the mouse over the name to read it.
- Ticks are the "spawnflags" of the game. Each has its name, so you need not add up numbers.
- **Add a value...** offers every setting that this thing knows. You can also write one of your own.
- The cross behind a value removes it. The game then uses its normal value.
- Settings that name another thing, a model or a sound have a list to choose from.
- **Change class...** makes another kind of thing of it, and keeps what fits.

## Several things at once

If several are selected, you see the settings that they share. A change goes to all of them. This is how you make twenty lamps brighter at once.

## Special parts

- **Collision** for models. See [Models](models).
- **Engineers build this** for constructions. See [Buildable](buildable).

