# spawn
Every script name in the map gets this event one time, right when the round begins. It is the place for everything that must be true from the first second: doors that begin open, things that begin hidden, the time limit, the number of objectives, the respawn times and the winner if nobody does anything.

The name of this event confuses many people. It has nothing to do with a player who appears at a spawn point. It is the thing itself, such as the gate, that "spawns" into the map. For players there is the event **When a player spawns**.

The game brings the things of a map to life one after the other. When this event of the gate runs, the alarm lamp may not exist yet, and a node that looks for the lamp finds nothing. That is why nearly every map of the game begins with a wait of a fraction of a second before it touches other things. The settings of the match have the opposite rule: the number of objectives must be told before that wait, because players may already be looking at the list.

- Runs again at the start of every round, because the map is loaded fresh.
- A new round also sets all numbers back to 0.
- Create an entity works only here, and only before the first wait.
- Several things may have the same script name. Each of them runs this event for itself, with numbers of its own.
see: player_spawned, wait, after, wm_number_of_objectives

# trigger
This is the way in which things in a map talk with each other. One script says a word with **Tell something**, and every thing that listens for exactly this word begins to run. The word is yours to choose. Take one that says what should happen, such as `open`, `alarm_on` or `step_two`, and not `trigger1`.

Think of it as a function with a name. The mat at the door knows nothing about motors and markers. It only says `open` to the gate. The script of the gate knows how a gate opens. When you later add a button that does the same, the button also says `open`, and nothing in the gate has to change.

The same event also answers to three other callers. A `target_script_trigger` in the map can send a word when a button or a trigger uses it. The game sends some words by itself, such as `stolen` when somebody takes the documents, and those have nodes of their own in the group Events. The ready-made objectives use words too.

- Capital letters do not matter, but every other letter does. The editor draws a violet line from the Tell node to this event when the names fit. No line means that nobody listens.
- When the same word is listened for twice under one script name, only the first one runs. The editor warns about the second.
- The word reaches things that exist. A thing that was removed or killed does not hear it any more.
- While this event waits, a new event of the same thing that also waits throws the rest of this one away. Read [How a script runs](script-rules).
see: trigger#action, gate, call, thing_used

# activate
The most used event of all: somebody walked into an area. In the map that is a `trigger_multiple`, an invisible box that fires again and again, or a `trigger_once`, which fires one time in the round. The third thing that sends this event is a `func_invisible_user`, an invisible box in front of which a player presses the use key.

Nothing else sends it, and that is the most common reason for a script that stays silent. A door, a button, a lever or an item never gets this event, however often a player uses it. For those take **When something is used**, which works with all of them.

You can limit it to one team with the setting. ET: Legacy tells the script which team the player is in. The original game does not tell it for areas, so there "Only for this team" never fits and the event stays silent. When your map should work in both games, leave the setting empty and tick **AXIS_ONLY** or **ALLIED_ONLY** on the area itself in the Inspector. Both games obey that.

- A player who stands in the area sets it off again and again, many times each second. The key `wait` of the area does not change that. It only slows down what the area targets. A chain that waits below this event is therefore started again all the time. Put **Not too often** first when something should happen once per visit.
- A `trigger_once` sets it off one time and is gone afterwards.
- The area does not need a floor or walls. It must only touch the players, who are 36 units wide and 72 high.
- The Inspector can also limit the area to one class, for example only engineers.
- Bots set it off as well, unless the area has the tick **NOBOT**.
see: thing_used, player_near, cooldown

# death
Something came to its end. For a `func_explosive`, which is a wall, a crate or a tank of fuel that blows up, it runs in the moment of the explosion. For a vehicle it runs when its health is gone. For documents that players carry it runs when they were delivered, which looks odd but is how the game does it.

This is where you say what the destruction means: a message to everyone, an objective that is done, a new way for the attackers, a spawn point that moves. The wall itself needs no help. It breaks, throws its pieces and disappears without a script.

- Things without health never get it. Give a wall that should break the key `health`, or make it with the ready-made objective **Blow up a wall**.
- Something that engineers built gets it too, when it is blown up. Whatever **When it is built** allowed must be taken back here: the way for the tank is closed, the spawn point goes back. A frequent mistake in maps is a bridge that gives a spawn point when it is built, but nobody takes it away when it falls.
- **Destroy an entity** in another script also sets it off, but not for something that engineers built. That goes away without this event, so tell the script yourself. **Show, hide or switch off** and **Remove this entity** do not.
- A vehicle without the tick **RESURECTABLE** leaves the map at once. A wait below this event never ends then. Tell `game_manager` to do everything that takes time, because that one never dies.
see: destroyed, pain, kill, dynamited

# pain
Use this to show damage in steps. A tank has 1200 health. At 600 it begins to smoke, at 200 the crew warns everybody. You give the number, and the event runs in the moment in which one hit takes the health from this number or more to less than it.

It runs once for each time the health falls through the number, not with every bullet. When the thing is repaired and damaged again, it can run again. One large explosion can jump over several numbers at the same time. The game then runs only the first of the events that fit, from the top of the script, so put the lowest number first if that one is the most important.

- The number must be lower than the health at the start. A crate with 100 health can fall below 100, 50 or 1, but never below 200.
- To see the health of a thing, select it in the map and look at `health` in the Inspector. For constructions and explosive walls the script can set it with **Set the health**.
- For the end of the thing use **When it is destroyed or dies**. This event also runs with the last hit when the health passes the number.
see: death, smoke, constructible_health

# buildstart
An engineer began to work with the pliers. It runs with the first bit of building, long before the thing is finished, and it is a good place to tell the defenders that something is going on.

A construction can have one stage or up to three before the last one. The setting says which stage you mean. For a simple bridge there is only `final`. Without a setting it runs for every stage.

- Only the `func_constructible` itself gets this event. The crates and the area around them do not.
- When the engineer walks away and the work falls apart, the next attempt sends it again. Put **Not too often** in front of a message.
- The game shows a message of its own when a construction is finished, not when it begins.
see: built, decayed, failed, cooldown

# built
The construction is finished and stands in the map. Here you say what is possible now: a way for the tank, a new spawn point, an objective that is done.

With several stages the names are `stage1`, `stage2` and so on, and always `final` for the last one. A construction with one stage sends only `final`. When you leave the setting empty, the nodes run after every stage.

The solid bridge appears by itself, and so do the crates that vanish. You do not need Show or hide for them. What the game cannot know is the meaning, and that is what this event is for.

- The team that did not build it can blow it up later if it is allowed to. Then **When a construction is blown up** runs, and afterwards this event can run again. When something should happen only the first time, put **Only once** below it.
- **Build it now** in another script also finishes a construction, and this event runs for it as well.
see: destroyed, buildstart, construct, wm_objective_status

# decayed
Nobody goes on building, and after some seconds the started work falls apart. The game takes away the stage and sends this event. The setting says which stage was lost.

Most maps do not need it. It is useful when **When building starts** switched something on, for example a lamp or a warning, that must be switched off again when nothing came of it.

- It does not run when a finished bridge is blown up.
- **When building fails** comes together with it. Take one of the two.
see: failed, buildstart, destroyed

# destroyed
One stage of a construction was blown up, and an earlier stage is still there. Only a `func_constructible` with the key `desstages` has such stages.

- A bridge, a barrier or a command post without that key gets **When it is destroyed or dies** instead, and so does the last stage of one with it. The checks tell you when this event can never run.

- A wall that nobody builds is a `func_explosive`. It gets **When it is destroyed or dies** instead.
- In ET: Legacy the area around the thing, the `trigger_objective_info`, gets this event too, without a stage. The original game does not send that. Use the one of the construction itself, which works in both.
- The stage `stage1` is never sent when something is destroyed. The editor does not offer it for that reason.
see: built, death, constructible_weaponclass

# failed
The attempt to build ended without a result. The game sends it together with **When an unfinished build falls apart**, but without telling the stage.

It is the simpler of the two. Take it when you only want to know that nothing came of the work, and take the other one when the stage matters.

- Only a `func_constructible` gets it.
- Players often stop and go on, so do not show a large message here. A sound at the place is enough.
see: decayed, buildstart

# dynamited
Dynamite was planted and armed. From now on there are 30 seconds until it explodes, so this is the place for a siren, a message for the defenders or a countdown.

The event goes to the area around the wall, which is the `trigger_objective_info`, when there is one. That is why the script name must be on the area. When you make the objective with **Blow up a wall**, everything is named for you. For something that engineers built, the construction itself gets the event.

The game always shows a message of its own that says where dynamite was planted. It uses the key `track` of the area for the name of the place.

- Both teams run the same event, and the game does not say who planted it.
- Several dynamites send it several times. **Count the dynamite on something** tells how many there are.
- The explosion itself is **When it is destroyed or dies** or **When a construction is blown up**.
see: defused, death, countdown, accum set_to_dynamitecount

# defused
An engineer of the other team made the dynamite harmless. End here what **When dynamite is planted** began: stop the siren, and tell the attackers to try again.

One defused dynamite does not mean that all danger is over, because there may be a second one. If this matters, count: add 1 when dynamite is planted, take 1 away here, and stop the siren only at 0.

- It goes to the same thing as **When dynamite is planted**.
- The game names no team here. The words `axis` and `allies` behind it are ignored, so two events, one for each team, cannot work. Only the first one ever runs.
see: dynamited, stopsound, accum inc

# exploded
This event was added for bots, so that they learn that an explosive wall is gone. The game sends it only when the explosive gives exactly 5 points for building, a number that no wall has by itself. You must set it with **Set the XP for building** under **When the map starts** of the same thing.

For a map that you make yourself there is no reason to use it. **When it is destroyed or dies** runs in the same moment, needs no preparation and works in the original game too.

- Only ET: Legacy with Omni-bot sends it.
- When you find it in the script of another map, leave it there, because the bot files of that map may need it.
see: death, constructible_constructxpbonus

# mg42
A player took the gun of a tank, or left it. Choose **mount** or **unmount** in the setting. With it you can show who controls the tank, let it drive only while somebody shoots from it, or give a message to the defenders.

It works only for a tank, which is a `script_mover` with a gun on it. A machine gun that stands on the ground, the `misc_mg42`, never sends it, even though its name fits so well.

- When the player is killed at the gun, **unmount** comes as well.
- A new player can take the gun immediately after that. Do not use long waits below it.
see: allowtankenter, settankammo, attachtotag

# rebirth
A wreck is a vehicle again. Here it begins to drive again, the smoke ends and the crew says that it goes on.

Two things are needed. The `script_mover` needs the tick **RESURECTABLE** in the Inspector, because without it the vehicle is gone for good when it is destroyed. And something must bring it back with **Use an entity**. The usual way is a construction beside the wreck: engineers repair it with their pliers, and **When it is built** uses the tank. In such maps **When it is destroyed or dies** stops the tank, and **When a wreck is repaired** lets it go on.

- The vehicle gets back the health that it had at the start.
- It does not remember where it was going. Keep the number of the last reached point in a number of the script, and let **Choose by number** decide which part of the path comes next.
see: death, switch, followspline

# player_spawned
Somebody comes into the game at a spawn point: at the start, after dying, or after changing the team. The game has no event of its own for this that works in a match. The editor makes it possible by adding invisible things to the compiled map that every spawn point uses.

You can limit it to one team. The setting **Tell them** shows a text in the middle of the screen, and only the player who just spawned sees it. For an order such as "Build the bridge!" that is all you need, without any node below it.

The nodes below it run for the whole map, not for one player. A script of this game cannot remember who set something off. **Show a message to everyone** below this event is therefore seen by everybody, each time that somebody spawns. With 20 players that is a lot of messages, so put **Not too often** in between.

- When somebody else spawns while the nodes wait, they start again from the top.
- Compile the map again after you add this event, because it needs the invisible things in the map.
- In another editor or without compiling here, the event stays silent.
see: big_message, cooldown, spawn, event playerstart

# player_near
A box around a thing in the map. When a player comes into it, the nodes run. It is the quick way to an area: no need to draw a `trigger_multiple`, just pick the thing and say how far.

The distance goes from the middle of the thing to each side. A player is 36 units wide and 72 high, a normal room is about 512 long. 128 means close by, 256 means in the same part of the room.

You can let only one class set it off. A mine field that only engineers notice, or a radio that only covert ops can use, need nothing more. **Tell them** shows a text only to the player who came near.

- The box does not move. When the thing is a gate that slides away, the place where it stood in the editor counts.
- Walls do not stop it. Somebody on the other side of a thin wall is near too.
- **Pause** says how many seconds must pass before it can run again. -1 means only once in the round.
- Compile the map again after you add or change it.
see: activate, thing_used, hurt

# thing_used
Everything that a player can press, touch or take: a button, a lever, a door, a trigger, an item such as ammunition, and also an explosive wall that breaks. Pick the thing in the map, and the nodes below run each time.

This is the event that people look for when they try **When a player uses it** with a button and nothing happens. The game gives buttons no event. The editor lets the button use an invisible helper that has one.

- When the thing already uses something else, for example a door, it keeps doing that. The script comes in addition.
- The thing needs a name (`targetname`). **Pick** gives it one when it has none.
- Compile the map again after you add it.
- A door that is used by a player who only walks into it counts as well.
see: activate, player_near, in_turns

# every
A clock for the whole round. The nodes below run again and again with the same time between them. Planes that fly over, a bell each five minutes, a slow change of the fog, new ammunition: all of this needs no player who sets it off.

The first time comes after the first interval, not at once. When it should also happen at the start, join the same nodes with **When the map starts**.

- It never stops. For something that ends after some rounds take **Repeat**, and for something that can be switched off put a **Gate** below it.
- Keep the nodes below shorter than the interval. If they still wait when the next time comes, and that one waits too, the rest of the first is lost.
- Compile the map again after you add it.
see: loop, gate, after

# after
One time in the round, a fixed time after the start. Reinforcements arrive, a gate opens in any case, the last two minutes begin.

You could also put a long wait below **When the map starts**. The difference is what happens in between: a long wait can be thrown away by another event of the same thing, and then the reinforcements never come. This event has a place of its own, and nothing can disturb it.

- When the warmup is over, the game loads the map again. All waits begin new then, so the time counts from the real start of the round.
- Compile the map again after you add it.
see: every, wait, countdown

# number_becomes
It watches a number of the script. In the moment in which the comparison becomes true, the nodes run. Three radars are destroyed, five flags are taken, the score is 10.

It runs once for each time the comparison changes from false to true. A number that goes from 2 to 3 and then to 4 sets off "at least 3" one time. If it falls to 2 and rises again, it runs a second time.

The number must be shared by all scripts, because this event belongs to nobody. In **Variables** you can see which numbers are shared. A number of one thing alone is not visible from here.

- It looks at the places in your script where the number is changed. A change that somebody makes by hand in the console is not seen.
- For things that happen in any order, **When all have happened** does the same without a number.
see: globalaccum inc, all, until

# trigger timelimit_hit
The clock of the round stands at zero. The game sends this word to `game_manager` and ends the round right after it. What you do here must therefore be quick: choose the winner, mark the objectives, and no wait.

Without this event the winner is the last one that was set with **Set the winner**. Most maps set the defenders as winners under **When the map starts**. Then the time limit is a win for them and nothing else is needed. Use this event when the answer depends on the round, for example the team with more flags.

- A wait below it never ends, because the round is over.
- The game does not send it in a mode without a time limit.
see: wm_setwinner, wm_set_round_timelimit, compare

# trigger axis_object_stolen
Somebody took the objective of the Axis, so an Allied player carries it now. The game sends this to `game_manager`, whatever the objective is called.

Older maps use it because it needs no name. It cannot tell two objectives apart. When your map has more than one thing to steal, use **When: This objective is stolen** at the thing itself.

- The game shows its own message with the name of the thing, which is the key `message`.
- When the carrier dies and somebody else picks it up, it runs again.
see: trigger stolen, trigger axis_object_returned, trigger axis_object_dropped

# trigger allied_object_stolen
Somebody took the objective of the Allies, so an Axis player carries it now. The game sends this to `game_manager`, whatever the objective is called.

It fits a map in which the Axis attack. With several things to steal it cannot say which one it was, so use **When: This objective is stolen** at the thing itself.

- The game shows its own message with the name of the thing, which is the key `message`.
- When the carrier dies and somebody else picks it up, it runs again.
see: trigger stolen, trigger allied_object_returned, trigger allied_object_dropped

# trigger axis_object_returned
The objective of the Axis is back at its place. An Axis player touched it after it was dropped, or it lay on the ground for too long and the game brought it back.

Take back here what the theft began: end the alarm, close the way out, mark the objective as open.

- It goes to `game_manager`. **When: This objective is returned** goes to the thing itself and works with several objectives.
see: trigger returned, trigger axis_object_stolen

# trigger allied_object_returned
The objective of the Allies is back at its place. An Allied player touched it after it was dropped, or it lay on the ground for too long and the game brought it back.

Take back here what the theft began: end the alarm, close the way out, mark the objective as open.

- It goes to `game_manager`. **When: This objective is returned** goes to the thing itself and works with several objectives.
see: trigger returned, trigger allied_object_stolen

# trigger axis_object_dropped
The Allied player who carried the objective of the Axis died, and it lies on the ground. Now the Allies can pick it up again, or the Axis can bring it back.

It is a good moment for a short message to both teams, because whoever comes first decides the round.

- It goes to `game_manager`. **When: This objective is dropped** goes to the thing itself.
- Nothing is decided yet, so do not take back the alarm here. Do that when it is returned.
see: trigger dropped, trigger axis_object_returned

# trigger allied_object_dropped
The Axis player who carried the objective of the Allies died, and it lies on the ground. Now the Axis can pick it up again, or the Allies can bring it back.

It is a good moment for a short message to both teams, because whoever comes first decides the round.

- It goes to `game_manager`. **When: This objective is dropped** goes to the thing itself.
- Nothing is decided yet, so do not take back the alarm here. Do that when it is returned.
see: trigger dropped, trigger allied_object_returned

# trigger stolen
This event belongs to the thing that is carried: documents, gold, a radio part. An enemy took it and runs away with it. Because it goes to the thing itself, each objective of the map can have its own answer.

Use it to help both sides understand what is going on. Ring an alarm at the place, open the gate that leads to the goal, or start the engine of the truck that waits for the gold.

- The thing is a `team_CTF_redflag` or a `team_CTF_blueflag`, whatever its model shows. The ready-made objective **Steal documents** makes it with all that belongs to it.
- It also runs when somebody picks it up from the ground after the first carrier died.
see: trigger returned, trigger dropped, trigger captured

# trigger returned
The objective is back at its place, because its owners touched it or because it lay on the ground for too long. Put here what undoes **When: This objective is stolen**.

Many maps forget this event. Then the gate stays open for the rest of the round after the first attempt, or the alarm never ends.

- The time until it goes back by itself is decided by the game.
- It does not run at the start of the map, only after it was away.
see: trigger stolen, trigger dropped

# trigger dropped
The carrier died, and the objective lies where they fell. The next one who touches it decides: an attacker goes on with it, a defender brings it home.

- Picking it up again sends **When: This objective is stolen** once more.
- When it falls into a place where nobody can go, the game brings it back after a while, and **When: This objective is returned** runs.
see: trigger stolen, trigger returned

# trigger captured
The objective was carried to its goal. For the attackers this is the great moment, and usually the round ends here or the next part begins.

The goal is an area in the map, a `trigger_flagonly` or `trigger_flagonly_multiple`. The area sends its own events, but this one goes to the documents themselves, so you know which of several objectives arrived.

- The thing also gets **When it is destroyed or dies** in the same moment. Use only one of the two, or the points count twice.
- With several objectives count them, and let **A team wins** come when the last one has arrived.
see: trigger stolen, win, all

# trigger axis_capture
Somebody of the Axis touched a flag or checkpoint, and it belongs to them now. The game changes the flag itself. What it means for the map is up to your script: spawn points, messages, a gate.

It goes to the flag, which is a `team_WOLF_checkpoint`.

- It can also run when the flag already belonged to the Axis, for example with the very first touch. Remember the owner in a number and stop when nothing changed. The ready-made objective **Capture a flag** does that for you.
- The flag also moves the spawn points around it when they are part of it.
see: trigger allied_capture, setautospawn, accum set

# trigger allied_capture
Somebody of the Allies touched a flag or checkpoint, and it belongs to them now. The game changes the flag itself. What it means for the map is up to your script: spawn points, messages, a gate.

It goes to the flag, which is a `team_WOLF_checkpoint`.

- It can also run when the flag already belonged to the Allies, for example with the very first touch. Remember the owner in a number and stop when nothing changed. The ready-made objective **Capture a flag** does that for you.
- The flag also moves the spawn points around it when they are part of it.
see: trigger axis_capture, setautospawn, accum set
