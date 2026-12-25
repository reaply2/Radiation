# Find and rename
group: Scripts
text: Finds any node by its words, and gives a thing another name in the map and in the script at once.
also: Rename everywhere..., Find in the script, Search, Rename

## Find in the script

![Everything that has to do with the gate.](script-find.png)

Write some words into **Find in the script** on the left of the Script window, or press Ctrl+F there. It looks at what a node does, the names and messages in it, and notes. Click a result to go there. **Clear** brings the list of scripts back.

## Rename everywhere

![The new name is written into the button, the door and all nodes.](rename.png)

When you change a name in the Inspector, everything that uses the old name stops working. This does not:

1. Select the thing and choose **Edit > Rename everywhere...** (Shift+F2). A right click on a script in the Script window works too.
2. Write the new name. The window tells how many places use the old one.
3. Press **Rename everywhere**.

It changes targetnames, script names, all keys that lead to them, the script and its nodes, and the names in the list of spawn places. One undo brings all of it back.

## Good to know

- Text that only looks like the name, such as a message, stays as it is.
- The name must not be in use already, because two things would become one for the script.
- `game_manager` cannot be renamed. The game itself looks for it.
- If you use a name in a script for bots that you wrote yourself, change it there too.
