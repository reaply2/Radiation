# Health and ammo cabinets
group: Things in the map
text: One click places the cabinets and the area that refills players.
also: Supplies, Health and ammo, Health cabinet, Ammo cabinet, misc_cabinet_health, misc_cabinet_supply, trigger_heal, trigger_ammo

![The place on the wall is shown before you click.](cabinets.png)

1. Press **Supplies** on the left, under Place.
2. Click a wall, or the floor beside one.

The cabinets stand at the wall and look away from it. The green field shows where players stand to get something.

## Settings above the map

| Setting | Meaning |
|---|---|
| Health, Ammo | One of them or both |
| The number | How much is in it before it is empty. It fills up again by itself. 400 health points and 20 clips are usual in the maps of the game |
| Never empty | It gives without end |
| On the map of the players | A sign on the command map, so that players find it |

## What you get

A cabinet alone does nothing. The editor makes what belongs to it: an area (`trigger_heal` or `trigger_ammo`) that is linked with the cabinet, so that its lights show how much is left. All of it is a group, so one click moves everything together.

## Good to know

- Both teams can use them. Put them where a team needs them, usually in its base.
- The game takes 18 signs and objectives together on the command map. When only two places are left, the cabinets come without a sign.
- To take a single part out of the group, click a second time on it. See [Groups](groups).
