# Waypoints
group: Bots
text: The net of ways on which bots walk.
also: Generate waypoints, Add at the camera

## Let the editor make them

Press **Generate waypoints**. It starts at the spawn points and tries where a player can go: walking, crouching, jumping, dropping, climbing ladders and swimming. A small map takes a second.

- **Blue** lines go both ways.
- **Yellow** lines with an arrow go one way, such as a jump from a roof.

| Setting | Meaning |
|---|---|
| apart | The distance between two waypoints. 224 is good. Smaller for narrow houses |
| Only around the selected brushes | Works on a part of the map only. For a new house in an old map |

You can press it again at any time. Waypoints that you made or changed are not touched.

## Change them in the map

Press **Waypoints** on the left (N), or **Edit in the map**. Above the map are five ways to work:

| Way | What a click does |
|---|---|
| **Select** | Chooses a waypoint. Ctrl+click takes more, a frame many. Drag to move them, Delete removes them |
| **Add** | Makes a new one on the floor. **Link with the last** connects it at once |
| **Link** | Click one, then another. Choose **Both ways**, **One way** or **Remove** |
| **Paint** | Gives a flag to all waypoints under the brush, such as "crouch here" |
| **Try a route** | See [Routes](bot-routes) |

## Flags

A flag tells the bot something about a place: crouch, jump, climb, be quiet, only for one team. Generated waypoints have those that they need. The settings of a selected waypoint list all of them, with an explanation.

## Good to know

- More is not better. Bots walk straight between two waypoints, so one at each corner and one at each door is enough.
- Bots do not see walls that are built later. For a door that opens or a bridge that is built, the waypoints are there from the start, and Omni-bot finds out by itself whether the way is open.
- An old map may have old flags. **Convert old flags** makes goals of them.

