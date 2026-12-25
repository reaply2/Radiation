# changemodel
Gives the thing another model. A whole tank becomes a wreck, a full shelf an empty one, a crate a broken crate.

The place, the angles, the name and the script stay. Only the look changes. The new model has its own size, so a wreck that is modelled around another middle can jump a little or sink into the ground. Try it in the game once.

- It changes the thing whose script this is.
- The game loads the model at that moment. If it is the first time, the picture can stop for a blink. A hidden copy of the model somewhere in the map loads it before.
- What stops players does not come from the picture. A `script_mover` keeps its own body.
- The editor puts the model into the release, because it finds it in your script.
see: setmodelfrombrushmodel, remapshader, setstate

# setmodelfrombrushmodel
Gives the thing the shape of brushes that you built elsewhere in the map. A wall becomes a wall with a hole, a tower becomes a ruin, and you built both with the ordinary tools.

The other shape must be a `func_brushmodel`. That is a special thing: the game takes it out of the map at the start and only remembers its brushes. You can put it into a box outside of the map, where nobody sees it. Everything else as a source stops the game with an error, and the editor says so.

**Let players walk through** makes the new shape only a picture. **Decide by its origin who can see it** is for shapes that reach into another room. The game then uses the origin to decide whether it is drawn. Leave both off unless something looks wrong.

- Build both shapes in the same position to their origin, or the new one stands beside the old place.
- The pieces of a building in several stages work the same way.
see: changemodel, setstate, construct

# playanim
Plays pictures of the model of this thing one after the other, from the first to the last that you name. A model with several frames is made in a modelling program: a flag that waves, a crane that lifts, a hatch that opens.

The script waits until the last frame is there. Only with **Repeat** and `forever` it goes on at once. Instead of forever you can say for how many milliseconds it repeats, or `untilreachmarker`, which means until the movement that it does at the same time is over. That is made for wheels and tracks: they turn as long as the vehicle drives.

**Speed** is in pictures per second. 20 is what the game uses when you say nothing.

- The last frame must be higher than the first. To play something backwards you need the frames in the other order in the model.
- A model with one frame does not move. The Assets panel shows how many frames a model has.
- For a lamp, a bush or a machine that stands at its place, **Start a model animation** is easier.
see: startanimation, gotomarker, freezeanimation

# startanimation
Lets a `misc_gamemodel` move without an end: a waving flag, a turning radar, a machine at work. You say where the pictures begin, how many there are, and how fast they go. The script does not wait.

When you place ten flags of the same model, it looks odd when all of them wave in step. The game therefore begins each one at a random picture. **Begin at the first frame** turns this off, for things that must fit together. **Play once** stops after the last frame. **Do not smooth between frames** shows hard steps, for example for a sign with letters.

- It works only for a `misc_gamemodel`. The ordinary `misc_model` becomes a part of the map when it is compiled and can never move.
- The number of frames counts from the first one: first 10 and 20 frames plays 10 to 29.
see: freezeanimation, unfreezeanimation, playanim

# freezeanimation
Holds an animation at the picture that it shows now. The generator stops, the flag hangs still.

- It keeps its place in the animation. **Go on with the animation** continues from there.
- It works on the animation of the thing whose script this is.
see: unfreezeanimation, startanimation

# unfreezeanimation
Lets an animation go on that **Freeze the animation** stopped, from the same picture.

- Nothing happens when it was not frozen.
see: freezeanimation, startanimation

# remapshader
Shows another texture everywhere where a certain one is in the map. A lamp goes on because its dark glass becomes a bright one. A map on a wall shows a new front line. A screen changes its picture.

It works on the name of the texture and not on a place. All surfaces of the map that have the old texture change at the same time. That is why you should give a lamp that you want to switch its own texture, which is used nowhere else.

The players see nothing until **Show swapped textures** comes. That lets you swap several textures and show all of them in the same moment.

- To go back, swap the old name to itself: the old texture is shown as itself again.
- The light in the room does not change, because the compiler painted it into the walls. For real light that switches, look at the kind of light with a style and a targetname.
- The names are written without the ending of the file, such as `textures/my/lamp_off`.
see: remapshaderflush, setstate, startanimation

# remapshaderflush
Sends all texture swaps to the players. Without it, **Swap a texture** has no effect that anybody can see.

- Put it once at the end, behind all swaps.
- Players who join later get the swaps as well.
see: remapshader

# setglobalfog 0
Fills the whole map with fog of a colour that you choose, up to a distance at which nothing can be seen any more. The fog comes slowly over the time that you say: in the morning clear, at the end of the round grey.

The colour has three numbers from 0 to 1 for red, green and blue. A grey of 0.5 looks like fog, a dark blue like night, a yellow like dust. Click the colour field to choose it.

A distance of 1000 is thick, players see the other end of a room. 4096 is a hazy field, 10000 only softens the horizon.

- The change needs its time. A second change in the middle of the first one jumps.
- Fog hides the far parts of the map from everybody, so it changes who is stronger. Snipers need a clear view.
- Fog brushes with a fog texture are something else and stay as they are.
see: setglobalfog 1, every

# setglobalfog 1
Ends the fog that **Change the fog** made. The map gets back the fog that it has by itself, which is usually none.

- Needed only after the other node.
- The time works in the same way. 5 seconds and more look natural.
see: setglobalfog 0

# explosion
Fire, smoke, flying pieces and a bang at a thing in the map. You choose what flies around: wood, glass, metal, brick or rock.

**Damage** is 0 at the beginning, so that nobody is hurt. With a number the players near the middle lose that much health and the ones further away less, and the same number says how far it reaches. 100 health is what a player has, more or less, so 250 kills everybody close by.

This is a node of the editor. It puts an explosion of the game into the compiled map at the place that you chose.

- The thing at that place stays. Hide it with **Show, hide or switch off** in the same moment, and the smoke covers the change.
- A `func_explosive` explodes by itself when it is destroyed. It needs no node.
- Compile the map again after you add it.
see: setstate, shake, spawnrubble, smoke

# smoke
Smoke that rises from a thing until you stop it. A wreck, a chimney, a signal for the plane. The same node starts it the first time and stops it the next time.

**How wide it gets** makes the difference between a cigarette and a burning house: 32 is a chimney, 96 a good fire, 300 covers a house. 24 is the least.

- It needs nothing in the map except the place. A thing that moves does not take it along.
- When two events can reach the node, you lose count of whether it is on. Put **Only once** in front, or use two nodes.
- Thick smoke costs the game time. Two or three large ones at the same place are enough.
- Compile the map again after you add it.
see: explosion, hurt, remapshader

# shake
The view of all players shakes, as when bombs fall close by. The strength goes from 1, which one can just feel, to 10.

One or two seconds together with an explosion make a large difference to how strong it feels. More is only annoying, because nobody can aim.

- It is the same for everybody, near and far.
- Compile the map again after you add it.
see: explosion, sound_all

# hurt
A box around a thing in which players lose health. Gas, fire, electricity, water that boils. The first time that the script reaches this node the danger begins, and the next time it ends.

The size goes from the middle to each side, and the damage counts per second. 10 leaves time to run away, 50 does not.

- Show the danger. Players who lose health without a reason think of a cheat or a mistake in the map. **Smoke on or off** with the same place fits well.
- It hurts both teams.
- For a place that is always deadly, such as a deep hole, put a `trigger_hurt` into the map. It needs no script.
- Compile the map again after you add it.
see: smoke, player_near, gate
