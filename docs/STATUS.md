# Status

Last update: 2026-12-25. Milestones 1 (Foundation), 2 (See a map), 3 (Edit a map), 4 (Play a map), 5 (Script a map), 6 (Bots) and 7 (Polish and release) are built and tested on Windows. Milestone 7 was tested less than the others, because the user asked for speed. A room from the editor, and a map with all ready-made objectives and their script, run in ET: Legacy 2.83.2. **Linux and the original game 2.60b have never been tried.** The project is local only, without a remote repository.

## Works, checked on Windows 11 with Visual Studio 2022

- **Build:** debug, release and address sanitizer presets build without warnings, and all tests pass in debug and release on 2026-12-25, except two that need real files and were skipped. The one for real map scripts was run by itself and passes, the one for real bot files not since milestone 6. The address sanitizer ran the 59 for maps, undo, building, ground, prefabs, releases and script watching, and the whole set in milestone 6. Seventeen of them drive the real window while it is hidden, with a simulated mouse and keyboard, and check the map or the pixels.
- **Building** (see [editor.md](editor.md)): room, block, ramp, stairs, cylinder, cone, arch, curves, doors and windows, cut, hollow, cut out, join, corners and edges, rotate, mirror, painting, texture fit and shift with texture lock, typed sizes, copy and paste, groups. All of it is on visible buttons, in menus and in the command palette.
- **Invisible blocks:** the button **Invisible** draws them, and check marks there and in the Inspector say whether they stop players, bullets and grenades. Unit tests cover every combination for both games, undo and the check of the map, and a test in the hidden window draws one and presses the marks. A map with all four kinds was compiled with the real q3map2, and the ET: Legacy 2.83.2 server itself was asked with traces for a player, a shot and a grenade: each kind stopped exactly what is ticked. Bullets without players needs `func_fakebrush` of ET: Legacy, works only for straight boxes, and the editor says so when it does not. **Not checked: nobody walked or shot against one in a running client, and 2.60b.**
- **Stairs that fit their size, and spiral stairs:** with **Steps fit the size**, stairs make new steps when they are scaled, by the dots, by numbers or in the Scale window. A spiral turns on with its new steps. The recipe is in the key `_stairs` of the group and only counts while the steps still look like it, so work by hand is never replaced without asking. Unit tests scale, turn, mirror and paint them, walk up spirals of 90 to 1,000 degrees, and read damaged keys. A test in the hidden window draws both, drags them higher and presses the switch. Three spirals were compiled with the real q3map2 and looked at with their light. Before, a spiral whose lowest and highest step covered most of its circle was taken for a room when it was resized, and its ends were pulled apart; a test with 300 random stairs, each scaled up to 6 times, guards that now. **Not checked: nobody walked on a spiral in the running game.**
- **Mortar shells fly above the sky:** the compiler's copy of a map gets `mapcoordsmins` and `mapcoordsmaxs` when it has none, and `<map>_tracemap.tga` is made from the compiled map for the original game. Checked in the ET: Legacy 2.83.2 server (`[realmortar]`) with shells from `shooter_mortar`, which the game moves with the same function as those of players: with the area that the game takes by itself they were gone at the sky, with ours one flew to 1,493 units, came back through the sky and exploded where it should, 3,000 units away. Below a roof that is above the sky it was deleted, and the editor warns about that. Unit tests read the picture of heights as the game source does. **Not checked: a player with a mortar in a running client, and the picture in 2.60b.**
- **Assets by what they are:** 21 groups for textures, 12 for models and 8 for sounds, from the names and shaders. Of about 4,800 things of the installed game 45 are under Other, and a sample of the rest was looked at. Headings, large pictures, models that turn, waves for sounds, own pictures for invisible surfaces, and a list of what was used lately. Looked at with the installed game. Not checked: turning a model by hand.
- **Trucks and tanks to escort:** the button **Truck** makes a truck, a Churchill or a Jagdpanther from models of the game, with wheels or a turret, sounds, an area that travels along, a way that follows the ground, and the script. Unit tests plan ways over a hill and a bridge, drive all three in the simulator for both games, change the way with a node of the user in it, and turn all of it. A test in the hidden window clicks, drags, undoes and changes one. All three drove their whole way in a dedicated ET: Legacy 2.83.2 server without a window, where a script stood in for the player. Not seen: a player beside it, the turning wheels and tracks, and the sounds in a client.
- **Standard archives:** pak0.pk3, pak1.pk3 and pak2.pk3 are looked for in the home folder and the game folder, and the Game folders window says which are there. Checked with the installed ET: Legacy: all 3,444 entries of the three can be found by name.
- **Scripts as text:** the Script window has **Nodes**, **Nodes and text** and **Text**. The text editor is our own: colours, suggestions with help, help for settings, brackets that close, mistakes underlined with repairs, find and replace, go to a meaning, rename, moving and commenting lines. Text and graph are one script, see [ADR 10](adr/0010-script-graph.md). Unit tests make 1,500 random edits and compare the result, read 3,000 damaged scripts and compare the words with the parser, and type a line into scripts of real maps, where no other letter changed. A test in the hidden window types a whole script with keys: suggestions, undo and redo, a change from both sides, unfinished text while saving, a repair, find, moving lines, and lines that an If writes. Another one brings unfinished text back after a crash. A frame with 2,000 nodes as text takes about 2 ms (95% below 3.5), and bringing one line into the graph 30 ms in a job. On 2026-12-25 `window_script_2000_drag` missed its 8 ms with 8.8, and the version before this work with 8.4 on the same evening, so the laptop was slower than at the last measurement (3.2). **Not checked: writing with an input method such as Chinese, and typing by hand for a long time.**
- **The back of the truck is solid:** two sides and a front wall, open behind. Older maps get it with Play. Checked with traces against the solid blocks in a unit test, and the compiled truck still ran its whole test on the ET: Legacy 2.83.2 server. **Not checked: nobody walked against it in the running game.**
- **The gun on the tanks:** gun and player sat inside of the tank, because it did not say with `tagent` which part has the gun. New tanks do, as in goldrush and fueldump, and Play adds it to older maps. Checked: the part has the tag `tag_player` that the game looks for, the compiled map has the keys, and both tanks still ran the whole test on the ET: Legacy 2.83.2 server. **Not checked: nobody sat at the gun in the running game since.**
- **Groups of nodes** in the script window: name, colour wheel, collapse, expand, one in another, kept in `<map>.script.graph`. Unit tests save, read, copy, arrange, undo and take them apart, with damaged and older files too, and the script text stays the same. A test in the hidden window does the main steps with the mouse.
- **Damage, roadblocks and gold, as in goldrush:** a vehicle can be damaged by explosives and repaired by engineers, and changes between truck, Churchill and Jagdpanther with everything on it. The button **Roadblock** puts barriers on its way, which the defenders build and dynamite destroys, until the vehicle is past. The button **Gold** makes one or two crates to steal, with red blocks on the truck. Unit tests drive every combination in the simulator for both games and take everything back until the script is as before. On a dedicated ET: Legacy 2.83.2 server all three kinds were damaged, repaired, stopped at a roadblock, and drove to the end after a real explosion broke it. The truck was loaded first.
- **Things that engineers build come back after they were destroyed:** the scripts of the bridge and the command post waited for `destroyed`, which the game never sends to them. They now use `death`. Older maps get a warning with a fix.
- **Tools that do a lot in one step** (see [ADR 16](adr/0016-one-step-tools.md)): walls with a hole that breaks out, whole landscapes, ground that fits a building, plans of a match with stages, nine behaviours, scaling, find and replace, showing and hiding by kind, counts against the limits of the game, adding another map, hiding unseen sides, balls and rocks, painting around corners. Unit tests, and one test in the hidden window for all windows with undo. A landscape with a plan of four stages and three breakable walls was compiled with the real q3map2 and ran in a hidden ET: Legacy 2.83.2 server: each stage opened the next one and moved the spawn points. No player has walked through it.
- **The World tab**: OpenStreetMap over the whole Earth, satellite, shaded hills, random and saved places, a frame with handles. Tested with a painted map in place of the servers: moving, zooming, clicking, the date line, the poles, no connection, building and undo. Also looked at with the real servers: streets, Europe from afar, hills and satellite, 2 seconds for a new screen. Not checked: whether each of the 73 places in the list is at its best point, and Linux.
- **Thin water in the view:** the editor did not draw water whose shader has both `qer_trans` and `alphaFunc`, such as `liquids_sd/siwa_water`. The game always did. Fixed, with a test that looks at the pixels.
- **Bridges of real places:** all lines of a bridge become one deck from bank to bank. Unit tests walk over made-up ones without a step that is too high or a gap: with ten lines cut in the middle of a river, with a bend, with a ramp that turns back, with a street below, and one longer than the map. 60 random tangles gave only valid blocks. The same walk with the real data of Linz passes on all its bridges, and it was looked at in the editor. Not built: towers, cables and arches above the deck.
- **Maps of real places** (see [ADR 17](adr/0017-real-places.md)): search, heights, buildings, streets, bridges, water, walls and trees, and files from QGIS. Checked with a town that we made up: all corners within 0.4 metres, the ground within 0.15 metres. Coordinates against known values. That town, and a city of 865 houses, were compiled with the real q3map2 and ran in the ET: Legacy server. The same with the real center of Carentan in France: 205 buildings from OpenStreetMap, heights from Terrain Tiles, with the search and the download by the window itself. Not tried: files that a real QGIS has saved, other places, playing in it, and Linux.
- **Ready-made scripts, find in the script, rename everywhere:** unit tests build all nine scripts for both games without a warning. Two of them ran in the server.
- **Entities:** spawn points, lights, models, sounds and all 234 classes from the source of both games, with their settings explained. Links and paths are drawn, and a path can be played.
- **Ground** (see [editor.md](editor.md) and [ADR 12](adr/0012-finishing-a-map.md)): made, raised, smoothed, flattened and painted with a second texture in the hidden window, with textures of the installed game. The real q3map2 compiled it without a hole, and the compiled map holds the blended surfaces.
- **Shapes in the ground** (see [ADR 13](adr/0013-ground-shapes.md)): roads, ditches, ridges, tunnels, holes, hills, plateaus, craters and rough ground, up to six textures on a piece, paint on steep places, finer cells, and scattered models. Unit tests walk through 24 different tunnels and look for gaps. The real q3map2 compiled ground with a hill, a tunnel, a road and a hole without a leak, and pictures from inside ET: Legacy 2.83.2 show them. Ground with three or more textures on one piece was checked in unit tests and compiled, not looked at closely in the game.
- **Manual** (see [ADR 15](adr/0015-manual.md)): a page with pictures for every script node and 88 chapters about features, opened with F1 for what is in hand. Tests fail when a node, a command, a picture or a link is missing. Some finished pages were looked at in a hidden browser. The texts were compared with the source of the editor, but nobody else has followed them step by step yet.
- **Trees, plants and rocks** (see [ADR 14](adr/0014-plants.md)): 32 kinds that the editor makes from the pictures of the game, with a picker in the Ground window. Unit tests read each model back. A map with one of each and a scattered forest was compiled with the real q3map2 and looked at in ET: Legacy 2.83.2: leaves, bark, light and see-through parts are right. That leaves let players through and trunks do not was checked by their shaders, not by walking. The frame rate of a very large forest was not measured.
- **Tunnels above the ground:** a mountain rises over the way when there is no hill. Unit tests walk through 48 tunnels now, 24 of them of this kind. One was looked at in the real game, outside and inside.
- **The next node, ideas and Repair all** in the script window: unit tests add every idea to a map and find no mistake in the script for either game. A test in the hidden window uses the next node with Tab and with the mouse. The scripts of the ideas were not run in the real game.
- **Things that engineers build:** two clicks in the hidden window made a bridge. In ET: Legacy 2.83.2, a player as an engineer held the pliers at the crates, the bridge appeared and the crates went away. A tank from the game files as the thing to build is in the compiled map with its light. Blowing it up was not tried with a player.
- **Models with light for moving things** (248 places in the shaders of the game) were black as a part of the map. The tank above was, and is now lit.
- **Repeat and Drop:** in unit tests and the hidden window.
- **Seen once, cause unknown:** the window test "Blocks are drawn, moved, resized, copied and deleted with the mouse" failed one time on 2026-12-24 in a release run with six tests at once, and its output was lost. It then passed in a full run of the window tests and 40 times in a row with eight at once. When it fails again, keep the output.
- **Compiled map in the view:** light, portals and what can be seen from a place, read from the map that q3map2 made. The pictures were looked at.
- **As in the game:** the compiled map with textures, light and sky, without markers. The loading picture and the command map come from it, and compile first when needed. Looked at with a room under a sky of the game and with a real map of the user with ground.
- **Groups** of any things: made, copied, renamed, taken apart and undone in unit tests.
- **Models that stop players** (see [ADR 12](adr/0012-finishing-a-map.md)): invisible shapes for all 84 props in the installed game files, at most 12 for each, in about 16 ms or less. The real q3map2 compiled a room with three chairs and a barrel. The test looks into the compiled map: the seat, back and barrel are solid, and the chair without the setting is not.
- **Sun and light of a sky:** a sky of the installed game got an evening sun, the real q3map2 compiled it, and the picture shows the new light.
- **Prefabs:** saving, placing, changing the file and updating the copies, in unit tests.
- **Release:** a pk3 with the needed files, with a list of missing ones, in a unit test with a made-up map, and also with the shader and pictures of painted ground.
- **Watching a script:** a unit test reads the lines that the game writes with `g_scriptDebug 1`.
- **Your first map, larger text, high contrast, safe colours, no animations:** looked at in the hidden window.
- **Windows installer:** `package_all` makes a setup of 32 MB, 22 of them pictures of the manual, and a zip. The setup was installed twice into a test folder with a space and an accent, the installed editor started, and removing it kept a file that was not ours. This was without the start menu, the desktop and the registry.
- **Around it:** inspector, outliner with layers and sets, hide and lock, history, problem list with safe fixes, autosave and recovery, changeable shortcuts with a NetRadiant choice.
- **Faces:** sides can be selected one by one or by sweeping, pushed, and textured. The arrows can be grabbed from any distance.
- **Scripts** (see [editor.md](editor.md) and [ADR 10](adr/0010-script-graph.md)): a node graph with search in plain words, settings with explanations and pickers, flow nodes, named numbers, functions, text view, test run with breakpoints and a time line, problems, separate undo, saving with the map, crash copies, and a bar when another program changed the file.
- **Help while scripting:** typed sentences become nodes, suggestions, filled-in names, repairs with one click, lines from a Tell node to its event, events in words, and an overview. Unit tests, and pictures of the hidden window that were looked at. Five more flow nodes run in the simulator as they should.
- **When a player spawns, and other nodes that need the map** (see [ADR 10](adr/0010-script-graph.md)): six events and fifteen flow nodes for turns, time, numbers, messages, sounds and effects. The compiler's copy of the map gets the entities they need. Unit tests run the scripts in the simulator and look at the entities. A hidden ET: Legacy 2.83.2 server ran a room with twelve of them: when bots spawned, the event ran, waited a second and sent the message. Explosion, smoke, shaking, danger zone, sounds, countdown, a player coming near and the repeated event started without script errors.
- **The list of script events and actions** has 17 events and 94 actions for the original game, and 18 and 86 for ET: Legacy. The names come from the source of both. A test fails when one has no description, no example that passes the checks, or cannot be compiled.
- **Lessons for scripts** (see [editor.md](editor.md#learn-it-step-by-step)): 204 guided lessons, at least one for each event, action and flow node, and a test fails when one is missing. In unit tests every lesson can be done, passes the checks and shows in the simulation what it promises. In the hidden window a test followed the marks of all of them with the mouse: where a node is added, it clicked the marked dot and the marked row, and the settings and wires were set by **Do it for me**. A hidden ET: Legacy 2.83.2 server ran the 194 lessons that this game can run on the practice map (`[reallessons]`): every action of the simulation was in the log of the game, without a script error. One at random was only checked up to the choice. The other ten have nodes of the original game only.
- **An easier script window:** the worst mistake above the nodes with its repair, times in seconds, words instead of numbers, orange settings that are still empty, a plus where something can follow, groups in the list, no node on top of another, and pages that open when needed. Pictures were looked at. With a copy of a map of the user, the new check found that the list of objectives came 260 seconds late, and one click repaired it.
- **Checks for scripts** (see [ADR 10](adr/0010-script-graph.md)): every action and event of both games was read in the source again, for what stops the game or does nothing. Unit tests cover the mistakes for both games. On battery, fueldump, goldrush, oasis, radar and railgun, with their real entities, the checks find no error. This work found three mistakes of ours: the fog node wrote a colour without brackets, which stops the game, the speaker nodes offered things that they cannot switch, and the ready-made vehicle did not start in the original game. NetRadiant-custom has no support for map scripts, so there was nothing to take over.
- **Real scripts:** 59 map scripts, from the installed game and the game sources, keep every byte when they are opened and saved, also through the graph.
- **Ready-made objectives:** match rules, wall, documents, bridge, command post, flag, vehicle. Unit tests check them for both games and both attackers.
- **Objectives in the real game:** a dedicated ET: Legacy 2.83.2 server without a window ran a compiled map with all seven for 40 seconds, without script errors. The script log shows the wall falling, the flag changing hands, the truck driving to both stops, the Allies winning, and the next round starting. A test script started these events, not players.
- **The tour:** with textures of the installed ET: Legacy 2.83.2, a test builds two rooms with a door between them, stairs, a spawn point and a light with the mouse. The pictures were looked at.
- **Bots** (see [editor.md](editor.md#bots) and [ADR 11](adr/0011-bots.md)): waypoints from the map, the Waypoints tool, goals, reactions to announcements, routes, checks, versions 8 and 9, a table for spreadsheets, undo, saving with the map and crash copies. Play installs a copy of Omni-bot outside of the game folder.
- **Real bot files:** all 1,101 waypoint files (945,239 points) of Omni-bot 0.92 are the same after writing them as version 8, version 9 and table. All 902 goal files keep every byte, and 1,134 scripts are not touched.
- **Bots in the real game:** eight bots of Omni-bot 0.92 played on a hidden ET: Legacy 2.83.2 server, on small maps with generated waypoints and suggested goals. They fought, carried the documents to the end, planted dynamite at the wall, and the other team defused it.
- **Fuzzing of bot files** with the address sanitizer, two and a half minutes, no crash.
- **Compile** with a q3map2 that `tools/q3map2` builds from the source of netradiant-custom: presets, own presets, skipped stages, live log, cancel, clickable problems, the leak line, and the copy to the home folder of the game.
- **Compiling only the entities** printed "Couldn't find image for shader" for every texture, although none was missing, because q3map2 looked for the pictures before it read the shader files. `tools/q3map2/CMakeLists.txt` repairs this in a copy of `bsp.cpp`. A test with the real q3map2 fails without the repair. On a copy of a map of the user the compiled file is the same as before, except for the date in it. Another q3map2 that somebody chooses still prints them.
- **Play in the real game:** Play and Play here compiled the ready room, started ET: Legacy, and the player joined the team. The game ran on an invisible desktop, with its own test home folder. A picture from inside the game shows the room with textures and light. Bots joined on oasis, with the same arguments that the editor uses.
- **Assets by folder**, and what each map of the game uses.
- **Pictures outside of the texture folder** (981 in the installed game) can go on walls. A room with one compiled with the real q3map2. It was not looked at in the game.
- **Arrows on spawn points** follow `angle`, `angles` and `target` as the game reads them. A unit test checks that.
- **Arena files** have their numbers without quotes, because the game drops a map from its list otherwise. Compiling and exporting also correct older files. Checked against the source of the game and by tests, not in the menu of the game.
- **spline-mcp --attach** works with a running editor: build, undo, compile, play, pictures of the map and the window, frame times. It is off until the user allows it.
- **Random mixes** of 60 building steps, eight times: all brushes stay valid, undo leads back to the exact start and redo to the exact end.
- **Assets, pictures of the map, map files:** as in milestones 1 and 2.
- **spline-mcp:** without a window, and in the open editor. `run_self_test` covers every tool. Five tools for scripts and four for bots work in both ways.
- **Fuzzing of compiled maps, portal files, arena files and game logs** with the address sanitizer, one minute, no crash.
- **Fuzzing of scripts and graph files** with the address sanitizer, four minutes in two runs, no crash.
- **Fuzzing** with the address sanitizer, two minutes each for compiler output, leak files, game logs, and assets including compiled maps, no crash. Maps, the entity list and sounds were fuzzed before and did not change.

- **Every node in the real game:** the hidden test `[everynode]` builds a map with 315 cases: each action that ET: Legacy has and each flow node, with every option and choice, each on a thing of its own that fits it. A hidden ET: Legacy 2.83.2 server with bots ran all of them without an error, and each came out of the same outputs as in our simulation, equally often. The only exceptions are One at random and By chance, where the numbers may differ, and the two that end the round, where the end was the last thing checked. The six events of the group Events ran too. Of the events that the game sends itself, spawn, trigger, pain, death, activate, buildstart, built, destroyed, dynamited, rebirth and exploded were in the log, and defused in an earlier run.
  - It found that `create` stops the game unless the map is just starting, that picture 14 of `wm_announce_icon` stops the released game, that `exploded` needs a bonus that only a script can set, and that a `trigger_objective_info` gets `destroyed` without a stage. The checks now say so.
- **Things that players could not see** in the real game: on an invisible desktop, pictures from ET: Legacy 2.83.2 showed that blocks with a sky texture are not drawn, that most of the practice map had no light, and that nothing marks a bridge before it is built. In a map of the user the ground had become the wall to blow up. New things now get a texture that can be seen, the practice map is lit, and crates stand where something can be built. Pictures from the game show the walls, the crates with their skin, and the wall in a repaired copy of that map. The repair itself has unit tests.
- **Colours in messages:** the table is the one in the source of both games. A picture from the game shows a message in red, white, pink, blue, sky blue and light orange, as the preview does.
- **Fog from a script** in the real game: a hidden ET: Legacy 2.83.2 server switched it on and off again without an error. How it looks was not seen.

## Not verified

- **New on 2026-12-25 and not tried with a player in the game:** the nine behaviours, the rubble after an explosion, seven of the nine ready-made scripts, the look of water, and heights from a picture of somebody else.
- **The lessons with players:** nobody walked, shot or built on the practice map in the game. In the test a script sent the events that players cause. No person has done a lesson yet, so whether they are easy is for a person to say. The mouse test did not type into settings or drag wires.
- **What nodes look and sound like:** a server has no screen and no speakers. Only wm_announce was looked at in the game. That a node ran says that the game accepted it, not that a player sees the right thing. The events decayed, failed and mg42 were never seen, because bots did not cause them. No node ran in the original game 2.60b.
- **Crashes of the hidden test server:** etlded 2.83.2 often crashes when a program reads its output, also with maps of the game. A debugger shows it in the text window that the server draws (`CON_Show` in `con_win32.c`), which is not there then. The tests start it again. The normal game does not have this window.
- **The checks for scripts** follow the source. Whether each mistake really stops a running game was not tried one by one, and there may be mistakes that nobody has thought of.
- **The new script nodes on the screen of a player:** the server log shows that they ran. Nobody has looked at the message in the middle, the smoke, the explosion or the shaking in the game, and the original game 2.60b was only read as source. The private text of When a player spawns is not in the log either. When something is used and When a number changes to ran only in tests.
- **Milestone 7 in the real game:** painted ground, a release pk3 and watching a script were never tried in a running game. Nobody has loaded a released map from a server.
- **Solid models in the game:** nobody has walked into a chair in the running game yet, nor shot at one. Only the compiled map was checked. A model that is attached to something that moves was not compiled.
- **Damage, repair, roadblocks and gold with players:** nobody was seen repairing a vehicle, building a roadblock, planting dynamite at it or carrying gold in a client. On the server a script stood in for the players. For the original game this ran only in the simulator and the checker.
- **The new flow nodes** ran only in our simulation, not in the game.
- **Changed skies and the new pictures** were not looked at in the running game. "As in the game" leaves out fog, flares and all but one layer of a shader.
- **Installer:** the start menu entry, the desktop link and the entry in the Windows list of apps were not tried, because that would have changed the user's account. The program is not signed, so Windows may warn about it. The Linux package was never built.
- **Accessibility:** no screen reader support, because Dear ImGui has none. Nobody who needs large text or other colours has tried it.
- **AI assistants** have no tools for ground, prefabs or releases yet.
- **Bots:** no bot was seen to blow the wall up completely, because the Axis bots defused the dynamite each time. Building, checkpoints, vehicles, routes, and reactions to announcements were not seen in the game. Waypoints for water, ladders and jumps were only tested in our own maps. Nobody has looked at how well bots play on a large map.
- **By hand:** no person has used the new tools yet. Whether they are easy is for a person to say.
- **Objectives with players:** bots planted dynamite and carried documents, but nobody built the bridge or the command post, or walked beside the truck. Messages, sounds and the command map were not seen.
- **In the game:** nobody walked through a map by hand. Whether Play here starts exactly at the camera was only checked in the copy of the map, not in the game. Doors, sounds and other entities were not tried in the game.
- **Large maps in q3map2:** only small rooms were compiled. The presets Normal and Final were not timed on a real map.
- **Attached mode on Linux**, and whether another user is really refused on Windows.
- **Pasting into NetRadiant** and its shortcuts were not tried in NetRadiant. The shortcuts come from its source.
- **A crash of the real program:** recovery is tested with a copy left behind by a made-up program, not by ending the editor by force.
- **Sound output, OGG with a real file, a real large ET map, Intel graphics:** as in milestone 2.
- **Linux:** nothing was built or run there, so the thread sanitizer was not used either. GCC 15 on Windows compiles the files without warnings.
- **Original game:** no 2.60b install was available.
- **`SPLINE_EDITOR=OFF`** and the Tracy profiling option were not tried.

## Benchmarks

On 2026-12-25 the laptop itself measured slower: the program of milestone 5, unchanged, opened map M in 85 ms instead of 66, and today's one in 88. The code for opening, saving and checking maps did not change, so this is not from the new tools. The tables below are from before.

Release build of milestone 7, plugged in, AMD Ryzen 9 8945HS, 32 GB, GeForce RTX 4070 Laptop (driver 610.62), Windows 11, milliseconds. This laptop is faster than the mid-range desktop that the targets are meant for.

With a window of 1920x1080, hidden, waiting for the graphics card after each picture (`SplineEditor --bench`). The table shows the last of three runs:

| Benchmark | Median | p99 | Samples | Target |
|---|---|---|---|---|
| Start until the first picture | 307 | 313 | 20 | 1500 |
| Open map L until it is on screen | 196 | 205 | 15 | 2000 |
| Fly through map L, textured | 0.9 | 2.9 | 1200 | 8 |
| The same with the lit preview | 0.9 | 1.5 | 600 | |
| The same as wireframe | 0.6 | 1.1 | 600 | |
| The same with four views | 1.1 | 1.7 | 600 | |
| Drag one brush, with the picture | 2.0 | 3.7 | 300 | 16 |
| Drag 1,000 brushes, with the picture | 8.6 | 12.7 | 200 | 16 |
| Draw a new room | 4.4 | 7.9 | 200 | 16 |
| Everything selected | 8.1 | 13.8 | 100 | 16 |
| Processor time in an idle second | 0 | 3.1 | 6 | 10 |
| Move over a script with 2,000 nodes | 0.5 | 0.9 | 400 | 8 |
| The same, so far away that all nodes show | 0.6 | 1.0 | 400 | 8 |
| Drag 20 nodes of it | 1.7 | 2.8 | 300 | 8 |
| Fly over map L with 10,000 waypoints | 0.7 | 3.8 | 600 | 8 |
| Move one of them | 3.8 | 6.1 | 200 | 16 |

**At the limit:** runs of earlier milestones once gave a p99 of 16.4 for dragging 1,000 brushes, over its target of 16, and up to 18.7 for the idle second, over its target of 10. That did not happen in the last three runs, where the idle second reached 9.4.

**Against milestone 5:** the versions ran in turns, and the medians are about the same (flying 0.92 before and 0.91 now, dragging 1,000 brushes 8.6 and 8.6). The first measurement of milestone 7 was a third slower in every picture. The view of the compiled map asked the disk each time. Now it only does so after a change.

**On battery** everything takes about twice as long. Dragging 1,000 brushes is then over its target of 16, with 18 in both versions and a p99 of 25.

Without a window (`spline_bench`):

| Benchmark | Median | p99 | Samples | Target |
|---|---|---|---|---|
| Open map M | 65 | 80 | 30 | |
| Open map L | 109 | 121 | 30 | 2000 |
| Save map L, with verification | 145 | 162 | 20 | |
| Check map L | 31 | 39 | 20 | |
| Drag 1,000 brushes, map L, without drawing | 2.0 | 2.8 | 100 | 16 |
| Undo or redo moving all world brushes, map L | 0.09 | 0.1 | 100 | 16 |
| Read the list of 50,000 assets | 37 | 49 | 15 | |
| Search 50,000 assets | 1.0 | 2.3 | 100 | 50 |
| Turn a graph with 2,000 nodes into a script | 1.9 | 2.2 | 200 | 50 |
| Find its problems | 1.9 | 2.9 | 100 | |
| Read script and graph file | 7.2 | 10.1 | 100 | |
| Test run of one minute | 0.1 | 0.2 | 50 | |
| Make waypoints for map M with a ground of 16,384 units | 583 | 611 | 5 | 10000 |
| Check 10,000 waypoints | 10 | 13 | 20 | |


## Known gaps

- ASE and OBJ models and `.sps` files are not read.
- The lit preview has no shadows, spotlights or sky light. Shaders show one layer. Fog is a tint.
- Painted ground is mixed in dots in the editor, and smoothly in the compiled map.
- A wall that an earlier version made has health 0, and bots leave it alone. Generating waypoints says so.
- Bots in the original game were never tried, because no install was there. The editor looks for Omni-bot in the same places.
- The server of ET: Legacy 2.83.2 sometimes crashes (signal 11) while it restarts a map a moment after starting. It did so in 2 of 11 starts with the stock map goldrush in the same setup, so the cause is not in our maps.
- The problem list finds holes only by compiling.
- In the original game the player chooses the team by hand.
- On Linux a saved file gets default permissions, not those of the old file.

## Next

All seven milestones of `PROMPT.md` are built. What is left is under "Not verified": first a map played by people in the real game, then Linux and 2.60b.
