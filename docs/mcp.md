# spline-mcp

`spline-mcp` is an MCP server. It lets an AI agent open and edit maps, write and test their scripts, check files, run the self-test and measure speed. It speaks MCP over standard input and output, revision 2026-07-28, and also answers clients that use `initialize` (2025-11-25 and 2025-06-18).

It works in two ways:

- `--headless` works on files, without a window.
- `--attach` works in the editor that you have open. The agent sees your map, changes it in front of you and takes pictures. You can undo everything it does. First turn on **Edit > Preferences > AI assistants may connect to this window**.

## Set it up

Replace the two paths and paste this into the configuration of your MCP client:

```json
{
  "mcpServers": {
    "spline": {
      "command": "C:/path/to/SplineEditor/build/windows-release/bin/spline-mcp.exe",
      "args": ["--headless", "--root", "C:/path/to/my-map-project"]
    }
  }
}
```

To work in the open editor, use these arguments instead. `--root` is only needed for other files, such as pictures:

```json
"args": ["--attach", "--root", "C:/path/to/my-map-project"]
```

| Option | Meaning |
|---|---|
| `--root <folder>` | Tools may read and save here. Can be repeated. Relative paths start at the first one |
| `--assets <folder>` | Tools may only read here. Can be repeated |
| `--config <file>` | Game profiles, needed for `validate_assets`, `compile_map` and `launch_game`. An attached editor uses its own |
| `--allow-launch` | Allows `launch_game`. With `--attach`, the preferences of the editor decide |
| `--verbose` | More log messages. The log always goes to stderr |

A profile file:

```json
{
  "profiles": [
    {
      "name": "ET: Legacy",
      "game": "etlegacy",
      "base_path": "C:/Program Files (x86)/ETLegacy32",
      "home_path": "",
      "mod": "legacy",
      "extra_folders": [],
      "executable": "",
      "compiler": "",
      "omnibot_path": ""
    }
  ]
}
```

`game` is `etlegacy` or `et260b`. The two search their files in a different order. `compiler` is q3map2. When it is empty, the one beside the program is used. `omnibot_path` is optional. The editor writes the same file, see [editor.md](editor.md).

## How to use it

1. `open_map` or `create_map` returns a `document_id`. It stays valid until `close_map` or until the server stops.
2. `query_map` shows entities, brushes, problems and history. Objects have a number that stays the same while the document is open.
3. `apply_edits` changes the map in memory. A call is one undo step, and if one edit fails, none are made. Give a new object a name with `"as": "tank"` and use it as `"$tank"` in later edits of the same call.
   Besides single brushes it can build: `add_shape` makes rooms, blocks, ramps, stairs, spiral stairs, round shapes and curves. `carve` cuts an opening, `split`, `hollow` and `join` change brushes, `duplicate`, `turn`, `mirror` and `resize` do what they say, `make_entity` turns brushes into a door or a trigger, and `connect` links two entities.
4. `save_map` writes the file. It reads the new text back first, keeps five backups in `.spline-backup`, and refuses to replace a file that another program changed unless `overwrite` is set.

## Compile and play

`compile_map` runs q3map2 and copies the finished map to the home folder of the profile. The result says whether the map has a hole, and lists problems with the `object_id` they are about. `launch_game` starts the game in that map. The job runs as long as the game does, and `cancel_job` stops the game. `make_playable` adds a spawn point and a spawn area to the compiled copy if the map has none.

## Scripts

- `list_script_nodes` finds events and actions in plain words, with their settings and an example.
- `import_script` turns a script into nodes and wires. `compile_graph` turns them back into the text that the game reads. It can save it with `save_as`, together with a graph file for the editor. It does not save a script that would stop the map from loading, unless `even_with_errors` is set.
- `validate_script` lists mistakes. With a `document_id` it also compares all names with that map.
- `simulate_event` test runs a script, and sends it events such as a trigger or the death of an object. It leaves out players and physics.

Each of them takes the script as `text`, as `path`, as `graph`, or from the map with `document_id`. In a graph, a wire is `[from id, out pin, to id, in pin]`. Nodes without a place are arranged.

## Bots

`load_waypoints` reads waypoints, goals and reactions. `generate_waypoints` starts a job that makes waypoints, and with `suggest_goals` also goals. `validate_waypoints` lists problems, and `find_route` gives the way for a team. Each takes a `document_id`, or the `path` of a `.map` whose bot files lie beside it. Reading also takes a single `.way` or `.way.csv`.

In the open editor (`document_id` "editor") generating is one undo step, and `undo` with `bots` takes it back. For another map it writes the files beside the map and keeps backups.

## In the open editor

- The map in the window has the `document_id` `"editor"`. All map tools work with it. Each `apply_edits` is one step in the user's history.
- Its script belongs to the same `document_id`. `compile_graph` with `in_editor` replaces it as one undo step, and `undo` with `script` takes that back. `save_map` saves both.
- `get_status` also tells the selection, the camera and the chosen game.
- `take_screenshot` returns a picture of the 3D view or the window. With `from`, `yaw` and `pitch` it looks from anywhere, without moving the user's camera. With `save_as` it saves a new `.png` file.
- `compare_screenshot` tells how much two pictures differ, and can draw the difference.
- `list_editor_actions` and `invoke_editor_action` use the commands of the menus.
- `capture_frame_stats` measures how long the current view takes to draw.
- `open_map` with `in_editor` opens a file in the window, unless the map there has unsaved changes.

## Jobs

`validate_assets`, `compile_map`, `launch_game`, `run_self_test` and `run_benchmark` return a `job_id`. Ask `get_job` for the result, and stop one with `cancel_job`.

To check a change for speed, call `run_benchmark` with `save_as` before and after it, then `compare_benchmarks` with the two files. Use a release build.

## Safety

- The server only touches the folders you name, also when a path contains `..` or a link.
- It never writes inside the game folder of a profile, unless you chose a folder inside it as `--root`, such as `etmain/maps`.
- It saves only `.map` files, `.script` files with their `.script.graph`, `.json` files for benchmark results and `.png` pictures. Results and pictures never replace a file. `compile_map` also writes to the home folder of the chosen profile.
- There is no tool that runs commands. `launch_game` starts only the program in a game profile, takes no free text for its command line, and is off until you allow it.
- Only programs of your own user can attach. Attached tools cannot use the clipboard or close your map.
