# spline-mcp

`spline-mcp` is an MCP server. It lets an AI agent open and edit maps, check files, run the self-test and measure speed. It speaks MCP over standard input and output, revision 2026-07-28, and also answers clients that use `initialize` (2025-11-25 and 2025-06-18).

Only headless mode exists so far. Attaching to a running editor comes with milestone 4.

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

| Option | Meaning |
|---|---|
| `--root <folder>` | Tools may read and save here. Can be repeated. Relative paths start at the first one |
| `--assets <folder>` | Tools may only read here. Can be repeated |
| `--config <file>` | Game profiles, needed for `validate_assets` |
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

`game` is `etlegacy` or `et260b`. The two search their files in a different order. The last three are not used yet. The editor writes the same file, see [editor.md](editor.md).

## How to use it

1. `open_map` or `create_map` returns a `document_id`. It stays valid until `close_map` or until the server stops.
2. `query_map` shows entities, brushes, problems and history. Objects have a number that stays the same while the document is open.
3. `apply_edits` changes the map in memory. A call is one undo step, and if one edit fails, none are made. Give a new object a name with `"as": "tank"` and use it as `"$tank"` in later edits of the same call.
   Besides single brushes it can build: `add_shape` makes rooms, blocks, ramps, stairs, round shapes and curves. `carve` cuts an opening, `split`, `hollow` and `join` change brushes, `duplicate`, `turn`, `mirror` and `resize` do what they say, `make_entity` turns brushes into a door or a trigger, and `connect` links two entities.
4. `save_map` writes the file. It reads the new text back first, keeps five backups in `.spline-backup`, and refuses to replace a file that another program changed unless `overwrite` is set.

`validate_assets`, `run_self_test` and `run_benchmark` return a `job_id`. Ask `get_job` for the result, and stop one with `cancel_job`.

To check a change for speed, call `run_benchmark` with `save_as` before and after it, then `compare_benchmarks` with the two files. Use a release build.

## Safety

- The server only touches the folders you name, also when a path contains `..` or a link.
- It never writes inside the game folder of a profile, unless you chose a folder inside it as `--root`, such as `etmain/maps`.
- It saves only `.map` files, and `.json` files for benchmark results. A benchmark result never replaces a file.
- There is no tool that runs commands or starts the game.
