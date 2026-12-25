# Ready-made scripts
group: Scripts
text: An alarm, a lift with two buttons, an ambush and more. You only say which things they are for.
also: Ready-made scripts..., Recipes, Alarm, Ambush, Countdown

![Something opens after a countdown.](recipes.png)

1. Choose **Build > Ready-made scripts...** (Ctrl+F6), or press **Ideas** in the Script window.
2. Choose one.
3. Fill in the fields. Select a thing in the map and press **Selected**, and the field takes its name. A thing without a name gets one.
4. Press **Add to the script**.

| Script | What happens |
|---|---|
| Alarm when somebody comes near | A siren and a message, at most once in half a minute |
| Lift with two buttons | One button sends it up, the other one brings it down |
| Open after a countdown | Everybody reads how many seconds are left, and then it opens |
| Two switches for one thing | It opens once both were used, in any order |
| Ambush after something breaks | A moment later there is an explosion somewhere else |
| Shells that hit by chance | Again and again an explosion at one of three places |
| Gas for some seconds | A button fills a room with gas that hurts everybody inside |
| Something opens later in the round | After some minutes a door or a light is used |
| Win when two things are gone | The team wins once both are destroyed or taken |

![The nodes that were added. They can be changed like all others.](recipe-script.png)

## Good to know

- Press **Test run** in the Script window to see what it does without the game.
- **Ideas** looks at your map and offers scripts that fit the things in it. This list is always the same.
- For the lift, build a platform, make it a thing that a script moves, and put a path point at each stop.
