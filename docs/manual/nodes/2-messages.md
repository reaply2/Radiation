# wm_announce
The text appears on the screen of all players, whatever team they are in, and it goes into the log of the server. It is the voice of the map: the gate opens, the bridge stands, two minutes left.

Several messages after each other move up and fade out, so a second one does not delete the first. Write short sentences that say what happened and where. Players read them while somebody shoots at them.

The text can have colours. `^1` begins red, `^2` green, `^3` yellow, `^4` blue, `^7` white, and there are many more. Mark some words in the settings and click a colour, or type the codes. The node, the test run and the preview show how it looks.

- An empty text stops the game. The editor marks it red before that can happen.
- Omni-bot listens to these texts, letter by letter, with the colour codes. When you change one that bots react to, the Bots window shows it as a problem and takes over the new text for you.
- Quotation marks inside the text end it, because the text itself stands in quotation marks. The editor does not let you type them.
- For one team, or for a text in the middle, take **Show a message in the middle**.
see: wm_announce_icon, big_message, countdown

# wm_announce_icon
The same as a message to everyone, with a small picture in front of it. The picture helps, because players see from the corner of the eye what kind of news it is before they read it.

Dynamite, construction, mines, objective, destruction and team are the useful ones. The game uses the same pictures for its own messages, so take the one that players already know: dynamite for something that will explode, construction for something that was built.

- The pictures from 8 on exist only in ET: Legacy. In the original game such a number stops the map. The editor warns you when your game is the original one.
- Everything else, such as colours and bots, is the same as for **Show a message to everyone**.
see: wm_announce, wm_objective_status

# big_message
Large text in the middle of the screen, for everybody or for one team only. This is the node for orders: "Defend the bridge!" for the Axis and "Take the bridge!" for the Allies are two nodes.

A script of this game cannot do this by itself. There is an entity for it, the `target_print`, and the editor puts one into the compiled map for each of these nodes. You see nothing of it in your map.

- It fades after a few seconds. What players need for longer belongs into the list of objectives or into the briefing of the release.
- It covers the view for a moment. Do not send it again and again, and never in the middle of a fight that has nothing to do with it.
- For a text that only the player sees who just spawned or came near, use **Tell them** in the settings of those events.
- Compile the map again after you add it.
see: wm_announce, player_spawned, player_near

# playsound
A sound that comes from the thing whose script this is. A gate that squeaks, a radio that speaks, a motor that starts. Players hear it louder when they are close, and from the right direction.

The setting takes a sound file, such as a `.wav` or `.ogg` of the game or of your own map, or the name of a sound script. Sound scripts are lists of names in the folder `sound/scripts`, which can choose one of several files. The list beside the setting shows both, and a click plays them.

**Repeat until Stop the sound** makes a sound without end. A thing can have one repeating sound at a time. A new one takes the place of the old one. **Loudness** goes up to 255, which is what the game uses for its own sounds.

- The thing must be close to the players who should hear it. For everybody there is **Sound for everybody**.
- The sound comes from the origin of the thing. A large gate without an origin brush can sound as if it was in the corner of the map.
- The files must be in the release. The editor finds the sounds that your script uses and packs them.
see: stopsound, sound_at, sound_all, wm_teamvoiceannounce

# stopsound
Ends the repeating sound of the thing whose script this is. A sound that plays only once goes on to its end, whatever you do.

One thing cannot silence another. When a button should stop the alarm at the tower, the button tells the tower with **Tell something**, and the script of the tower has this node.

- Nothing happens when no sound repeats, so you can use it to be on the safe side.
see: playsound, disablespeaker

# sound_all
A sound that has the same loudness everywhere in the map. Sirens, a horn at the start, thunder. You can limit it to one team.

The editor puts an invisible loudspeaker into the compiled map for it. That is why you can choose any sound, and why the map must be compiled again after you add the node.

- Long sounds play to the end. There is no way to stop one, so for music take **Start music**.
- For voices of the headquarters, **Play a sound to a team** needs nothing in the map.
see: playsound, wm_teamvoiceannounce, mu_start

# sound_at
A sound at any place, without a script for that place. Pick a thing with a name, and the sound comes from its middle. An empty `info_notnull` is enough when nothing else stands there.

**Distance** says how far one can hear it. 1250 is the usual value of the game and fills a large hall. For a small thing such as a creaking board take 400. For a church bell take 4000.

- The place does not move. When the thing is a truck that drives, the sound stays where the truck stood in the editor. For a sound that drives along, use **Play a sound** in the script of the truck.
- Compile the map again after you add it.
see: playsound, sound_all

# fadeallsounds
Turns down everything that players hear, over some time, or brings it back. Large explosions, a scene before the end of the round, or a moment of silence before the attack.

It works for all players and for all sounds together, also for steps and shots. That makes it strong, and it is a mistake that players notice at once when the sound does not come back.

- Every **down** needs an **up**. Put both into one chain with a short wait in between, and make sure that nothing can cut this chain short. A chain in `game_manager` or below **Now and later** is safe.
- The time must not be 0, because the game would stop. Take at least 50 milliseconds.
see: mu_fade, stopsound, later

# mu_start
Music that begins and repeats until you stop it. It plays for all players with the same loudness everywhere. The time for fading in lets it come softly.

The game has one music at a time. When you start another one, the first ends.

- Many players turn off music in the settings of the game. Never hide something important in it, such as the only sign that time is running out.
- Use music that you may give away. The file becomes a part of your release.
- For a normal sound that everybody hears take **Sound for everybody**.
see: mu_stop, mu_fade, mu_queue, mu_play

# mu_play
Plays a piece of music one time from beginning to end. Good for a short fanfare when an objective falls.

The game reads the time for fading in, but does nothing with it. The editor keeps the setting, because scripts of other maps have it.

- When other music repeats at that moment, it ends. Use **Play this music next** when it should follow instead.
see: mu_start, mu_queue

# mu_queue
Puts a piece of music in line. It begins when the current one is over, without a gap.

A typical use is a short beginning followed by a part that repeats: **Play music once** with the beginning, and right after it this node with the main part.

- When the current music repeats, the change comes at the end of its present round.
- Only one piece can wait in line. A second node takes the place of the first.
see: mu_play, mu_start

# mu_fade
Changes how loud the music is, in the time that you say. 0 is silent, and just below 1 is full.

Bring the music down while an important message is spoken, and back up when it is over.

- The value 1 itself is refused, and the game stops with an error. Use 0.99 for full volume. The editor does this for you when you type 1.
- It works only on music, not on other sounds.
see: mu_start, mu_stop, fadeallsounds

# mu_stop
Ends the music. With a time it becomes softer until it is gone, which sounds much better than a sudden stop.

- 2 seconds are a good value.
- Nothing happens when no music plays.
see: mu_start, mu_fade

# enablespeaker
Large maps of the game have a file with all their loudspeakers, `sound/maps/<name of the map>.sps`. It is made inside the running game with the speaker editor of the game, and it is not part of the `.map` file. This node turns one of those speakers on.

It does not work for a `target_speaker` that you placed in this editor. That is another kind of loudspeaker. For those, **Use an entity** switches them on and off.

- The name is the targetname that the speaker has in that file.
- When the name is unknown, nothing happens and nobody tells you.
see: disablespeaker, togglespeaker, alertentity

# disablespeaker
Turns off a loudspeaker that stands in the speaker file of the map (`.sps`). The sound ends at once.

It does not work for a `target_speaker` that you placed in this editor. Take **Use an entity** for those.

- Useful for things that break: the generator explodes, and its hum ends.
see: enablespeaker, togglespeaker, alertentity

# togglespeaker
Turns a loudspeaker of the speaker file (`.sps`) on when it is off, and off when it is on.

It is short, but you must know how it is at the moment. When two things can switch the same speaker, take the nodes that say **on** and **off**, because those always end in the state that you want.

- It does not work for a `target_speaker` that you placed in this editor. Take **Use an entity** for those, which also switches.
see: enablespeaker, disablespeaker, in_turns

# wm_teamvoiceannounce
The players of one team hear a sound, wherever they are. The headquarters speaks: "The bridge is built", "They have the documents".

The game has many recorded voices for both teams. They have names that begin with `axis_hq_` and `allies_hq_` in the sound scripts, and the list of the setting shows them. Your own recordings work as well.

- Nearly always there are two nodes, one for each team, with different words: good news for one is bad news for the other.
- Voices follow each other when several come at the same time. Do not send more than one per event.
see: wm_voiceannounce, wm_addteamvoiceannounce, sound_all

# wm_voiceannounce
One of the fixed messages that the game itself uses, such as "We need an engineer". You choose from a list and cannot add anything to it.

It speaks in the voice of the right team and shows the message in the way that players already know from other maps.

- `SYS_NeedLT` exists only in the original game, and `SYS_NeedFieldops` only in ET: Legacy. They are the same order. The editor warns when the wrong one is chosen for your game.
- For your own words take **Play a sound to a team**.
see: wm_teamvoiceannounce, wm_announce

# wm_addteamvoiceannounce
Every team has a list of orders. Players hear it when they join, and again when they ask for it. This node puts one sound on that list.

Think of it as the spoken form of the list of objectives. At the start of the map you add "Build the bridge" for the attackers. When the bridge stands, you remove it and add "Escort the tank".

- It only adds the sound. To play it at once for the players who are already there, put **Play a sound to a team** below it.
- A team can have at most 16 sounds in its list.
see: wm_removeteamvoiceannounce, wm_teamvoiceannounce, wm_objective_status

# wm_removeteamvoiceannounce
Takes a sound from the list of orders of a team, because the order is done.

- The sound must be written exactly as it was added. The list of the setting shows the ones that your script adds.
- Players who join later hear only what is still on the list, so forgetting this node gives them old orders.
see: wm_addteamvoiceannounce
