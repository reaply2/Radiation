# Test run
group: Scripts
text: Plays the script without the game, and shows every step with its time.
also: Test run, Let something happen..., Run again

![A test run. A click on a line goes to its node, and the slider goes through the time.](test-run.png)

1. Press **Test run** below the nodes.
2. Press **Let something happen...** and choose an event, for example that a player uses `mat`. Or click an event and press **Try it** in its settings.
3. Read the list: what ran, when, and in which script.

## What you can do

- **Drag the slider** to go back and forth in time. The node that runs has a frame, and the numbers show their value at that moment.
- **Let more happen:** add a second event, and set its time. This is how you find out what happens when somebody presses the button twice.
- **Stop at a node:** right-click a node and choose **Stop here in a test run**. A red dot marks it.
- **Warmup and mode:** choose them if your script asks for them.

## What it knows

It works like the game with waits, moves, numbers and with events that cut each other short, in the time steps of the game. The time of a move is calculated from the distance between the markers in your map.

It has no players, no physics and no sound. It says so when something depends on that. So a script that works here can still have a gate that hits a wall. Try it in the game at the end.

