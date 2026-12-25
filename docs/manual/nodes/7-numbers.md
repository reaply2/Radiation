# about accum
This node works with a number that belongs to the thing whose script this is. Every thing has ten of them, and nobody else can see or change them. Two gates with the same script each count for themselves.

In **Variables** you give a number a name, such as `hits` or `is_open`. The editor then finds a free place for it. At the start of each round every number is 0.

# about globalaccum
This node works with a number that all scripts of the map share. The button changes it, and the gate, the tank and `game_manager` can all look at it.

In **Variables** you give a number a name, such as `radars_gone`. The original game has 8 shared numbers and ET: Legacy has 10. The editor finds a free place, shows how many are left, and warns when there are too many for your game. At the start of each round every number is 0.

# about cvar
This node looks at a setting of the server, a "cvar". The most useful one is `g_gametype`, which says what is played: 2 is a normal objective round, 3 is stopwatch, 4 is a campaign, 5 is last man standing. `g_maxlives` says how often a player may come back, and 0 means without a limit.

The setting belongs to the person who runs the server, so a map should look at it and never change it.

# counter inc
Adds to the number. 1 is what you need for counting: one more hit, one more crate, one more player who arrived. A number with a minus takes away.

Counting alone changes nothing that players can see. The next node usually looks at the result: **If** for one value, **Choose by number** for several.

- When the number should only tell you that something happened so many times, **Count to** does the adding and the looking in one node.
- The number can go below 0. Nobody stops it there, so think of the case that something is taken away once too often.
see: counter, branch, accum set, calc

# counter set
Gives the number a value, whatever it was before. Use it to remember how something is: 0 the gate is closed, 1 it is open, 2 it is moving.

A number that stands for a state is the best way to keep a script correct when players do things in an order that you did not think of. Every event first looks at the state and then decides.

- Write the meaning of the values into a **Note** beside the event. In a month you will not remember what 3 was.
- Under **When the map starts** it is not needed for 0, because all numbers begin with that.
see: accum inc, switch, branch, in_turns

# counter random
Gives the number a value by chance. You write one more than the highest value: 3 gives 0, 1 or 2.

It is useful when the result must be kept for later or used by several scripts. The crate stands in one of three places in this round, and the guards talk about the right one.

- To go on in one of several ways at once, **One at random** needs no number.
- 0 stops the game, because nothing is below it. 1 gives always 0.
see: random, chance, switch, wait random

# counter abort_if_not_equal
The script goes on only when the number has exactly this value. Otherwise this event ends here, and nothing below it runs.

This is one of the few ways in which a script of the game can decide something, and most scripts of finished maps are full of it. For a short check at the top of an event it is perfect: "Go on only if the power is on".

- It ends the whole event, not only the next node. When something should run in the other case too, use **If**, which has two ways.
- Other scripts are not affected.
see: branch, accum abort_if_equal, gate

# counter abort_if_equal
The event ends here when the number has this value. In all other cases it goes on.

The classic use is to do something only once: stop if `done` is 1, set `done` to 1, and then the thing itself.

- **Only once** does this in one node.
- It ends the whole event, also what stands far below.
see: accum abort_if_not_equal, once, branch

# counter abort_if_less_than
The event ends here when the number is below this value. The value itself goes on: "Stop if less than 3" lets 3, 4 and 5 through.

- Read it as "go on from this number up".
- **If** with `>=` says the same and has a second way out.
see: accum abort_if_greater_than, branch, counter

# counter abort_if_greater_than
The event ends here when the number is above this value. The value itself still goes on: "Stop if more than 3" lets 3 through, and 4 not.

- Good for "only the first three times": add 1, then stop if it is more than 3.
see: accum abort_if_less_than, branch, counter

# counter wait_while_equal
The event stays here as long as the number has this value, and goes on as soon as it changes. Another script must change it.

It is the short form of waiting for something: wait while `power` is 0, then open the gate.

- When nobody changes the number, the event waits until the end of the round.
- As every wait it can be thrown away when another event of the same thing also waits.
- **Wait until** says what you wait for instead of what you wait against, and can compare in more ways.
see: until, wait, number_becomes

# counter trigger_if_equal
Looks at the number, and when it has this value, tells a script a word, like **Tell something**. In every case this event goes on.

It is a fork that costs only one action, and it is made for lists: when the stage is 1 tell the tank `go_one`, when it is 2 tell it `go_two`, when it is 3 tell it `go_three`.

- The words `self`, `global` and `player` do not work here. Write the script name.
- **If** and **Tell something** are longer, but one can see at once what they do.
see: trigger#action, branch, switch

# counter bitset
A number can be used as 32 small switches, which are called bits and are numbered from 0 to 31. This node turns one of them on and leaves the others alone.

One number can so remember 32 things: which doors are open, which radars are gone. Each switch has a value of its own (1, 2, 4, 8 and so on), and the number is the sum of those that are on. When switches 0, 1 and 2 are on, the number is 7, and with "is 7" you know that all three are done.

- You save numbers, but it is harder to read. As long as numbers are free, take one for each thing.
- Turning on what is on already changes nothing. That is an advantage over counting: the same radar cannot count twice.
see: accum bitreset, accum abort_if_bitset, all

# counter bitreset
Turns off one of the 32 switches in a number, and leaves the others alone.

- To turn all of them off, set the number to 0.
- Turning off what is off already changes nothing.
see: accum bitset, accum set

# counter abort_if_bitset
The event ends here when this one switch of the number is on. The other 31 do not matter.

- **If** with **bit on** has two ways out.
see: accum bitset, accum abort_if_not_bitset, branch

# counter abort_if_not_bitset
The event goes on only when this one switch of the number is on. Otherwise it ends here.

- **If** with **bit on** has two ways out.
see: accum bitset, accum abort_if_bitset, branch

# accum set_to_dynamitecount
Counts how many armed dynamites lie at a thing in this moment, and puts the result into a number of this script. Then you can say that one dynamite is not enough for the large gate, or stop the siren only when the last one was defused.

You name the thing at which the dynamite lies. When nothing has this name, the game stops with an error, so take it from the list.

- It is a look at one moment. The number does not follow what happens afterwards. Ask again each time that you need it.
- Only numbers of the thing itself can take it, not shared ones.
see: dynamited, defused, branch

# cvar abort_if_not_equal
The event goes on only when the server setting has exactly this value. "Go on only if `g_gametype` is 3" is the start of everything that is meant for stopwatch.

- Only whole numbers can be compared, not words.
- **If** with `cvar g_gametype` has two ways out.
see: branch, cvar abort_if_equal, branch

# cvar abort_if_equal
The event ends here when the server setting has this value. Use it to leave something out in one mode only.

- **If** with `cvar g_gametype` has two ways out.
see: branch, cvar abort_if_not_equal, branch

# cvar abort_if_less_than
The event ends here when the server setting is below this value. The value itself goes on.

- "Stop if `g_gametype` is less than 2" leaves out everything that is not an objective mode.
see: branch, cvar abort_if_greater_than, branch

# cvar abort_if_greater_than
The event ends here when the server setting is above this value. The value itself goes on.

- For `g_maxlives`: "Stop if more than 0" goes on only when there is no limit.
see: branch, cvar abort_if_less_than, branch

# cvar abort_if_bitset
Some settings of the server hold many switches in one number, as a number of a script can. This node ends the event when one of them is on.

Hardly any map needs it. It is here because the game has it, and so that scripts of other maps can be read.

- Bit 0 is worth 1, bit 1 is worth 2, bit 2 is worth 4, and so on.
see: branch, accum bitset

# cvar abort_if_not_bitset
Goes on only when one switch in a server setting is on. Otherwise the event ends here.

Hardly any map needs it. It is here because the game has it, and so that scripts of other maps can be read.

- Bit 0 is worth 1, bit 1 is worth 2, bit 2 is worth 4, and so on.
see: branch, accum bitset

# cvar wait_while_equal
Waits here as long as the server setting has this value. Settings rarely change while a round is played, so the event usually waits until the end.

- For your own switches use a shared number and **Wait while a shared number is**.
see: until, accum wait_while_equal

# cvar trigger_if_equal
When the server setting has this value, a script is told a word. In every case this event goes on.

A tidy way to start one of several scripts for the mode: when `g_gametype` is 3 tell `game_manager` `stopwatch_rules`.

- The words `self` and `global` do not work here.
see: branch, trigger#action

# cvar inc
Adds 1 to a setting of the server. Whatever other amount you write, the game always adds 1.

Do not use it in a map that others play. The setting belongs to the server, and it stays changed when the next map comes. The editor can show and keep the node, so that scripts of other maps stay as they are.

- For counting take a number of your own.
see: accum inc, globalaccum inc

# cvar set | cvar random | cvar bitset | cvar bitreset
The game accepts this node, calculates the new value, and then does nothing with it. The setting of the server stays as it was. You can see this in the code of the game, where the result is never stored.

It is in the editor for one reason only: scripts of other maps contain it, and nothing of them should be lost.

- Use a number of your own instead.
- The editor marks the node with a warning.
see: accum set, globalaccum set, branch
