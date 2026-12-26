# Things in the map
group: Things in the map
text: Lights, doors, triggers, weapons: everything that is more than a wall.
also: Entities, More things..., Place entity, Make it a...

A block is only a shape. A **thing**, which mappers call an entity, does something: a light shines, a door opens, a cabinet heals. The game has more than two hundred kinds. All of them are in [the list of things](entities), with every setting.

## Place a thing

![More things... shows all kinds with a search.](things-list.png)

- The common ones have a button under **Place**: Allies, Axis, Light, Model, Sound. **Team base** and **Supplies** make several that belong together, see [Team base](team-base), [Cabinets](cabinets), [Command post](objective-post) and [MG42 nest](mg42-nest).
- For all others press **More things...**, and write what you look for, such as `cabinet` or `mg42`.
- Then click where it should stand. Hold Shift to place several.

## Turn a block into a thing

Some things need a shape: a door, an elevator, an area that reacts.

1. Draw a block.
2. Right-click it and choose **Make it a...**.

| Choice | What it becomes |
|---|---|
| Door that slides | `func_door`. Opens with the use key and closes again |
| Door that turns | `func_door_rotating`. Needs a small block with `common/origin` as its hinge. See [Doors](door) |
| Thing that a script moves | `script_mover`. For gates, lifts and vehicles, with nodes such as **Move to** |
| Area that starts something | `trigger_multiple`. Reacts when a player walks in |
| Area that hurts | `trigger_hurt`. For deep water, fire and pits |
| All... | Every kind that is made of blocks |

Areas should have the texture `common/trigger`, so that nobody sees them.

## Settings

Select the thing and look at the [Inspector](inspector). Each setting has an explanation from the source of the game. Three of them are in almost every thing:

| Setting | Meaning |
|---|---|
| `scriptname` | The name of its script. The node events of a thing belong to this name |
| `targetname` | Its name for other things and for nodes that look for it |
| `target` | The `targetname` of what it starts |

## Things that you need often

| Thing | What it is |
|---|---|
| `misc_cabinet_health`, `misc_cabinet_supply` | Cabinets for health and ammunition. Each needs an area `trigger_heal` or `trigger_ammo` around it |
| `misc_mg42` | A machine gun to shoot with |
| `trigger_hurt` | Hurts whoever is in it. `dmg` is how much |
| `trigger_multiple` | Starts its `target`, or the event "trigger" of a script |
| `func_explosive` | Breaks when it is hit. `type` says of what it is: glass, wood, brick |
| `func_rotating` | Turns all the time, such as a fan |
| `info_notnull` | A point with a name. Nodes such as **Explosion** use it as a place |

## Good to know

- Things that players or scripts need must stand inside the map. A thing outside is a cause of [holes](leak).
- **Problems** tells you when a name leads nowhere.

