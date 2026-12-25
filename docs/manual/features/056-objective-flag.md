# Capture a flag
group: Objectives
text: Who touches the flag gets the spawn points around it.

![The flag, with spawn points of both teams around it.](objective-flag.png)

![Its script.](objective-flag-script.png)

## What players do

They run to the flag and touch it. From then on their team can start there. The other team can take it back in the same way.

## What you get

A `team_WOLF_checkpoint`, which is the flag, a spawn area with its name, and spawn points for both teams. The script switches the spawn points from one team to the other.

## Change it

- Move the spawn points to safe places around the flag. Move all of them, and keep those of both teams.
- Add more with Shift+drag. They work if they are near the same spawn area.
- To make a flag that can be captured only once, delete the event for the other team in the script.

## Good to know

- A flag in the middle of the map keeps the fight there. A flag near the last objective helps the attackers.
- The flag has the colour of its team.

