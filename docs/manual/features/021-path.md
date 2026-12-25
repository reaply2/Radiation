# Paths and connections
group: Build
text: Ways for trains and vehicles, and lines from a trigger to what it starts.
also: Path, Connect

## Draw a path

![Click point after point. The line shows the way so far.](path-draw.png)

1. Press **Path**.
2. Click where the vehicle begins, then point after point.
3. Press Enter at the last one.

![The finished path, with arrows for the direction.](path.png)

- **Curved** adds a point between two others that bends the line. Drag it to make a curve wider.
- **Play** moves a dot along the path, to see whether it looks right. The real speed is in the script.

The points get names in a row, such as `path_1`, `path_2` and `path_3`. The nodes [Follow a path](node-followspline) and [Follow a path to its end](node-followpath) let something drive along it. For a truck or a tank, use the button **Truck** instead: it makes the vehicle, its way and its script together, see [Escort a vehicle](objective-vehicle).

## Connect two things

![A line leads from the trigger to what it starts.](connect.png)

Many things can start others without a script: a button opens a door, an area switches a light on.

1. Select the one that starts something, such as a button.
2. Ctrl+click the one that should react, such as a door.
3. Press Ctrl+K, or choose **Change > Connect**.

A line with an arrow shows the connection. Behind it are two settings: `target` on the first and `targetname` on the second, with the same name. You can also see and change them in the [Inspector](inspector).

## Good to know

- One button can start several things: give them all the same `targetname`.
- When something should happen later, only once, or only for one team, use a [script](script-window) instead.
- A line to nowhere is shown under [Problems](problems).
