# Add nodes
group: Scripts
text: Choose from the list, write a sentence, take the next node, or take a whole idea.
also: Ideas, Learn, Often used here

## The list

![The list of nodes. What usually comes next is at the top.](script-list.png)

Click the blue plus below a node, or press Space.

- **Often used here** is at the top: what usually comes after this node, and what this script did before.
- Below it are the groups. Click one to open it.
- Or write what you want in your own words: "sound", "open", "win". Enter takes the first one.
- On the right stands the name that the game uses. You can search for that too.

## Write a sentence

![A whole sentence makes several nodes.](script-sentence.png)

Write what should happen, with commas or "then" between the steps:

```
wait 2 s, then announce The gate opens, then trigger gate open
```

The green text shows what will be added. Enter adds all of it, with the settings. The editor knows the names in your map and your numbers. Some things that it understands:

| You write | You get |
|---|---|
| `wait 5 s` | **Wait** |
| `announce The wall is gone` | **Show a message to everyone** |
| `trigger gate open` | **Tell something** |
| `if hits is 3` | **If** |
| `add 1 to hits` | A node that adds to a number |
| `repeat 5 times every 2 s` | **Repeat** |
| `wait until hits is at least 2` | **Wait until** |

## The next node, ready to take

Below the selected node a pale one shows what probably comes next, with its settings filled in. Tab, or a click, adds it. The keys Right and Left show other suggestions. Press Tab several times to build a whole chain. The editor only suggests what your map has things for.

## Ideas

![Ideas: whole scripts for the things in this map.](script-ideas.png)

**Ideas** looks at your map and offers finished scripts: a door that nothing opens yet and the button beside it, a lift that goes between its two markers, a message when an objective falls, the rules of the match. **Add** makes all nodes, and gives names to the things that need one.

Press it whenever you do not know how to begin.

## Put a node between two others

Right-click the line between them and choose **Add node...**. The new node goes there, and both lines are connected with it.

- To move a node, drag it.
- To connect two nodes, drag from the dot below the one to the dot above the other.
- To cut a line, right-click it and choose **Cut this wire**. Or drag its lower end away and let go on empty ground.

