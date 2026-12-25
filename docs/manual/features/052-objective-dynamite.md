# Blow up a wall
group: Objectives
text: The attackers plant dynamite to destroy something.

![The wall, and the green area where dynamite counts.](objective-dynamite.png)

![Its script: what happens when the wall is destroyed.](objective-dynamite-script.png)

## What players do

An engineer of the attackers plants dynamite at the wall and arms it with the pliers. After 30 seconds it explodes. An engineer of the defenders can defuse it. When the wall is destroyed, everybody reads it, and the objective is done.

## What you get

| Thing | Its job |
|---|---|
| `func_explosive` | The wall itself. It goes away when it is destroyed. It takes damage from dynamite only |
| `trigger_objective_info` | The area around it, where dynamite can be planted. Players read "You are near the..." there |
| The script | The message, the list of objectives, and the count for winning |

## Change it

- Move the wall into a gap of yours, and resize it with the dots. Give it any texture that can be seen.
- Make the green area reach at least 64 units around the wall, on every side from which players come.
- Is it a radar or a gun and not a wall? Place your model, select it, and press **Objective...** again with **Use the shapes that are selected now**.

## Good to know

- Behind the wall can be the way to the next objective, so blowing it up opens the map.
- To let something else happen too, such as an alarm, add nodes below the event **When it is destroyed or dies**.
- See also the events **When dynamite is planted** and **When dynamite is defused**.

