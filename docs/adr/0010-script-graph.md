# 10. A script graph that is written as plain script

Date: 2026-12-23. Status: accepted.

## Decision

- The `.script` file is the truth, because the game reads it and other people edit it. The graph is made from it, so every script opens as nodes, also one that this editor never saw.
- What a script cannot hold is in a second file, `<map>.script.graph`: places, names of numbers, flow nodes, functions and groups. It also holds the script text that was written with it. When the script on disk differs from that text, somebody else edited it, and the changed events are merged into the graph.
- A script is split into words exactly as the game does it, and each event keeps its original text. An event that nobody changed is written back byte for byte, with its comments. Unknown actions stay as they are.
- Each event is a chain of nodes from top to bottom, because the game has no other order. Flow nodes, numbers and functions exist only in the graph. They become plain actions, numbers in `accum` and `globalaccum`, and extra `trigger` events whose names begin with `_sp_`.
- A pause inside such an extra event can cut short another one of the same thing, as in every script. The checks say where.
- The list of events and actions comes from the source of both games. `tools/read_script_source.cpp` reads the names and words, and a test fails when our descriptions do not fit them.
- The simulator follows `G_Script_ScriptChange` and `G_Script_ScriptRun`, and nothing else of the game. It is always called a simulation.
- Ready-made objectives add plain entities and plain events. Nothing marks them afterwards, so they can be changed like everything else.
- **Some flow nodes stand for others** (2026-12-24): If several, Choose by number and Wait until become If nodes just before the script is written, so there is only one way to compare. When all have happened keeps a bit for each input in one number. It is a shared number when events of different things lead to the node.
- **Sentences are read by fixed rules,** without a language model or the network. Only names of the map, numbers, times and the words of the catalogue count. What often comes next is our own short list, and what the open script did before.
- **A fix is data in the problem,** made by the check that found it, and one function applies it to the graph as one undo step.

- **Which nodes are in a group is written in the nodes** (2026-12-25), and not taken from where they lie, because a collapsed group is smaller than what it holds. The file got three keys that may be missing: `group` and `color` and `closed` of a node, and `groups` at the top. A file without `groups` is from an older version, and there a box holds what lies in it. An older editor can still open the new file, shows groups as open boxes, and forgets the rest when it saves. The box always fits around its nodes. `fit_groups` does that after every edit, and takes out rings and groups that do not exist. The compiler never looks at groups.

- **Some nodes add entities to the map** (2026-12-24). The game tells a script nothing when a player spawns: `playerstart` is only sent to players with a script name, and in a match no player has one (`ClientSpawn` and `ClientConnect` in `g_client.c`). What works in both games is entities. So `compile_graph` lists what a node needs, and `add_map_helpers` puts it into the copy of the map that goes to q3map2. The map of the user does not change.
  - Spawn points use their target when somebody spawns (`G_UseTargets` in `ClientSpawn`). That starts a `target_script_trigger`, which has a script of its own.
  - Every such event has its own script, so it does not cut short other events. The same is true for At the same time and Now and later.
  - Adding or comparing two numbers goes through twelve bits, because a script can only add what is written in it. That is why they reach from 0 to 4095.
  - A `script_multiplayer` is added when the script has a block `game_manager` and the map has none.
- **Lessons are data that a test can do** (2026-12-24). `lessons.json` lists the nodes that a lesson builds, why, what happens in the test at the end, and what must come out. `look_at` compares that with the graph and says what is missing, so somebody can work in any order and undo steps. A test does every lesson, runs the checks on the result and compares the simulation. Another one fails when an event, an action or a flow node has no lesson. The practice map is made by code from plain entities, so nothing of the game is bundled.
- **The practice map does not count as unsaved** while only its script changed, so nobody is asked about it. As soon as the map itself is changed, it is a map like all others.
- **The checks know the map** (2026-12-24). The lists in `script.json` say which things are gone after the start, which cannot be used, which need a player, and which event reaches which thing. They come from the code of both games. A test runs the checks on six maps of the installed game with their real entities, and no error may appear there. An error means that the game stops or that the action can never work, a warning that something does nothing.

- **Text and nodes are one script** (2026-12-25), and the graph stays the only thing that is saved and undone. The text window holds what the graph compiles to. After a pause in typing, `sync_text` finds the actions that differ and changes only their nodes, in a job. Its result is compiled and compared with the text word by word before it counts. If it does not say the same, the whole event is read anew, and if that does not either, the text waits. So a wrong guess can cost the place of a node, and never a line of the script.
  - Three things cannot go into the graph: text that the game could not read to its end, a change in lines that a node such as If writes, and a change at a place that the nodes changed meanwhile. Each is shown with a choice. Nothing is thrown away, and a copy for after a crash holds the unfinished text too.
  - The text has small undo steps of its own. Going back over a pause also undoes the step of the graph, so that places and groups come back with it.
  - The colours and suggestions read words with a reader of their own that goes on after mistakes. A test compares it with the parser on 3,000 damaged scripts.
  - The widget is our own on Dear ImGui. Its text field cannot colour words, and the known editors for it would have been a new dependency without the parts that matter here.

## Consequences

- A map that is compiled outside of this editor does not get these entities, so events such as "When a player spawns" stay silent there.

- Without the graph file nothing is lost for the game, but flow nodes come back as the plain actions they were turned into.
- Loops need a pause of at least 50 ms, because the game stops when an event triggers itself without end.
- The graph and the map have separate undo steps. An objective is one step in both, and undo takes back both sides as long as it is the last step of each.
