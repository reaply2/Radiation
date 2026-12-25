# gotomarker
The most important node for everything that moves in a straight line: gates, lifts, bridges that turn down, crates on a crane. The thing flies from where it is to a marker, with the speed that you choose.

A marker is a `path_corner`, or any other thing with a targetname. The thing puts its own origin on the marker. For a gate made of brushes the origin is the middle of its **origin brush**, so one marker stands where the gate is closed and another where it is open. The tool **Path** and the group **Markers** in the list of things make them.

**Wait until it arrives** is the setting that decides whether your script works. Without it the next node runs at once, while the gate has just begun to move. That is right for a sound that begins together with the movement. But when the next node is another movement, the game ignores it, because a thing can only do one movement at a time. For open, wait, close you need the tick at both movements.

**Start slowly** and **Stop slowly** make heavy things look heavy. **Turn as the target is turned** also takes over the angles of the marker. This works when the marker is an ordinary thing such as an `info_notnull`, because a `path_corner` has no angles. **Move by the way between two markers** does not go to the marker. It measures the way from one marker to the other, and moves the thing by the same way from where it is now. One pair of markers can then serve ten gates.

- The speed is in units per second. A player runs about 250, and about 350 when sprinting. 100 is a calm gate, 40 is a heavy bunker door.
- The server can make all movers faster or slower with `g_moverScale`.
- Players who stand in the way are pushed or crushed. The movement does not stop for them.
- Only a `script_mover` or something like it moves. World brushes cannot.
see: followspline, setposition, faceangles, abortmove, halt

# faceangles
Turns the thing to angles that you give. A door swings open, a radar dish looks to the other side, a drawbridge comes down.

The angles say where it ends, not how far it turns. Yaw 90 means that it stands turned by 90 degrees from how it was built. A second node with yaw 90 does nothing, because it is already there. To go back, use 0. The thing always takes the shorter way: from 0 to 270 it turns by 90 degrees in the other direction. For a whole turn make two steps of 180, or use **Keep turning**.

Everything turns around the origin of the thing. For brushes that is the middle of the **origin brush**. Put it at the hinge of a door, or in the middle of a wheel.

This node always waits until the turning is done. Instead of a time you can write `gototime`. Then it takes as long as the last movement of the same thing took, which is how a thing can turn while it drives.

- Pitch is up and down, yaw is left and right, roll is sideways, like a head.
- For something that turns while the script goes on, use **Keep turning** or let another thing do it.
see: setrotation, gotomarker, stoprotation

# setposition
Puts the thing at a marker in one moment. Nobody sees it move. Use it for things that players should not watch: the train goes back to the start while it is hidden in the tunnel, the crate appears at the next depot.

It takes a `path_corner` first, and any other thing with that targetname if there is none.

- When the marker does not exist, the game stops with an error. The editor marks it before.
- The angles stay as they are. For those use **Turn to**.
- Do not put a solid thing on a place where players can stand. They get stuck in it.
see: gotomarker, setstate

# setrotation
The thing begins to turn and goes on without an end. A fan, a radar, the wheel of a mill. The numbers are degrees per second, so yaw 90 needs four seconds for one round.

The script goes on at once. The turning ends only with **Stop turning**.

- It turns around its origin, so brushes need an **origin brush** in the middle of the wheel.
- Only whole numbers count. For something very slow, 1 degree per second is the least.
- For a fan that always turns and never stops, a `func_rotating` needs no script at all.
see: stoprotation, faceangles

# stoprotation
Ends the turning that **Keep turning** began. The thing stays at the angle that it has in that moment, which can be any angle.

- To bring it to a certain angle afterwards, use **Turn to**.
see: setrotation, faceangles

# setspeed
The thing moves in a direction without a target, until something stops it. The three numbers are units per second along x, y and up. A stone that is thrown, a balloon that rises, a plane that crosses the sky.

**Fall as things do** adds the gravity of the game, so the thing flies in a curve and falls faster and faster. **Fall slowly** does the same with less. Neither of them ends on the ground: the thing falls through the floor and on. Hide it or stop it in time.

- Red is x, green is y and blue is z, as the arrows in the map show.
- For a movement with an end, **Move to** is easier and always arrives at the same place, also when the server is slow.
see: gotomarker, abortmove

# abortmove
The thing stops where it is, in the middle of its way. The rest of the script goes on.

A lift that stops when somebody presses the emergency button, a truck that halts when nobody is beside it.

- The next movement begins at this place. **Move to** needs no other setting for that.
- To stop everything else that the thing was doing as well, use **Stop moving and drop what was running**.
see: halt, resetscript, gotomarker

# halt
Stops the thing where it is, and also throws away everything else that its script was doing. What stands below goes on one frame later.

It solves a problem that every lift and gate has. The gate opens, waits five seconds and closes. In the fourth second somebody presses the button again. Now two chains want to move the same gate. With this node at the top of the event, the new chain always wins: the old one is gone, and the gate moves from where it is.

- **Drop what was running** does the same, but lets a movement go on.
- Turning and sounds are not affected.
see: resetscript, abortmove, trigger

# followspline
Drives a thing along a curve, as the tank and the truck of the game do. The way is made of points, and each point can have a bend. The tool **Path** draws them.

One node drives from the point that you name to the next one, and not further. A road with ten points needs nine of these nodes, one after the other, all with **Wait until it arrives**. The advantage is that you can do something at each point: stop, wait for players, play a sound, open a gate.

**Length** is for vehicles. Without it the thing looks exactly in the direction of the curve at its middle, which looks odd for a long truck. With it the game keeps two points on the way, the front axle and the back axle, with this distance between them. For a tank 128 is a good beginning.

**Lean over** tilts it sideways from one angle to the other while it drives, for a plane in a curve. **Lean in gently** and **Lean out gently** make the beginning and the end of that soft.

Direction 1 drives the same part backwards, from the next point to the named one.

- The thing jumps to the first point when it is not there. Begin the path where the thing stands.
- At a speed of 100 a part of 1000 units takes 10 seconds. **Wait until it arrives** counts that for you.
- When something breaks the chain in the middle, for example an event that also waits, the vehicle stops at the end of the part. **Problems** tells you where that can happen.
see: attatchtotrain, followpath, death, rebirth

# followspline accum
The same as **Follow a spline**, but a number of this thing decides the direction: 0 drives forwards, and everything else drives backwards.

The game got this for a train that goes to and fro. One chain of nodes then serves both directions.

- **If** with two nodes **Follow a spline** says the same and is easier to read a month later.
see: followspline, followspline globalaccum, accum set

# followspline globalaccum
The same as **Follow a spline**, but a number that all scripts share decides the direction: 0 drives forwards, and everything else drives backwards.

Take this form when somebody else decides, such as a lever in the control room that sets the number.

- The original game has 8 shared numbers. The editor counts them for you in **Variables**.
see: followspline, followspline accum, globalaccum set

# followpath
An older way to drive along points. The thing goes along the same points as with **Follow a spline**, but in small steps, and that can look rough.

It stays in the editor because many maps use it. For a new map take **Follow a spline**, which has the same settings and more.

- One node drives one part, from the named point to the next.
- **Wait until it arrives** and **Length** work as for the spline.
see: followspline

# attachtotag
Fixes the thing to a point of a model, and from then on it goes along with it in every direction. A turret on a tank, a gun on a jeep, a lamp on a crane.

Such a point is called a tag. The person who made the model put it there and gave it a name, such as `tag_turret`. Models without tags cannot carry anything this way. The tank of the game has them.

The thing gives up its own place and angles, and takes those of the tag.

- The name of the parent is looked for as a targetname first and then as a script name.
- Do it under **When the map starts**, after a short wait, because the parent must exist already.
- The thing keeps its own script, health and sounds.
see: attatchtotrain, mg42, changemodel

# attatchtotrain
Drives behind another thing on the same way, like a wagon behind an engine. You say which one and how far behind.

The other thing drives with **Follow a spline**. This one needs no path nodes of its own, because it always takes the point of the way that the first one passed a moment ago.

- The strange spelling with one t too many is how the game writes it. The editor uses it because no other spelling works.
- The distance is measured along the way from middle to middle. Make it a little more than the length of the wagon.
see: followspline, attachtotag
