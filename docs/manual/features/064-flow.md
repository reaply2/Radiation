# Decide, repeat, wait for several
group: Scripts
text: The logic nodes: what they are for, and which one to take.
also: Logic, Flow

The game itself knows only "do this, then that". These nodes give you the rest. The editor turns them into plain script when it saves.

| You want | Take |
|---|---|
| One thing or another | **If** |
| Several conditions at once | **If several** |
| Compare two of your numbers | **If a number against another** |
| Another way for each value | **Choose by number** |
| Something in 30 of 100 cases | **By chance** |
| One of several, by chance | **One at random** |
| The first time this, the second time that | **In turns** |
| The same again and again | **Repeat** |
| Only the third time | **Count to** |
| Never a second time | **Only once** |
| Not again within 10 seconds | **Not too often** |
| Switch a part of the script on and off | **Gate** |
| Go on when two or more things have happened, in any order | **When all have happened** |
| Two things together, although one of them waits | **At the same time** |
| Do this now and that later, and be ready for others meanwhile | **Now and later** |
| Wait for a number | **Wait until** |
| A countdown with messages | **Count down** |

Each name leads to its page, with a picture of a script that uses it.

## An example: two generators, one door

The door should open when both generators are destroyed.

1. **When it is destroyed or dies** for `generator_1`: connect it to the first input of **When all have happened**.
2. The same for `generator_2` and the second input.
3. Below: **Tell something** `door` `open`.

It does not matter which one is destroyed first.

## Functions

If the same steps are needed in several places, make a function of them:

1. Select the nodes.
2. Right-click and choose **Make a function of them...**.
3. Give it a name, such as `sound_the_alarm`.

There is now one node with this name, and you find it in the list for other places too. A function can have settings of its own, for example which door it opens. Double-click it to see what is inside. A change there works everywhere.

