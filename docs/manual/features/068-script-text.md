# Write a script as text
group: Scripts
text: An editor for the script itself, with colours, suggestions and help. The nodes follow what you write.
also: Write the script as text, Script text, Text, Nodes and text, Suggest, Tidy up, Merge

At the top of the Script window you choose how you want to work:

| Button | What you see |
|---|---|
| **Nodes** | The nodes and their wires |
| **Nodes and text** | Both, side by side |
| **Text** | Only the text, with more room |

![Nodes and text side by side. The bar beside line 15 shows the line of the selected node.](script-text.png)

Both sides are the same script. Change a node, and its line changes. Write a line, and its node appears when you pause for a moment. Click a line to select its node, and a node to see its line. The settings on the right work in every view.

Nodes that your text does not touch keep their places, groups and settings.

## Suggestions

![The list opens while you type, with an explanation of the chosen word.](script-text-suggest.png)

The list opens by itself while you type. It knows what can stand at this place:

- outside of everything: the names of the things in your map that can have a script
- in a script: its events, and names that something in your script already calls
- in an event: all actions, those that often come next first
- after an action: its settings, such as names, points, sounds, colours or your own numbers

A few letters are enough, also from the middle of a word: `wman` finds `wm_announce`. Up and Down choose, Enter or Tab takes one. Escape closes the list, and Ctrl+Space opens it again.

After an action, a small line shows its settings. The one that you are at is marked and explained. Rest the mouse on any word to read what it does, and on a message to see its colours.

Brackets and quotes close by themselves. Write the name of an event and press Enter, and its brackets are there.

## Mistakes

![A misspelled word is underlined. The mark beside the line repairs it.](script-text-mistake.png)

A red line below a word means that the game would not load the map. A yellow one means that something does nothing or looks wrong. Rest the mouse on it to read why.

- A mark with a **+** beside the line repairs it with one click. Ctrl+. does the same.
- F8 goes to the next one.
- The small marks at the right edge show where they are in the whole script.

## When the nodes wait

The line below the text says whether both sides are in step.

- **Not finished**: a bracket is missing, for example. Go on writing. The nodes follow as soon as the text can be read again. Play waits for it too. If you save meanwhile, the rest is saved, and the editor tells you which line is missing.
- **A node writes this line by itself**: a node such as [If](node-branch) is several lines for the game. They are a little darker here. When you change one of them, you choose: **Turn into plain nodes** keeps your text and takes the node apart, and **Back to the nodes** forgets your change.

Undo brings back both sides together.

## Keys

| Key | What |
|---|---|
| Ctrl+Space | Suggestions |
| Ctrl+Shift+Space | The settings of the action |
| Tab, Shift+Tab | Move lines in and out |
| Ctrl+/ | Turn lines into comments and back |
| Alt+Up, Alt+Down | Move the line |
| Ctrl+D | Copy the line below |
| Ctrl+Shift+K | Delete the line |
| Ctrl+F, Ctrl+H | Find, and replace |
| Ctrl+G | Go to a line |
| F12, or Ctrl+click | Go to what a name means: a script, an event, or the thing in the map |
| F2 | Rename it everywhere, in the map too |
| F8, Shift+F8 | Next and previous mistake |
| Ctrl+. | Repair the mistake in this line |
| Shift+Alt+F | Tidy up all lines |

Without a selection, Ctrl+C and Ctrl+X take the whole line.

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
