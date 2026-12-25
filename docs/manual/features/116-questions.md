# Questions and answers
group: Settings and help
text: The things that go wrong for everybody, with their answer.
also: Help, FAQ, Trouble

## The map

**My map is black.** There is no light. Place a **Light**, or give the map a sky that shines. Then compile again.

**The compiler says that there is a hole.** Read [Holes in the map](leak).

**I cannot select something.** It is hidden or locked. Press Shift+H, and look at its line in the [Outliner](outliner).

**I moved something by accident.** Press Ctrl+Z.

**A wall flickers in the game.** Two blocks are in the same place. [Problems](problems) finds them.

**The pattern on two walls does not fit.** Use **Wrap around** in the Inspector, or set the same shift for both. See [Textures](texture).

**Players get caught on stairs or on a frame.** Put a ramp with the texture `common/clip` over it.

## The game

**The game says that it cannot find the map.** The name of the file has spaces or large letters. Use small letters, digits and `_`.

**"No spawn points".** Each team needs some, and a spawn area. [Problems](problems) has a button for it.

**The map does not change.** An old pk3 with this map is in your game folder. The Compile window names it. Remove it.

**The frame rate is low.** Make small things detail, let hills and walls hide things, and use fewer trees. See [The light of the finished map](compiled-light).

## The script

**Nothing happens.** Tick [Watch in the game](watch), and see which node is the last one that lights up.

**A message at the start is not shown.** Nobody has joined at that moment. Use **When a player spawns**, or wait some seconds.

**The script stops in the middle.** Another event of the same thing cut it short. See [the rules](script-rules).

**The game stops with "unknown action".** Look at the line above the nodes. It has a button that repairs it.

## Bots

**Bots stand around.** They have no goals. Take the suggestions on the page [Goals](bot-goals).

**Bots run against a wall.** A link goes through it. See [Checks](bot-checks).
