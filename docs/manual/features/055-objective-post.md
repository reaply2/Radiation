# Command post
group: Objectives
text: Engineers build it, and their team loads special weapons faster. You choose which team can build it.
also: Cmd post, Command post, Compost, sethqstatus, Axis command post, Allied command post

![The place at the wall is shown before you click. The green field is where engineers stand.](command-post.png)

1. Press **Cmd post** on the left, under Place.
2. Choose above the map who can build it: **Axis**, **Allies** or **Both teams**.
3. Click a wall, or the floor beside one.

The post stands at the wall and looks away from it. Everything is one step for undo: the case, the area for engineers and the script. **Objective...** makes the same.

## Settings above the map

| Setting | Meaning |
|---|---|
| Built by | Only engineers of this team, or of both. With both, whoever is first has it until it is destroyed |
| Can be blown up | The other team can destroy it. Then it can be built again |
| Name for players | They read "Axis Command Post is ready." |

## Change it later

Select the post. The Inspector on the right shows **Command post** with the same settings. **Built by** changes the map and the script together. What you added to the script of a team that can still build it stays.

A copy of a post has no script of its own. The Inspector says so, and **Make its script** gives it one.

## What players do

![The closed case. Only an engineer opens it.](objective-command_post.png)

![Its script.](objective-command_post-script.png)

At the start there is a closed case. An engineer stands in front of it with the pliers, and it opens with a radio. As long as it stands, its team recovers the bar for airstrikes, medical packs and other special weapons more quickly.

## Good to know

- It does not count for winning. Put it at a place that is worth a fight, away from the main way.
- Covert ops of the other team destroy it with a satchel, and engineers with dynamite.
- What it does for the team is in the script: the node **Command post is there**.
- For a post in a base that only its own team can build, see [Team base](team-base).
