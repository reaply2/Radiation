# wait
Nothing happens for some time, and then the next node runs. Only the chain of this one event waits. The rest of the map goes on.

It is the most common node after the messages, and it is the one behind the most common mistake. A thing in the map can wait for only one event at a time. When a second event of the same thing comes, it goes first. If it ends without a wait of its own, the first one goes on afterwards as if nothing had happened. But if the second one waits too, the first one is thrown away for good, and whatever stood below its wait never runs.

In practice that means: the message "Two minutes left" with a wait of ten minutes at the gate is lost as soon as somebody opens the gate. Put long waits where nothing disturbs them. **After some time**, **Now and later** and **At the same time** give each wait a place of its own.

- The time is in seconds here. The script itself counts in milliseconds, and `250 ms` works too.
- The game looks 20 times each second, so times are exact to about 0.05 seconds.
- **Problems** marks events that can cut each other short.
see: wait random, later, after, parallel, resetscript

# wait random
Waits for a time that is different each time, between the shortest and the longest that you say. Thunder, dogs, planes and lamps that flicker feel alive with it, because nobody can count along.

The longest time must be more than 0.05 seconds longer than the shortest. If the two are closer, the game divides by zero and crashes. The editor marks that red and repairs it.

- Everything about being cut short is as for **Wait**.
- With **Again and again** put it at the beginning of the chain and keep the longest time below the interval.
see: wait, random, chance

# trigger#action
One script calls another. You choose who should do something, and the word that it listens for. Every thing with that script name then runs its event **When it is told to** with this word.

Use it whenever two things must work together. The switch does not move the gate, because a movement node always moves the thing whose script it is in. The switch tells the gate to move.

There are four special names. `self` is the thing itself, which is good for cutting a long script into parts. `global` is every script in the map. `player` and `activator` are for players and are of little use in a match, because players have no script there. The editor offers only the ones that work.

The other script begins at once and this one goes on afterwards. When the other one comes to a wait, this one does not wait with it.

- Several things may have the same script name. All of them listen.
- Double-click the node to jump to the event that it starts. If there is none, **Fix** makes it.
- When a thing tells itself something that waits, the rest of the present event is lost.
see: trigger, call, sequence, parallel

# resetscript
Throws away what the thing was doing before this event came, and goes on with the nodes below one frame later. A movement that has begun goes on to its end.

It is for events that must win over everything older. An alarm that is started again begins its countdown from the top, and the old countdown must not go on in the background.

- To stop the movement as well, use **Stop moving and drop what was running**.
- Put it at the top of the event. What stands above it runs before.
see: halt, wait, abortmove

# abortifwarmup
Before a match begins, players run around in the warmup. This node ends the event while the countdown to the match runs. Use it for things that would only confuse then: a message about an objective, the start of a tank, a sound for everybody.

When the warmup is over, the game loads the map again. Numbers are 0, doors are closed, and **When the map starts** runs another time. You do not have to undo anything that happened before.

- It ends only this event, not the script.
see: spawn, branch

# branch
The fork in the road. It compares a number with a value and goes on in **Yes** or in **No**.

The number can be one of your own, such as `hits`, or a setting of the server, written as `cvar g_gametype`. There are six comparisons and two more: **bit on** and **bit off** look at one single switch in a number. Read [Numbers](variables) for those.

Both ways can have as many nodes as you like, with more forks in them. Nothing has to be connected to **No**. Then nothing happens in that case. To go on together after the fork, connect the ends of both ways with the same node.

The game itself has no such thing. It can only stop an event when a number does not fit. The editor turns each fork into small events that begin with such a stop. You can see them under **Script text**, with names that begin with `_sp_`.

- A wait in one of the ways holds up only this script.
- `=` is written `==` here, and `!=` means "is not".
- Several conditions at once: **If several**. Many values of the same number: **Choose by number**. Two numbers against each other: **If a number against another**.
see: check, switch, compare, chance

# check
A fork with several conditions. **All** means that every line must be true, **any** means that one is enough. Both generators are off and the gate is closed. The tank or the truck is there.

You could put several forks behind each other, but one node with three lines is much easier to read, and the **No** way exists only once.

- **Compare one more** adds a line, and the small cross takes one away.
- For things that happen in any order and are then done for good, **When all have happened** needs no numbers.
- To say "all of these and one of those", use two nodes behind each other.
see: branch, all, compare

# compare
Compares two numbers of your script with each other: the points of the Allies with those of the Axis, the players who arrived with those who left.

A script of the game can compare only with a fixed value. To make this node work, the editor looks at the numbers bit by bit, with twelve bits. That is the reason for the limit: both must be between 0 and 4095.

- For a fixed value such as 3 use **If**. It is shorter and has no limit.
- Points that can become negative do not fit. Begin with 100 instead of 0.
see: branch, calc, check

# switch
One number, many ways. Each value that you write gets its own output, and everything else goes to **Other**. Stage 1 shows the first order, stage 2 the second, stage 3 the last.

It is made for things that go through steps. Keep the step in a number, for example `tank_stage`. The event that starts the tank then looks at it and drives the right part of the way.

- Write the values with spaces between them, at most seven.
- A value that is not in the list goes to **Other**. Leave **Other** open when nothing should happen then.
see: branch, in_turns, accum set, rebirth

# sequence
Runs the first output to its end, then the second one, then the third. What each part does stays together, and a long script gets the shape of a list: open the gate, ring the alarm, tell the players.

"To its end" includes waits. When the first part waits three seconds, the second one begins after that.

- In the game it is the same as one long chain. The node is only for your eyes.
- A **Stop if** in one of the parts ends all of it, also the parts that did not run yet. Use **If** there instead.
- To let the parts run together, use **At the same time**.
see: parallel, call, frame

# random
Goes on in one of its outputs, and each is as likely as the others. Three different planes, four messages of the crew, two places for the crate.

It decides anew every time. The same output can come twice in a row, and that is what chance looks like.

- For a chance that is not equal use **By chance**.
- For a fixed order use **In turns**.
- The test run has a setting **Luck**: the same number gives the same results, so you can look at a run again.
see: chance, in_turns, accum random, wait random

# chance
Goes to **Yes** as often as you say, in percent, and else to **No**. With 25 the plane flies over in one of four cases on average.

- 0 is never and 100 is always, which is useful while you try things out.
- It has no memory. After three times **No** the next **Yes** is not more likely than before.
see: random, branch

# in_turns
The first time the first output, the second time the second output, and after the last one it begins again. The easiest way to make one button do two things: open the gate, and close it the next time.

- It counts how often it was reached, not what really happened. When the gate is closed by something else in between, the order no longer fits. For such cases keep a number `gate_open` and use **If**.
- Up to eight outputs.
see: switch, random, gate

# once
Lets the script through the first time, and never again in this round. "First blood", the first player who finds the secret room, the message when the bridge is built for the first time.

- In the next round it works again, because the game loads the map anew.
- For "not again for a while" there is **Not too often**.
see: cooldown, counter, gate

# cooldown
Lets the script through and then closes for some seconds. Whoever comes in that time goes to **Too soon**, which usually has nothing connected.

Put it in front of everything that players can set off as often as they like: messages at doors, sounds of a trigger, alarms. An area sends its event many times a second while somebody stands in it, and without this node the screen would be full.

- The seconds count from the last time that it let something through, not from the last attempt.
- Events of different things can lead to the same node. They then share the pause.
- It cannot be used inside of a function.
- Compile the map again after you add it.
see: once, activate, player_spawned

# gate
A door for the script itself. What comes in at **Go through** goes on only while the gate is open. Two more inputs open and close it from elsewhere: the power is on, the power is off.

It replaces a number and a fork. "Ring the alarm when somebody walks through the beam, but only while the generator runs" is one gate: the beam goes to **Go through**, the generator to **Open** and **Close**.

- You choose whether it is open at the start of the round.
- Look at the names of the inputs when you connect them. A wire to **Close** instead of **Go through** is the usual reason when nothing happens.
- The wires may come from events of different things. The editor then keeps the state in a number that all scripts share.
see: branch, once, in_turns

# loop
Runs **Each time** again and again with a pause in between, and at the end goes on in **Done**. A lamp that blinks ten times, a siren every four seconds, a check of something twice a second.

Write a number for how often, or `forever`. The pause must be at least 0.05 seconds. Without a pause the game would do nothing else any more and stop with an error. That is also why you must never connect a node with one above it to repeat something. The editor does not let you.

- What stands in **Each time** may have waits of its own. The pause is added to them.
- When another event of the same thing comes and waits, the repeating ends there. For something that must go on in any case, use **Again and again**.
see: every, countdown, until

# until
Looks at a number again and again, and goes on when it fits. "Wait until both switches are on, then open the gate."

The other scripts change the number, and this one does not have to know when. **Look every** says how often it looks. Half a second is fast enough for nearly everything.

- When nobody changes the number, it waits for the whole round.
- As with every wait, another event of the same thing that also waits ends it. Give it to a thing that has nothing else to do, such as `game_manager`.
- **When a number changes to** does the same without a chain that waits.
see: number_becomes, accum wait_while_equal, all

# all
Has several inputs, and goes on when each of them was reached at least once. The order does not matter. The radar is destroyed, the fuel is burned, the bridge is blown up: the Allies win.

The inputs may come from events of different things. This is one of the few nodes that connect several scripts, and it saves you a shared number, three additions and three forks.

- Each input counts once. The same thing twice does not count for two.
- With **start again** it begins anew after it went on, for things that happen several times in a round.
- Do not connect two events with the same input. One of them would be enough then.
see: counter, number_becomes, check

# parallel
Starts all its outputs at the same moment. Each one goes on by itself. When one of them waits, the others do not care.

In a normal chain everything stands behind each other: a siren of 30 seconds would hold up the gate. Here the siren is in the first output and the gate in the second.

This node can do more than a script of the game can do by itself, because one thing has only one place for waiting. The editor gives each output a small invisible script of its own.

- Only the first output stays in the script of this thing. Movement nodes work only there. In the others use **Tell something** to let the gate move.
- It cannot be used inside of a function.
- Compile the map again after you add it.
see: later, sequence, wait

# later
Goes on at once in **Now**, and some seconds afterwards in **Later**, whatever happens in between. The gate opens, and ten seconds later it is told to close.

The difference to a **Wait** is safety. A wait is thrown away when another event of the same thing comes and waits as well. **Later** has a place of its own, so it always comes.

- When the node is reached a second time before **Later** came, the time begins again.
- **Later** runs in a script of its own, so things move there with **Tell something**.
- It cannot be used inside of a function.
- Compile the map again after you add it.
see: wait, parallel, after

# countdown
Tells everybody how many seconds are left, and goes on at the end. It does not speak every second. It says the round numbers, then 10, 5, 4, 3, 2 and 1, so that the screen stays readable.

In your text `#` becomes the number: "The train leaves in # seconds". Colours work as in every message.

- It waits in the script of this thing, so another event that also waits ends it. **Stop moving and drop what was running** ends it on purpose, for example when the dynamite was defused.
- For a quiet wait without messages use **Wait**.
see: wait, wm_announce, halt, dynamited

# counter
Counts how often it was reached. Below the wanted number it goes to **Not yet**, and with the last one to **Reached**. Three hits and the wall breaks, five crates and the truck drives.

With **start again** it begins at 0 after that, so every third time counts. Without it, **Reached** comes once.

- It keeps its number by itself. When you want to show or change that number elsewhere, use **Add to a number** and **If**.
- Events of different things may lead to it. The editor then counts in a number that all scripts share.
see: all, once, accum inc

# call
Runs a function: a group of nodes that you made once and use in many places. A function can have settings. "Open a door" with the settings which door, how fast and how long is written once, and used for twelve doors with other values.

To make one, build the nodes in the normal way and try them. Select them with a frame, press **Make a function of them...**, and give it a name. The nodes are replaced by one node with that name. Double-click it to open the function. There you can add settings, and write `$name` where a setting should be used, or `${name}` in the middle of a text.

- When you change the function, all places that use it change.
- A function cannot call itself.
- In the script the function is written out in each place, because the game knows no functions. Very long ones that are used very often can reach the limit of 195 actions in an event. The editor tells you.
see: trigger#action, sequence, frame

# calc
Calculates with two numbers of your script: sets one to the value of the other, adds the other, or takes it away. The points of this round are added to the points of the match.

The game itself can only add fixed values. The editor does the rest bit by bit, so the second number must be between 0 and 4095.

- For a fixed value such as 5, **Add to a number** is enough and much shorter in the script.
- It writes about 25 actions. That is no problem once, but do not use it twenty times in one event.
see: accum inc, accum set, compare
