# Models and collision
group: Things in the map
text: Furniture, vehicles, crates and trees, which players cannot walk through.
also: Model, Models, Collision

![Models in Assets.](assets-models.png)

1. In **Assets** choose **Models**, and pick a folder or write what you look for.
2. Drag the model into the map, or press **Model**, choose one, and click.
3. Press End to let it fall to the ground. Turn it with [Rotate](rotate), and drag its dots to change its size.

## Players stop at them

The game only draws a model. By itself, everybody would walk through it. The editor adds invisible shapes when it compiles, so that players, bullets and bots stop.

![The green lines are the shapes that stop players.](collision.png)

Select a model to see them. In the **Inspector**, **Collision** has three choices:

| Choice | For |
|---|---|
| **Fits its shape** | Up to 12 simple pieces, such as the seat, the back and the legs of a chair. This is what new models get |
| **One box** | Crates and cabinets. Simple and quick |
| **None** | Grass, papers, curtains: things that nobody should bump into |

The shapes follow the model when you move, turn or resize it.

Did you place models with an earlier version, or in another editor? **Problems** lists those without collision, and **Fix** repairs them.

## Two kinds of models

- `misc_model` is what you normally want. It becomes part of the compiled map, has light and shadow, and costs little.
- `misc_gamemodel` stays a thing of its own while the game runs. Take it when a script should move, show, hide or animate it.

## Good to know

- `modelscale` makes a model larger or smaller. The dots do the same.
- Pink checkerboard on a model means that its picture is missing.
- Models in ASE and OBJ format are not drawn in the editor yet. They appear as boxes. The compiler can use them.

