# Script text
group: Scripts
text: The text that the game reads, for those who want to see it or write it.
also: Edit as text, Copy all, Merge

![The text on the left below, with the line of the selected node.](script-text.png)

**Script text** shows the file that the game gets. Click a line to go to its node. **Copy all** puts it into the clipboard.

## Write it yourself

1. Press **Edit as text**.
2. Change what you like.
3. Press **Use this text**.

Your text becomes nodes. Nodes that you did not touch stay where they are.

## Scripts from other maps

Open a map that has a script, and it becomes nodes. Comments, empty lines and everything that you do not change stay in the file as they were, letter by letter.

This is a good way to learn: open a map of the game and look how others did it. Do not publish their work as your own.

## The files

| File | What it has |
|---|---|
| `mymap.script` | What the game reads. Saved together with the map |
| `mymap.script.graph` | Where the nodes are, the names of your numbers, functions and logic nodes. The game does not need it, but the editor does. Keep both together |

## If another program changes the script

The editor notices it and asks:

- **Merge** takes over the events that changed, and keeps the rest of your nodes.
- **Use the file** forgets your nodes and reads the file.
- **Keep mine** replaces the file at the next save.

