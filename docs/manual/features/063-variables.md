# Numbers
group: Scripts
text: Count things, remember what happened, and decide by it.
also: Variables, New number..., Shared numbers

A script can remember numbers: how many radars are destroyed, whether the gate is open, how often a button was pressed.

![Counting destroyed radars: one is added each time, and "If" decides what everybody reads.](variables.png)

## Make a number

1. Press **New number...** on the left, below **Numbers**.
2. Give it a name that says what it counts, such as `radars_gone`.
3. Choose who can use it: all scripts, or only one of them.

| Kind | Who can use it | How many |
|---|---|---|
| Of one thing | Only the script of this thing. Two gates with the same script count for themselves | 10 for each thing |
| Shared | All scripts of the map | 8, or 10 in ET: Legacy |

The left side shows how many are left. Take one of a thing if you can, because there are more of them.

## Use it

| Node | What it does |
|---|---|
| **Set**, **Add to** | Changes it. Their names in the list have the kind of number behind them |
| **Set** with "to a random number" | Sets it by chance |
| **If** | Goes on in two ways |
| **Choose by number** | One way for each value |
| **Wait until** | Waits until it fits |
| **When a number changes to** | An event for it |
| **Calculate** | Adds, subtracts and multiplies two numbers |

The [list of nodes](all-nodes) has all of them in the group Numbers.

## Yes or no

For "is the gate open?" use a number that is 0 or 1. Name it like a question: `is_open`. Then:

1. The event "use" asks **If** `is_open` is 0.
2. **Yes:** open the gate, and set `is_open` to 1.
3. **No:** close it, and set it to 0.

## Many switches in one number

One number can hold up to 32 switches that are on or off, called bits. The nodes with "bit" switch one of them and ask for it. This saves numbers. Use it when you run out of shared ones, and not before, because it is hard to read.

## Good to know

- At the start of each round all numbers are 0. If one should begin with something else, open it on the left and set **at the start**.
- Numbers are whole. There is no 1.5.
- A text for players cannot contain a number. To show one, use **Choose by number** with a message for each value.
- **Test run** shows all numbers at every moment.

