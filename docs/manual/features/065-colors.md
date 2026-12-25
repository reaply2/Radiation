# Colours in messages
group: Scripts
text: Gives texts for players the colours of the game.
also: More colours, No colours, Colours

![The text, the colours below it, and how it looks in the game.](script-colors.png)

1. Click a node with a text, such as **Show a message to everyone**.
2. Mark some words in the text with the mouse.
3. Click a colour below it.

Without marked words, everything after the cursor gets the colour. The line below shows how it will look. **More colours** has the rest, and **No colours** takes all of them out.

## The codes

The colour is a code in the text: `^` and a letter or number. You can write it yourself.

| Code | Colour |
|---|---|
| `^1` | Red |
| `^2` | Green |
| `^3` | Yellow |
| `^4` | Blue |
| `^5` | Light blue |
| `^6` | Pink |
| `^7` | White, the normal one |
| `^8` | Orange |

An example: `^3The gate ^7is open!` has two yellow words, and the rest is white.

## Good to know

- After a coloured word go back to `^7`.
- Two colours are enough. Use one for each team, for example red for the Axis and blue for the Allies.
- **Bots listen to messages**, with the codes. If you change the text or the colour of a message that [bots react to](bot-reactions), the Bots window offers to take over the new text.
- Players on a server see the message in the chat area of the game. For large letters in the middle of the screen use **Show a message in the middle**.

