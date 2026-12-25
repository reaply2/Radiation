# Problems of the script
group: Scripts
text: Finds mistakes before the game does, and repairs many with one click.
also: Repair all

![Four mistakes. Each has a button that repairs it.](script-problems.png)

The line above the nodes is green when no mistake is known. Otherwise it shows the worst one, with two buttons: **Show** goes to the node, and the other one repairs it. The page **Problems** below has all of them, and **Repair all** does every repair that takes nothing away.

| Colour | Meaning |
|---|---|
| Red | The game would stop with an error, or the script cannot work |
| Yellow | Works, but probably not as you think |

## What it finds

- Words that the game does not know, with the word that you probably meant.
- Settings that are missing.
- Names of things and markers that are not in your map.
- A **Tell something** that nobody listens to.
- Events that cut each other short. See [the rules](script-rules).
- Things that a script cannot reach, because the game removes them at the start, such as ordinary lights.
- Values that stop the game later: an empty message, a speed of 0, brackets that are missing.
- Nodes that only one of the two games has.
- Rules of the match behind a wait.

An empty list means that no known mistake is in the script. Whether it does what you had in mind, only a [test run](test-run) and the game can tell.

