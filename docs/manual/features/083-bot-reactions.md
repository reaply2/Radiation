# Reactions of bots
group: Bots
text: What bots do when the game announces something.
also: Reactions

![Reactions. Each heading is an announcement of the game.](bots-reactions.png)

When a wall is destroyed, the bots should no longer defend it. They cannot see this, but they hear it: Omni-bot reads the messages that your script shows, such as "Allies destroyed the Old Wall!". A reaction says which goals are switched on or off after such a message.

1. Press **Add suggested reactions**, or **Add an announcement...** and choose a message of your script.
2. Below the message, choose goals that begin and goals that end.

**When the map starts** is a heading too. There you switch off the goals that come later.

## An example

| After | Switch off | Switch on |
|---|---|---|
| When the map starts | Everything at the radar | |
| "Allies destroyed the Old Wall!" | Everything at the wall | Everything at the radar |

## Good to know

- The text must be exactly the same, with its colours. When you change a message in your script, the editor finds the reaction that no longer fits and offers to change it too.
- If no message comes, add **Show a message to everyone** to your script.

