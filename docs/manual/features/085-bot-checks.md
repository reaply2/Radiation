# Checks for bots
group: Bots
text: Finds waypoints in walls, places without a way out, and goals that nobody can reach.
also: Checks

![An empty list: nothing is wrong.](bots-checks.png)

| What it finds | What to do |
|---|---|
| A waypoint in a wall or in the air | Drag it out, or press **Fix** |
| A line that goes through a wall | Remove the link, or add a waypoint at the corner |
| A place that has a way in but no way out | Link it with something, or bots get stuck there |
| A goal that cannot be reached | Add waypoints up to it |
| Old flags | **Convert old flags** |
| A reaction to a message that the script does not have | Press **Fix** to take over the new text |

A click on a line goes to the place. Look here each time that you have changed walls.

