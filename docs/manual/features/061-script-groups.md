# Groups of nodes
group: Scripts
text: Put a box with a name and a colour around nodes that belong together, and collapse it.
also: Group, Ungroup, Collapse all, Expand all, Colour wheel, Frame

A long script is easier to read when everything about the gate is in one box, and everything about the tank in another. The game never sees the groups. They change nothing in what your script does.

![Two groups. The colour of the selected one is chosen on the right.](script-groups.png)

## Make a group

1. Click one node, and press **Group** above the nodes, or Ctrl+G. Everything that is connected with it goes into the box.
2. Write a name for it. The field on the right waits for it already.

To take only some nodes, select them first: drag a box around them, or click them with Shift.

## Give it a colour

Click the title of the group. On the right are eight ready colours, and below them the wheel:

- The **ring** chooses the colour, and the **triangle** in it how bright and how strong it is.
- In the field below you can write a number such as `#3f9d6a`, to give several groups the same colour.

## Collapse and expand

![The same script, with both groups collapsed.](script-groups-closed.png)

- Click the small arrow in the title, or double-click the title. **Collapse** on the right does the same.
- A collapsed group is a small box with its name and the number of nodes in it. What comes after it moves up.
- **Collapse all** and **Expand all** above the nodes do it for every group.
- Lines to nodes in a collapsed group end at its box. To connect a node in it, expand it first.
- When something in it has a mistake, its edge turns orange or red. In a test run and with **Watch in the game**, the box lights up when a node in it runs.
- When you search for a node, or press **Show** at a problem, its group expands by itself.

The list on the left shows all groups with their colours. Click one to go there.

## Change what is in it

| Do this | What happens |
|---|---|
| Drag the title | Moves the group with everything in it |
| Drag a node in it | The box grows and shrinks around its nodes |
| Drag a node into the box | It belongs to the group from now on |
| Add a node after one in the group | It belongs to the group too |
| Right-click a node, **Take out of the group** | It stays where it is, without the group |
| Right-click the title, **Ungroup** | Only the box goes. The nodes stay |
| Copy, cut, duplicate or delete the group | Means everything in it |

- A group can be in another one. Select some nodes in a group and press **Group** again.
- **Arrange** keeps the groups together.
- Undo works for all of it, also for the colour.
- The groups are kept in `<map>.script.graph` beside your map.

For nodes that you want to use again in another place, a [function](flow) is better.
