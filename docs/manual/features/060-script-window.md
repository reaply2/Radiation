# The Script window
group: Scripts
text: Decides what happens in your map, with boxes that you connect and no code.
also: Script, Script window, Add script, Nodes

A script tells the game what should happen, and when: a gate that opens, a message, an alarm, the end of the round. In SplineEditor you build it from **nodes**, which are boxes with a line between them. The editor writes the text that the game reads.

![A script. When a player uses the mat, the gate is told to open. It moves, plays a sound, tells everybody, waits and closes.](script-window.png)

## Read a script

- A **red** node is an **event**. It says when something happens: "When a player uses it", "When the map starts".
- The nodes below it run from top to bottom, one after the other.
- The name in the event is the thing that it belongs to. "Move to" in the script of `gate` moves the gate.
- The colours are groups: blue moves, orange tells the players something, purple is logic, green is numbers.

## Open it

- Press F4, or click the tab **Script** beside **Map**.
- Or right-click a thing in the map and choose **Add script**. The first event is then there, with its name.

![An empty script offers four ways to begin.](script-empty.png)

## Your first script: a button that opens a gate

You need a block that is a **Thing that a script moves**, with the name `gate`, a point named `gate_open` where it should go, and a button named `mat`. The practice map of the [lessons](lessons) has all three.

1. Right-click the button in the map and choose **Add script**. The event **When a player uses it** appears.
2. Click the blue plus below it and choose **Tell something**. On the right, choose `gate` and write a word, such as `open`.
3. Press **Add event...** on the left, choose **When it is told to**, for `gate`, with the same word `open`.
4. Click its blue plus, choose **Move to**, and choose `gate_open`.
5. Press **Test run** below, and let the button be used. You see each step with its time.
6. Save, and press Play.

A line leads from **Tell something** to the event that it starts, so you always see what belongs together.

## The parts of the window

| Where | What |
|---|---|
| At the top | **Nodes**, **Nodes and text** or **Text**: draw the script or [write it](script-text), or both side by side. Beside it you read whether the script has mistakes. **Show** goes to the worst one |
| Below that | **Add** a node, **Ideas**, undo, **Arrange**, **Group**, **Watch in the game**, **Learn** |
| Left | All scripts by the name of their thing, then **Numbers** and **Functions** |
| Middle | The nodes |
| Right | The settings of the node that is selected, with an explanation |
| Below | **Test run** and **Problems** |

## Move around in it

- Drag with the right button to move. Turn the wheel to zoom.
- Drag on empty ground with the left button to select several nodes.
- In the corner is a small overview when not everything fits. Click in it to go there.
- Copy, paste, delete and undo work as in the map. This window has its own undo steps.
- **Arrange** puts all nodes in good order.

## The settings of a node

![Click a node, and its settings are on the right.](script-settings.png)

- Names, sounds and paths have lists to choose from. **Pick** lets you click the thing in the map.
- Times are in seconds.
- A setting that is missing is orange.
- **Manual** opens the page of this node, with a picture. **Learn this node** starts its lesson.
- **Comment** is a note for you. It is written into the script, and the game ignores it.

## Where to read on

- [Write a script as text](script-text), if you like that better than nodes.
- [Add nodes](script-add): four quick ways.
- [Groups of nodes](script-groups), to keep a long script in order.
- [Rules that surprise everybody](script-rules). Please read this one.
- [Numbers](variables), to count and to remember.
- [Test run](test-run), to try a script without the game.
- [All nodes](all-nodes).

