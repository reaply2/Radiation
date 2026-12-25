# construct
Finishes a construction at once, as if an engineer had built it. The bridge stands when the round begins, or it is repaired when the tank has passed the first gate.

Everything that belongs to a construction happens: the crates vanish, the thing becomes solid, and its event **When it is built** runs.

- You name the `func_constructible`, not the crates and not the area around it.
- A player who stands where something appears dies.
- For something that stands from the first second, the tick **START_BUILT** in the Inspector is simpler.
see: built, setstate, destroyed

# constructible_class
Sets with one number how strong a construction or an explosive wall is. It is a set of values that the game keeps for three sizes:

| Class | Health | What destroys it | Build time | Points |
|---|---|---|---|---|
| 1 small | 350 | grenades and more | 2.5 seconds | 5 |
| 2 medium | 100 | satchel charges and dynamite | 5 seconds | 7.5 |
| 3 large | 100 | only dynamite | 7.5 seconds | 10 |

The charge for building goes from half a power bar for class 1 to one and a half for class 3. For most objectives in a map, class 3 is what players expect.

Afterwards you can change single values with the other nodes of this group. They must stand below this one, because it sets all of them again.

- Use it under **When the map starts** of the thing itself.
- The Inspector has a key with the same name. The game ignores that key when its value is 1, so for the small class this node is the right way.
see: constructible_health, constructible_weaponclass, constructible_duration, constructible_chargebarreq

# constructible_weaponclass
Decides which weapons can destroy the thing. 1 lets grenades, rockets and everything stronger do it. 2 needs a satchel charge of a covert ops or dynamite. 3 needs the dynamite of an engineer.

This is a choice about who is needed in the team. With 3 every attack needs an engineer who survives for 30 seconds. With 2 a single covert ops can do it in disguise.

- Put it below **Set how strong it is**, which changes this value as well.
see: constructible_class, constructible_health, dynamited

# constructible_health
Says how much damage the thing takes before it breaks. It must be more than 0.

One dynamite does about 400 damage close by, so with 350 one is enough and with 700 it takes two. A grenade does about 250 in the middle.

- The health counts only for weapons that are allowed. See **Set what destroys it**.
- Health of 0 or less stops the game, and the editor does not let you type it.
see: constructible_weaponclass, constructible_class, pain

# constructible_duration
Says how long one engineer needs to build it. Two engineers together need less time.

3 seconds are a small ladder, 10 seconds are a bridge under fire. Longer than 20 seconds is hardly possible while the other team shoots.

- The time is only one half of the price. The other one is the power bar, see **Set the charge to build**.
see: constructible_chargebarreq, constructible_class

# constructible_chargebarreq
Says how much of the power bar the building takes. 1 is the whole bar, 0.5 is half of it, 0 costs nothing, and 1.5 means that an engineer must wait for a new charge in the middle or two of them work together.

- A large value makes defenders happy, because there is a pause in which they can attack.
see: constructible_duration, setchargetimefactor

# constructible_constructxpbonus
Experience points for the engineer who finishes the construction. Players look for what brings points, so this is a quiet way to say what matters in your map.

The game gives 5 for a small thing, 7.5 for a medium one and 10 for a large one.

- On an explosive wall the value 5 has a second meaning: ET: Legacy then sends **When an explosive goes off** to it. Use another number if you do not want that.
see: constructible_destructxpbonus, exploded

# constructible_destructxpbonus
Experience points for the player who destroys the thing. It works for constructions and for explosive walls.

- The points go to the one whose weapon did it, usually the engineer with the dynamite.
- Do not give so much that players blow up their own chances for points.
see: constructible_constructxpbonus, constructible_weaponclass

# settankammo
Gives the gun of a tank exactly this number of shells. What it had before does not matter.

It is for tanks in which players sit and shoot. A tank that only drives along its path has no shells.

- You name the tank, a `script_mover` with a gun. If the name belongs to something else, the game stops with an error.
see: addtankammo, allowtankenter, mg42

# addtankammo
Gives the gun of a tank some more shells, up to a limit. A depot that the tank passes, or an ammunition crate that players bring.

- The limit is the number that it can have at most, not how many are added. Without it there is no end.
- It needs a tank with a gun, as **Set the tank's ammunition**.
see: settankammo, allowtankenter

# allowtankenter
Opens or closes the tanks of the map for players who want to get in. A tank that must first be repaired stays closed until then.

- It is for all tanks of the map together, not for a single one.
- Players who already sit inside stay there. See **Let players leave the tank**.
see: allowtankexit, mg42, settankammo

# allowtankexit
Decides whether players can get out of the tanks of the map. While the tank drives through a tunnel in which nobody could stand, close it.

- It is for all tanks of the map together.
- Never forget to open it again. A player who cannot get out leaves the server.
see: allowtankenter, mg42
