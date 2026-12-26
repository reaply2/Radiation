# Textures
group: Build
text: Paints surfaces, and moves, scales and turns the pattern on them.
also: Paint, Paint textures, Fit texture, Use current texture on selection, Textures

![Painting with a click.](paint.png)

## Four ways to give something a texture

1. **Before building:** click a texture in **Assets**. New blocks get it.
2. **Paint** (U): click single sides, one after the other.
3. **Double-click** a texture in Assets: everything selected gets it.
4. **Drag** a texture from Assets onto a side.

With **Paint** in your hand, Alt+click takes the texture from a side. Then click others to give it to them. That is quicker than looking for it in Assets.

## How the texture lies

Select a side with [Faces](faces). The Inspector then has:

| Setting | Meaning |
|---|---|
| Shift | Moves the pattern |
| Scale | How large it is. 0.5 is usual. Larger numbers stretch it |
| Turn | In degrees |
| Fit | Once, or as many times as you say, exactly from edge to edge. For doors, posters and signs |
| Align texture | Puts it at an edge or in the middle |
| Wrap around | Continues the pattern from the last side around a corner |
| Mirror texture | Turns it around when writing is backwards |
| Reset | As on a new block |

The small picture shows how the side lies on the texture. You can drag in it.

## Textures with a job

Those in the folder `common` are tools. Nobody sees them in the game, or only in a special way.

| Texture | What it does |
|---|---|
| `caulk` | Not drawn, but solid. For all sides that nobody can see |
| `clip` | Stops players, but not bullets. To smooth corners and to close roofs |
| `clipmissile` | Stops players and grenades, but not bullets |
| `clipweap` | Stops players, bullets and grenades. Collision for models |
| `trigger` | For areas that react when a player walks in |
| `origin` | Marks the point around which something turns |
| `hint` | Helps the compiler to divide the map. For experts |

**Tool surfaces** (T) shows and hides them. For the ones that stop somebody there is a tool with check marks: [Invisible blocks](invisible).

## Around a corner

With **Paint**, Shift+click goes on around the corner: click the first side, then Shift+click the one beside it, and the picture continues without a break. Go around a pillar or along a bent wall like this. Alt+click takes the texture from a side first.

## Sides that nobody sees

**Change > Hide unseen sides** finds sides that other solid blocks cover completely, and stops the game from drawing them. It works on the selection, or on the whole map when nothing is selected. It never touches a side that could be seen, and one undo takes it back.

## Good to know

- A pink checkerboard means that the texture is missing. [Problems](problems) lists all of them.
- Textures from another map only work for players who have that map. When you [release](release) yours, the editor packs what is needed.
- Textures whose name begins with `pak/` are pictures of models, signs and icons. The editor makes them usable on walls.
- Sky textures are special. See [The sky](sky).

