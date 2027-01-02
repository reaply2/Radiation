# The editor

> The manual for people who use the editor is in the editor itself: **Help > Manual**, or F1. It has a page with pictures for every feature and every script node. Its texts are in [manual](manual), see [ADR 15](adr/0015-manual.md). This file is the short version.

Start `Radiation.exe` (Windows) or `Radiation` (Linux) from `build/<preset>/bin`. You can also give it a map: `Radiation my.map`, or drop a `.map` file on the window.

## First start

The window "Welcome to Radiation" lists the games it found. Press **Use** beside yours. If yours is not there, press **Choose another folder...** and pick the folder that contains `etmain`. The window says what is wrong when a folder does not work.

Your game files are only read. You can go on without a game, but then you see no textures and models. The window is always under **File > Game folders...**, where you can also add more games, a mod, and extra folders with textures.

## Build your first room

Everything you need is on the left under **Tools**. If you have an empty map open, the middle of the window also offers the first steps.

1. Press **Room** and drag on the ground. The walls, the floor and the ceiling come with it, and the size is shown while you drag. Or press **Start with a room**, which also adds light and spawn points.
2. Press **Room** again and draw a second one beside it.
3. Press **Door** and click the wall between them. The opening goes through both walls. Drag to choose its size, for example for a window.
4. Click a texture in **Assets**, press **Paint**, and click the walls that should have it.
5. Press **Allies**, **Axis** and **Light**, and click where each should stand.
6. Save with Ctrl+S. Ctrl+Z takes back any step.

Then press the green **Play** button, or F9. The next part explains it.

You normally see into rooms from outside, because their outer sides are caulk and drawn as lines only. The button **Look into rooms** changes that.

**Help > Your first map** shows the way from an empty map to playing it with bots, one step after the other, and notices what is done. The button is also at the top of **Tools** until the map has a name.

## Play your map

**Play** (F9) saves the map, compiles it, and starts the game in it. The **Compile** panel shows how far it is, and the whole log.

- **Play here** (Ctrl+F9) starts you where the camera is, on both teams. It uses a copy called `<map>_here`. Your map stays as it is. Fly into a room first, because from outside you fall out of the map.
- **Compile only** (Shift+F9) does not start the game. **Stop** ends a running compile.
- A second Play is quicker, because the editor skips what did not change.
- Problems are listed above the log and in the **Problems** panel. A click goes to the object.
- **If the map has a hole**, a red line leads from a thing in your map to the outside. Press L to fly along it, and Shift+L to go back. Close the hole with a block, not with detail.

Play also puts the script of your map beside it.

Under **Options** in the same panel:

| Option | Meaning |
|---|---|
| Quality | Quick look for building, Normal, or Final for a release. **Copy and change** makes your own, with the options that q3map2 gets |
| Start as | Team and class. Only ET: Legacy can do this |
| Bots | Omni-bot players. When the map has no waypoints yet, Play makes temporary ones. See [Bots](#bots) |
| Screen | The game's own setting stays unless you choose one. The game then remembers your choice |
| More options | Anything else for the command line of the game |
| The exact commands | What the editor runs |

The finished map goes to `etmain/maps` in the home folder of your game, such as `Documents/ETLegacy`. You can choose another one in **File > Game folders...**. The editor warns you when a pk3 file there hides your new map.

### Look at the compiled map

Choose **Compiled light** in the list of view modes, or press 6. The 3D view then shows the light that the compiler made, without textures. It is that of the last compile, so later changes are missing.

Choose **As in the game**, or press 7, for the textures with that light. Markers, tool surfaces and everything else that only the editor has are gone, and the sky is there. Both pictures of the Release window look like this. Fog, flares and shaders with several layers are not shown as in the game.

- **Play > Show portals** draws the openings between the parts into which the compiler cut the map. Those of the part where the camera is are brighter. Many small ones slow everything down. Then make small things detail.
- **Play > Only what the game draws from here** leaves out what the game would. The line at the top says how much that is.

The light is only in the picture when the compiler puts it into the map, as the three presets do. With `-external` or a larger `-lightmapsize` in your own preset the view shows the colours of the corners instead.

### The light of the sky

Many skies shine: they have a sun with shadows, and light from all sides. **Sky** in **Tools**, or **Change > Sky and sun...**, shows this for each sky in the map.

- **Sun:** brightness, colour, direction, height and how soft the shadows are. **Put the sun where I look** takes the direction of the 3D view.
- **Light from the whole sky** makes shadows less dark. **Glow** is an older way, which many skies of the game use.
- **Compile and look** shows the result in the view **As in the game**.
- **Back to how the texture is** removes your changes.

The sky of the game stays as it is. The numbers are saved in your map, and compiling makes a copy of the sky for it, which also goes into a release. Other editors keep the numbers but do not use them.

### The compiler

The editor needs `q3map2`. It looks in the game settings, then in its own folder, then in `build/q3map2`. If you have NetRadiant-custom, choose its `q3map2.exe` in **File > Game folders... > Programs and more folders**. Or build it from a copy of the netradiant-custom source:

```sh
cmake -S tools/q3map2 -B build/q3map2 -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DNETRADIANT=<source folder> -DSTB=<folder with stb_image.h>
cmake --build build/q3map2
```

## Tools

Each tool shows what the mouse does in the bar at the bottom, and its settings above the map. After one use you are back at **Select**. Hold Shift to go on with the same tool.

| Tool | Key | What it does |
|---|---|---|
| Select | Q | Click a thing, then drag it. Arrows move it in one direction, also up and down. The arrows work from any distance. White dots resize it. Shift+drag makes a copy. Shift+click selects one side |
| Faces | J | Click a side, or drag across several. Ctrl+click adds one, a double click takes the whole block. The arrow pushes them, and the bar above the map moves, scales and fits their texture |
| Rotate | R | Drag a ring. Ctrl turns freely |
| Room | O | Drag on the ground |
| Block | B | Drag on the ground |
| Door | H | Click a wall, or drag an opening |
| Invisible | Shift+B | Drag on the ground. Check marks say whether it stops players, bullets or grenades |
| Stairs, Ramp | | Drag in the direction that goes up |
| Fence | | Click corner after corner. **Randomize** makes the boards of a fence uneven and leaves some out. Enter makes it, Backspace takes the last point back |
| Team base | | Click in the middle of the base |
| Health and ammo | | Click a wall, or the floor beside one |
| Command post | | Click a wall, or the floor beside one. Who can build it is above the map |
| MG42 nest | | Press on the floor, drag to where it shoots, let go |
| Mirror the map | Ctrl+Shift+M | Build one half, press **Mirror the map...**, say which half is finished and drag the middle line. The other half becomes its mirror image or the same turned around, for the other team |
| Map format | | **File > Map format...** chooses classic or Valve 220 for new maps, and converts a classic map to Valve 220. Textures stay in place, and undo takes it back |
| Import assets | | **Import...** in the Assets window, or drag files or a folder into the editor. They appear under **Imported Assets** |
| Cylinder, Cone, Arch, Curve | | Drag on the ground. Curve makes pipes, corners and smooth sheets |
| Paint | U | Click a side. Alt+click takes the texture from a side |
| Corners | P | Drag corners, edges or sides. On a curve, its points |
| Cut | C | Draw a line across a brush, then press Enter or choose the part to keep |
| Hollow, Cut out, Join | | Make a selected block hollow, cut its shape out of what it touches, or make one brush of several |
| Objective... | F6 | Ready-made objectives, see below |
| Truck | | A truck or a tank that players escort. Click where it starts, then along the way that it drives, and press Enter |
| Roadblock | | Click on the way of a truck or a tank. The defenders build barriers there, and the attackers blow them up with dynamite |
| Gold | | Click where gold lies that the attackers steal and bring to the truck |
| Path | | Click point after point. Trains and vehicles follow it |
| More things... | E | All other entities, with a search |

A click instead of a drag makes a thing of a standard size. While you drag you can type a number for an exact size or distance. Ctrl leaves the grid, and Escape cancels.

A right click on something shows what you can do with it. In the 3D view that is a short click. Holding the button looks around.

The first spawn point brings two more things that the game needs: a spawn area for its team, and the view that spectators start with. If a map has none, **Problems** shows a button that adds it.

### Ground

**Ground** (M) makes hills and valleys.

1. Drag on the grid for its size, or click for a large piece. It gets the current texture, a hidden floor below, and a box of sky around it, so that the map is closed.
2. Choose **Raise**, **Lower**, **Smooth** or **Flatten** in the **Ground** window, and hold the mouse button on the ground. **Size** and **Strength** change the brush. Shift turns raising into lowering.
3. For a path or rocks, click another texture in **Assets**, choose **Paint**, and draw. **Erase paint** brings the first one back.

**Shapes** make larger things at once:

| Shape | How | What it does |
|---|---|---|
| Road, Ditch, Ridge | Click point after point, then Enter or a double click | Follows the way with soft sides, and paints it |
| Tunnel | Click where it begins and where it ends, with bends between if you like, then Enter | Goes through a mountain or below the ground, with walls, a floor, a round or flat ceiling, and lamps |
| Hill, Plateau, Crater, Rough | Click | Shapes the ground around that place |
| Hole | Click | Cuts through the ground, with walls and a floor |

After placing a shape, its settings and its points still change it: move a slider, pick another texture, or drag a point. Escape or the next click on the ground is the end of that. Click a texture in the window to use the one that is chosen in **Assets**.

A tunnel stays **Above the ground** unless you choose **Below the ground**. If there is no hill on its way, a mountain rises over it. **Mountain** is the rock above the ceiling, **Mountain sides** says how far it reaches, **Paint the mountain** gives it a texture such as rock, and **Another mountain** makes other bumps. If a hill is there already, the tunnel goes through it.

**Trees, plants and rocks** spreads them over the ground while you hold the button, turned and sized a little differently each. Shift takes them away.

- Click **Trees**, **Bushes**, **Grass**, **Rocks**, **Desert** or **Winter** for a mix. The pictures below add single kinds or take them out.
- **Distance** makes a thick forest or a few trees. **Not on steep places** leaves cliffs free.
- A model that you click in **Assets** is used instead. The plants are in Assets too, below `models/spline`, to place one by one.
- Players bump into trunks and rocks, and walk through leaves. Many trees in one view cost the game time, so look at the frame rate in large forests.
- The editor makes these models from the pictures of your game. They become a part of the compiled map, so players need nothing extra. NetRadiant does not know them.

**Paint steep places** puts a texture on everything that is steeper than the angle. **Finer** makes the cells half as large, for more detail.

One stroke or shape is one step of undo. Each piece of the ground (8 by 8 cells) can have up to six textures, which blend into each other. In the editor the border between the two looks grainy, in the game it is smooth. The paint is kept as a comment in the `.map` file, so it is lost when NetRadiant saves the map. The hills stay.

### Things that engineers build

**Buildable** (K) makes a bridge, a ladder, a tank or anything else that engineers build with their pliers.

1. Click what they build: a block, a shape or a model. Ctrl+click takes several. What was selected before is used as it is.
2. Click where the crates stand.

The crates, the area where engineers can work, the links between them and the script are made for you, as one step of undo. Above the map you choose the name, the team, how many seconds it takes, whether the other team can blow it up, and whether it is on the list of objectives.

To change it later, select any part of it. The **Inspector** then has **Build something else instead**, **Put the crates elsewhere** and **Fit the area**. If crates stand outside of their area, **Problems** says so and has a button that repairs it.

### Break, behave, scale

The buttons **Break...** (Ctrl+B), **Behave...** and **Scale...** above the map work on the selection. A wall gets a ragged hole that explodes, a platform becomes a lift, and more. The map shows the result while you change the settings, and **Keep it** makes one undo step. **Landscape...** in the tools makes hills, a path, water and plants at once, and **Fit the ground to it** makes the ground level below a building. Details with pictures are in the manual (F1).

**Real place...** opens the tab **World** (Ctrl+F4), a map of the whole Earth. Move freely, put the orange frame anywhere, and press **Build this place** to get its houses, streets and hills. Files from QGIS work too (GeoJSON, GeoTIFF).

### Repeat and drop

**Repeat** (Ctrl+Shift+D) makes many copies of what is selected, in a row, as stairs or in a circle. The map shows them while you change the numbers. **Drop** (End) lets everything selected fall down until it stands on something.

### Groups

A group is anything that you want to select and move together: brushes, doors, lights, models, spawn points.

- Select the parts, with Ctrl+click or a box, and press **Group** above the map, or Ctrl+G. A door in a group is still a door.
- One click selects all of it. A second click selects one part.
- **Ungroup**, or Ctrl+Shift+G, takes it apart. Everything stays where it is.
- **Outliner > Groups** lists all groups. There you can rename them, look at them and take them apart.

A copy of a group is a group of its own. Groups are saved in the map in keys that the game ignores.

### Models that stop players

The game only draws a model, so players would walk through a chair. The editor adds invisible shapes when it compiles, and players, bullets and bots then stop at the model. Every model that you place gets this by itself.

- **Collision** in the Inspector has three choices: **Fits its shape** makes up to 12 simple pieces, such as the seat, back and legs of a chair. **One box** is enough for a crate. **None** lets players walk through.
- Select a model to see its shapes as green lines.
- **Models that you placed earlier** are listed under **Problems**. **Fix** makes one solid, and **Fix all that is safe** all of them. Models named grass, bush, leaf or plant are not listed, and the leaves of a tree stay soft.

The shapes follow the model when you move, turn or resize it. They are not in your map file, only in what the compiler gets.

### Prefabs

A prefab is a part of a map that you use many times, such as a bunker or a lamp.

- Select the parts and choose **Change > Make prefab...**. It goes into the folder `prefabs` beside your settings, with a picture.
- In **Assets**, choose **Prefabs**, and drag one into the map or double-click it.
- The first click selects the whole copy, the second one a single part.
- When you have changed one copy, **Update prefab** makes the file and all other copies like it. **Refresh prefabs** brings changed files into the map. **Unlink prefab** makes one copy independent.

NetRadiant and the game see ordinary brushes and entities.

## Objectives

**Objective...** (F6) adds a finished part of a game: the things in the map and the script that makes them work. Give it the name that players will read, and choose who attacks.

| Objective | What happens |
|---|---|
| Rules of the match | Time limit, how often the teams come back, and who wins when the time is over. A map needs this once, and the others add it when it is missing |
| Blow up a wall | The attackers plant dynamite to destroy it |
| Steal documents | The attackers carry them to the place with the goal |
| Build a bridge | Engineers build it, and the others can blow it up. Until it is built, the game shows only crates beside it |
| Command post | Either team can build it. Until then the game shows crates in its place |
| Capture a flag | Who touches it gets the spawn points around it |
| Escort a vehicle | A truck or a tank of the game drives while an attacker is near, and stands still when nobody is. Draw its way with the button **Truck**. It can be damaged and repaired |

**Truck** draws a way: click along the ground, drag a point to move it, click the line for a point between, and press Backspace to remove one. Corners become round, and the way follows hills and bridges. Select the vehicle later and press **Change the way...** in the Inspector. The script then follows the new way, and nodes that you put between two parts of it stay there. The Inspector also changes its kind and its strength, and lists its roadblocks and its load. After you dragged a roadblock, press **Fit roadblocks to the way**.

The others get a new block, which you can change afterwards. When you have shapes of your own selected, the window asks whether to use those instead. They then go away when the objective is destroyed. The ground cannot be used, because the whole ground would go away.

The attackers win when the wall, the documents and the vehicle that you added are all done. The rest helps them, but does not count. Move everything where you want it afterwards. One Undo takes back the map and the script together. Bots do not know these objectives yet.

**Plan the match...** (Shift+F6) puts several objectives in an order, where each one opens the next, with spawn points that move along.

## Scripts

A script decides what happens in a map: doors that open after an event, messages, moving things, winning. Open the **Script** window beside the map (F4), or right-click a thing in the map and choose **Add script**. The game reads the script from `<map>.script`, which the editor saves together with your map.

### Learn it step by step

**Help > Learn scripting** has 204 short lessons, one or more for each event and each node. The button is also at the top of **Tools** and in the Script window, and each node has **Learn this node** in its settings.

- The lessons open a small practice map with a gate, a crate, a tank, a truck and more. If your own map has changes, you are asked to save them first, and **Back to my map** opens it again.
- You build a real script yourself. The next place to click has an orange frame, and the text says what to do and why. The lesson notices when it is done. **Do it for me** does one step.
- **Try it** plays the script and tells in plain words what happened.
- **Use it in my map** puts the nodes of the lesson into the script of your map. Then choose your own things in them. The editor marks what is still missing.
- Finished lessons have a green name. Begin with the chapter **Start here**: six lessons that show how everything works.

### Nodes

A red node is an **event**, such as "When somebody uses it". When it happens, the nodes below run from top to bottom.

- **Add a node:** click the blue plus below a node, or press Space. The list has groups that open with a click. You can also write what should happen in plain words, such as "play a sound" or "open". Enter takes the first one. The name that the game uses stands beside it.
- **Write a whole sentence:** `wait 2 s, then announce The gate opens, then trigger gate open_up` makes three nodes with their settings. Names in your map and your numbers are understood, also as `if hits is 3`, `add 1 to hits`, `repeat 5 times every 2 s` or `wait until hits is at least 2`. The green text shows what will be added.
- **The next node, ready to take:** below the selected node a pale one shows what probably comes next, with its settings. Tab or a click adds it, Right and Left show others. Press Tab again and again to build a whole chain. Only nodes that your map has things for are shown.
- **Ideas** in the bar lists whole scripts that fit the things in your map: a door that nothing opens and the button beside it, a lift between its two markers, a message when an objective falls, the rules of the match. **Add** makes all nodes, and names the things that need a name.
- **Repair all** in **Problems** does every repair that takes nothing away, in one step of undo.
- **Often used here:** before you write anything, the list begins with what usually comes next, and with what this script did there before. Empty names are filled in when the editor can tell what you mean.
- **Change it:** click a node. Its settings are on the right, with an explanation and an example. **Pick** lets you click the thing in the map that you mean. Sounds, paths and names have lists. Times are in seconds. A setting that is still empty is orange, and the node says what to choose. **Try it** on an event lets it happen in a test run.
- **The line above the nodes** says whether the script has mistakes. **Show** goes to the worst one, and the button beside it repairs it when that is possible.
- **Move around:** drag with the right button, and turn the wheel to zoom. Drag on empty ground to select several nodes. Copy, paste, delete and undo work as in the map. This window has its own undo steps.
- **Decide something:** the flow nodes do what a script cannot do by itself: If, Repeat, One at random, Count to, Only once, Gate, One after the other, and these:
  - **If several** compares two or more numbers at once. All must fit, or any one.
  - **Choose by number** has an output for each value, and one for all others.
  - **Wait until** goes on once a number fits.
  - **When all have happened** has several inputs, and goes on when each was reached. The inputs may come from different things, such as two generators.
  - **By chance** says Yes as often as you like.
- **See what starts what:** a violet line leads from a Tell node to the event that it starts. A double click on the node goes there. An event lists what starts it, and **In words** tells what it does.
- **Groups:** click a node and press **Group** (Ctrl+G) to put a box around everything that is connected with it. Give it a name and a colour on the right, with a colour wheel. The small arrow in its title collapses it to one small box, and **Collapse all** does it for every group. The game never sees groups.
- **Find your way:** when not everything fits, a small overview is in the corner. Click or drag in it.
- **Numbers** have names here, such as `doors_open`. The editor gives each one a place in the memory of the game, and shows how many are left.
- **Things that happen in the map:** the group Events has When a player spawns, When a player comes near, When something is used, Again and again, After some time, and When a number changes to. They belong to nobody, so there is no script name to choose. The first two can also show a text that only this player sees.
- **More to use:** In turns, At the same time, Now and later, Not too often, Count down, If a number against another, Calculate, Show a message in the middle, Sound for everybody, Sound at a place, Explosion, Smoke, Shake the view, Danger zone, and A team wins. Where something happens is the place of a thing in the map. An empty `info_notnull` with a targetname is enough. Compile the map again after you add one, because these nodes put invisible entities into the compiled map.
- **Functions:** select nodes that belong together and choose **Make a function of them...** to use them in more than one place, with settings of their own.

**Write it as text.** At the top left of the Script window are three buttons: **Nodes**, **Nodes and text** and **Text**. The text has colours, line numbers, suggestions while you type (Ctrl+Space), help for the settings, marks at mistakes with repairs (Ctrl+.), find and replace, and the usual keys for lines. Nodes and text are one script: a change on one side shows on the other after a short pause, and nodes that the text does not touch keep their places. Text that is not finished waits, and the line below it says why. Lines that a node such as If writes by itself are darker, and changing one asks whether the node should become plain nodes. The page **Write a script as text** in the manual has all keys.

Buttons below open these pages, and **Hide** closes them:

- **Test run** plays the script without the game. Press **Let something happen...** to send an event, and drag the time to see what ran, what waits, and all numbers. A red dot on a node stops the run there. This is a simulation of the script only, without players and physics.
- **Problems** lists mistakes. The game does not start a map with an unknown action, so look here first. Many have a button that repairs them: it corrects a misspelled name, adds the event that is missing, or puts in a wait. The settings of the node have the same button.
  - It knows what stops the game while a map runs, such as an empty message, a speed of 0, a colour of the fog without brackets, or a wait at random between two times that are too close.
  - It knows what the things in your map can do. A light, for example, is gone when the map starts, so no script can find it. The lists of names leave out what does not fit the node.
  - It warns when the list of objectives would come only after a countdown, and moves it to the top of the event.
  - It checks for the game that you chose, because the original game and ET: Legacy differ.
  - An empty list means that no known mistake is in the script. It cannot tell whether the script does what you had in mind, so try it with **Test run** and in the game.

**Colours in messages.** Texts for players can have the colours of the game. Type them as codes, such as `^1` for red and `^6` for pink, or mark some words and click a colour below the text. Without marked words, everything after the cursor gets the colour. The preview shows how it looks in the game, and the node, the test run and the lessons show the colours too. **No colours** takes them out. Omni-bot listens for the exact text with its codes, so when you change the colours of a message that bots react to, the Bots window offers to take over the new text.

**One rule surprises everybody:** a thing runs only one event at a time. If a second one comes while the first waits, and the second waits too, the rest of the first never runs. Problems tells you where this can happen, and the test run shows it.

If you open a map that has a script already, it becomes nodes. Comments and everything you do not change stay in the file as they were. The places of the nodes, flow nodes and names are in `<map>.script.graph`, which the game does not need. If another program changes the script, a bar asks what to do: **Merge** takes over the events that changed, **Use the file** forgets your nodes, and **Keep mine** replaces the file at the next save.

### Ready-made scripts, find, rename

**Build > Ready-made scripts...** (Ctrl+F6) adds an alarm, a lift with two buttons, an ambush and more. **Find in the script** is on the left of the Script window (Ctrl+F). **Edit > Rename everywhere...** (Shift+F2) changes a name in the map and in the script at once. Ctrl+F in the map opens **Find and replace**.

### Watch the script in the game

Tick **Watch in the game** in the Script window before you press Play. While the game runs, each node lights up when the game runs it, and the list **In the game** below shows every event and action with its time. A click on a line goes to the node. The game shows its messages about it in its own console too, so turn it off when you only want to play.

## Bots

Omni-bot plays on a map when it knows where it can walk (waypoints) and what there is to do (goals). It comes with ET: Legacy.

The quick way: choose a number of **bots** and press **Play**. A map without waypoints gets temporary ones. To make your own, open the **Bots** window (Shift+F4):

1. **Generate waypoints** starts at the spawn points and finds where players can walk, crouch, jump, drop, climb and swim. Blue lines go both ways. Yellow lines with an arrow go one way, such as a jump down. You can generate again later, or only around selected brushes. Waypoints that you made or changed stay.
2. **Goals** has suggestions for places to defend, attack, snipe and mine near your objectives. Add all or some, or add your own at the camera. The game itself adds building, planting dynamite and carrying documents, and the window lists those too.
3. **Reactions** says what bots do when the game announces something, such as "stop defending the wall" when it is gone. Suggestions come from the announcements in your script. When you change the text of an announcement, the reaction is shown as a problem with a fix.
4. **Routes** shows the way from one place to another, for a team, a disguised covert ops, and with walls gone or bridges built. It can colour all waypoints by how far they are.
5. **Checks** lists waypoints in walls, links through walls, places without a way in or out, goals out of reach and old flags. A click goes there.

The **Waypoints** tool (N, or the button on the left) works on them in the map: select, add, link both ways or one way, and paint flags with a brush. Undo and Delete mean waypoints while the tool or the window is active.

| File beside the map | Has |
|---|---|
| `<map>.way` | Waypoints. Version 8, or 9 when you choose it or the file had it |
| `<map>_goals.gm` | Goals |
| `<map>.gm` | Reactions and routes, between two marked lines. Your own code around them stays |
| `<map>.bots` | What Omni-bot has no place for, such as which waypoints were generated |
| `<map>.way.csv` | Only when you press **Write table**. **Read table** takes it back in |

All are saved with the map. Play uses a copy of Omni-bot in the folder of the editor, made on the first use (about 80 MB), so the game folder does not change. A folder outside of the game that you set in the game settings is used directly.

**A wall from an older version of this editor** has the key `health` 0, and bots leave it alone. Generating waypoints tells you. Set `health` to 100.

## Release your map

**Release...**, the orange button beside **Play**, puts everything that players need into one pk3 file.

1. Write the names and texts that players see, the game modes, and the time limit.
2. Write what the limbo screen tells each team: an overview, and a text for each objective of the script. They go into `<map>.objdata` beside the map.
3. Take the picture for the loading screen from where the camera is, and the command map from above. **Import a picture...** takes one of your own instead. The first two show the compiled map with its light, so the editor compiles it first when something changed. The command map also writes the area of the map into it. **Make the styled command map** draws it in the style of Counter-Strike 2 instead, without compiling (see [ADR 19](adr/0019-radar-style.md)). Without one, the compiler gets an area by itself, because mortar shells need it to fly above the sky.
4. Press **Compile and make the pk3**. Choose the preset Final first.

The file goes into the folder `release` beside your map. The window lists what is in it. It also says what the map asks for but nobody has, and what comes from other people's archives. Files of the game itself are left out. Play it once with a game that has only this file before you give it away.

## Changing things

- **Inspector** (right): place and size as numbers, and all settings of an entity with an explanation, taken from the source of the games. Settings that name another entity, a model or a sound have a list to choose from. For surfaces it has shift, scale, turn, fit and a picture of how the texture lies.
- **Outliner:** all objects with search, hide and lock. **Layers** and **Sets** are beside it. A set remembers a selection under a name. Hidden things are only hidden in the editor, and the game still has them.
- **History:** every step. Click one to go back to it.
- **Connect** (Ctrl+K): select a trigger, then Ctrl+click a door, and connect them. A line shows it in the map.
- **Copy and paste** use the text of `.map` files, so they also work between this editor and a text editor.

## After a crash

A copy of unsaved work is written one minute after your last change. You can change the time under **Edit > Preferences**. After a crash the editor offers the copy at the next start. Your own file never changes until you save.

## Moving around

| View | Do this | What happens |
|---|---|---|
| 3D | Hold the right button | Look around. W A S D fly, Q and E go down and up, Shift is faster, the wheel changes the speed |
| 3D | Middle button | Moves sideways |
| 3D | Alt and left button | Turns around the selection |
| 3D | Wheel | Forward and back |
| Flat | Right or middle button | Moves the view |
| Flat | Wheel | Zooms around the mouse |
| All | Click | Selects. Another click in the same place goes one deeper |
| All | Ctrl+click | Adds to the selection or takes away from it |

The bar at the bottom always shows what the mouse can do at that place.

## Keys

| Key | Command |
|---|---|
| Ctrl+P | Command palette: find any command by name |
| Ctrl+N, Ctrl+O, Ctrl+S, Ctrl+Shift+S | New map, Open map, Save map, Save map as |
| Ctrl+Z, Ctrl+Y | Undo, Redo |
| Ctrl+X, Ctrl+C, Ctrl+V, Ctrl+D, Del | Cut, Copy, Paste, Duplicate, Delete |
| Arrows, Page Up, Page Down | Move the selection by one grid step |
| Ctrl+A, Ctrl+I | Select all, Invert selection |
| Ctrl+G, Ctrl+Shift+G | Group, Ungroup |
| Ctrl+H, Ctrl+Shift+H, Shift+H | Hide, Hide everything else, Show everything |
| 1 to 7 | Textured, Lit preview, Wireframe, Flat colours, Overdraw, Compiled light, As in the game |
| V | One view or four |
| G, [ and ] | Grid on or off, smaller, larger |
| T, I | Show or hide tool surfaces such as caulk and clip, look into rooms |
| F, Home | Look at the selection, look at the whole map |
| F4, F6 | Script window, Add objective |
| F9, Ctrl+F9, Shift+F9 | Play, Play here, Compile only |
| L, Shift+L | Follow the leak line, go back on it |
| Esc | Stops the drag, then the tool, then the selection |
| F5 | Reload game files |

Keys without Ctrl work while the mouse was last used in the map. Change all of them under **Edit > Keyboard shortcuts...**. Under **Edit > Preferences...** you can choose the keys of NetRadiant instead.

## Assets

The **Assets** panel shows textures, shaders, models and sounds. Search looks at names and at your own tags. On the left you choose what it is, such as wood, doors or trees, or a folder of the game files, and above them a map of the game such as goldrush. The list then shows only what that map uses. "The open map", "Used lately" and "Favourites" narrow it too. The pictures stand below headings that fold. Rest the mouse on one to see it large. Models can be turned on the right, and sounds show how loud they are. Click something to see which file it comes from, and which other files it hides. A click on a sound plays it.

The textures also hold the other pictures of the pk3 files, under **Pictures of models**, and **Other pictures** in the list of folders: those of models, signs, icons and effects. They work on walls like any texture. Their name in the map begins with `pak/`, and the editor gives the compiler and the game a shader for them, which also goes into a release. Other editors do not know these names.

The game files name some hundred textures that they have no picture for. They would look broken in the game, so the list leaves them out. **Without picture** shows them. "tool" stands for surfaces such as clip, which are never seen.

Spawn points have an arrow that shows where the player will look, blue for the Allies and red for the Axis. A new one looks the way the camera looks. To turn it, use Rotate or its angle in the Inspector.

A click on a texture makes it the current one for building and painting. A double click puts it on everything that is selected. You can also drag it onto a surface. Drag a model or a sound into the map to place it. All of this can be undone.

The editor notices when files in the game folders change, and loads them again.

## Problems

**Something is in the editor, but not in the game?** These are the usual reasons, and Problems finds the first two and repairs them with **Fix**:

- Its texture is a sky, or all its sides are `common/caulk`. The game does not draw those on doors, walls to blow up and other things that are not part of the world.
- The ground became part of a wall to blow up. This could happen in earlier versions. **Fix** makes it ground again, and puts a new wall in the middle of it.
- It is built only later, such as a bridge. The crates beside it show the place.
- It is dark there. Add a light, or look at it with **Lit** in the list above the map.

When the chosen texture is a sky, new blocks and stairs get the last texture that can be seen. Rooms still get it, for a sky all around. To put a sky on a block on purpose, use **Paint**.

The **Problems** panel lists what is wrong with the map, and textures and models that are missing. A click goes to the place. **Fix** solves simple problems for you, such as two brushes in the same place, and Undo takes it back. In the 3D view a missing texture is a pink checkerboard. A tool surface without a picture has a plain colour.

## What the pictures do not show

- **Lit preview** uses the 32 nearest light entities, without shadows, spotlights or light from the sky. Compile the map to see the real light.
- **Shaders** show one picture with its transparency, movement and sky. Several layers over each other are not mixed.
- **Fog** is a plain tint.
- **Models** in ASE and OBJ format are not read yet. They appear as boxes.

## Easier to see and use

**Edit > Preferences** has a text size up to 36, **High contrast**, **Colours for colour-blind people**, and **Less movement**. All panels work with the keyboard: Ctrl+Tab changes the window, the arrows move, Space presses, and Ctrl+P finds any command. Drawing in the map needs a mouse. Sizes and places can be typed in the Inspector.

## Your settings

They are in `%APPDATA%\Radiation` on Windows and `~/.local/share/Radiation` on Linux, with the thumbnails beside them. `--data-dir <folder>` uses another place. `spline-mcp --config <that folder>/profiles.json` uses the same games. The editor was called SplineEditor before. At the first start it copies your settings, prefabs and imported assets from the old folder, and leaves that folder as it is.

## Without a window

`Radiation --help` lists the options for pictures and measurements, such as:

```sh
Radiation my.map --game "C:/Games/ET" --screenshot out/my.png --view lit
Radiation --bench --json out/window.json
```

`Radiation --serve <name>` runs without a window for `spline-mcp --attach --attach-name <name>`.

All of them need a graphics driver with OpenGL 4.5, but show nothing on the screen.
