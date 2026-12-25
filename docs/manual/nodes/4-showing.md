# alertentity
Uses a thing, as if somebody had pressed the button that belongs to it. What happens depends on the thing:

| Thing | What happens |
|---|---|
| A door | opens |
| An explosive wall | explodes |
| A `target_speaker` that repeats | goes on or off |
| Smoke, sparks and other effects | begin, or happen once |
| A `script_mover` with RESURECTABLE | comes back to life |
| A trigger or a relay | uses what it targets |

This makes it the bridge between the script and all the ready-made things of the game. When no node does what you want, look in **More things** for something that starts with `target_` or `func_`, place it, give it a name and use it from here.

There is one danger. No player stands behind this node. Things that want to give or do something to the player who used them have nobody then, and the game crashes. That is true for `target_kill`, `target_give` and a `target_print` for one player, also when a relay stands in between. The editor marks this red.

- All things with this name are used at the same time.
- It uses the thing directly. A button as target is not pressed, but its door opens when you name the door.
see: setstate, kill, enablespeaker, sound_at

# setstate
Shows a thing, hides it, or lets it look unfinished. This is the best way to let something appear in the middle of the round: place it in the map where it belongs, hide it under **When the map starts**, and show it when the time has come.

**default** means that it is there and works. **invisible** means that it cannot be seen, is not solid and does nothing. A hidden trigger does not notice anybody, a hidden spawn point is not used, a hidden machine gun cannot be taken. **underconstruction** can be seen but has no body, and is what the game itself uses for things that engineers are building.

When a solid thing appears in a place where a player stands, that player dies. The game does this so that nobody is caught inside. Dynamite and items at that place vanish. For something large, warn the players or wait until nobody is there.

- It works for all things with this targetname at once: a machine gun with its sandbags and its lamp can all be called `mg_nest`.
- It works for nearly everything, but not for a `light`. The compiler puts its light into the walls, and in the running game there is no light any more.
- When nothing has this name, nothing happens. The editor tells you.
- The thing keeps its script, its health and its numbers while it is hidden.
see: remove, kill, alertentity, construct

# kill
Destroys everything with this name, in the way that this kind of thing is destroyed. A tank gets its full damage, and its event **When it is destroyed or dies** runs. A construction breaks, but the game sends it no event when a script does this. Other things just vanish without an effect.

For a wall that should explode with fire and pieces, **Use an entity** is the better node.

- It cannot be undone in the round. For things that come back use **Show, hide or switch off**.
- The game does not ask whether damage is allowed. It also works for things that are protected.
see: alertentity, setstate, remove, spawnrubble

# remove
Takes the thing whose script this is out of the map. It leaves no trace, no sound and no pieces, and the game has one thing less to care about.

The game does it a tenth of a second later, so make this the last node. Whatever stands below it may run or not, and a wait never ends.

- It works only on the thing itself. To remove another one, tell it to do this.
- To be gone for a while only, use **Show, hide or switch off**.
see: setstate, kill, delete

# setdamagable
Decides whether shots and explosions hurt everything with this name. Many maps have an order: first the outer wall, then the inner one. Protect the second wall at the start, and allow damage when the first one is gone.

Players see it as well, because the bar with the health of the thing appears and disappears with this.

- Players who shoot at something that cannot be hurt believe that the map is broken. Tell them what is missing.
- 1 lets it be damaged, 0 protects it.
- **Destroy an entity** ignores the protection.
see: constructible_health, constructible_weaponclass, kill

# repairmg42
Repairs a machine gun that was shot to pieces, without an engineer. The defenders get their gun back when they hold the bunker for a minute, for example.

- It works only for a `misc_mg42`, and only when it is broken. A gun that is only damaged stays as it is.
- The gun gets its full health of 350 back.
see: setstate, mg42

# create
Puts a new thing into the map that you never placed: an ammunition pack, a marker, an effect. You write keys and values as in the Inspector, and `classname` and `origin` are nearly always among them.

ET: Legacy added this for people who want to change a map without its source. They write a script for a finished map and can add things to it. When you have the map open in this editor, place the thing with the mouse instead. You then see where it stands.

It works only under **When the map starts**, before any wait. The game reads new things only while it loads the map. Later it stops with an error. The editor marks that red.

- Only things without brushes can be made this way. A door or a trigger area needs a brush model that the map already has, such as `*5`.
- The original game does not know this node and would not load the map.
see: delete, set, setstate

# delete
Takes things out of the map whose keys fit. You give one or more keys with values, and everything that has all of them is gone.

Like **Create an entity** it was made for changing a finished map. "All things with classname `item_health_large` at this origin" removes one medical pack.

- Be exact. One key alone often fits more than you think. `classname` `trigger_multiple` would delete every area of the map.
- Only ET: Legacy knows it.
- In your own map delete the thing in the editor.
see: create, remove, kill

# set
Changes keys of the thing whose script this is while the map runs, as if you had written other values in the Inspector. The speed of a door, the `wait` of a button, the targetname of something.

Not every key makes a difference. Many things read their keys once, when they come into the map, and work with what they made of them. A light is the best example: another `light` value changes nothing. When you try a key and nothing happens, this is the reason.

- When a value never changes in the round, write it in the Inspector and leave this node out.
- It changes the thing itself, not another one. Tell the other one to do it.
see: create, changemodel, setdamagable

# spawnrubble
Throws pieces through the air: stones, beams, parts of a roof. The pieces are things of the kind `func_debris` that you build from small brushes. They are invisible until this node throws all of them that have the name.

Each piece must have a target, for example an `info_notnull`, and flies in its direction. The key `speed` says how fast, and 800 is the usual value. A piece without a target stops the map from starting, so connect each one. With ten or twenty pieces an explosion looks much better than with the standard ones.

- They are only for the eye. They hurt nobody and players walk through them.
- **Explosion** brings some flying pieces of its own and needs nothing in the map.
- The same pieces can be thrown again, as often as you like.
see: explosion, kill, shake
