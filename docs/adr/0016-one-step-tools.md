# 16. Tools that do a lot in one step

Date: 2026-12-25. State: accepted.

## Problem

NetRadiant Custom has many commands, but a wall that breaks, a valley or a match with three stages still takes hours of links, keys and script lines there. The comparison of both editors is in the document of the project. The user asked for these things to be made by the editor.

## Decisions

- **One window for each job, with the result in the map while the settings change** (`src/ui/maker.cpp`). The preview uses `Editor::live`, so it is not in the history before **Keep it**, and then it is one step.
- **The work is done in the libraries without a window**: `map/breakable`, `map/landform`, `map/everyday`, `script/mission`, `script/names`. So tests need no display, and the MCP server can call them.
- **A change in the map and in the script is one undo step** through `Editor::edit_both`.
- **The result is ordinary.** Landscapes are the same pieces of ground as before, breakables are `func_explosive`, plans are the ready-made objectives with a script. Nothing new is stored in the map, and other editors can open it.
- **What the game does decides.** Each stage of a plan is locked with `setstate`, half a second after the start, because areas look for their target in their first moments (`Think_SetupObjectiveInfo` in `g_trigger.c`). Spawn points of later stages have their `spawnflags` at 0, and `alertentity` turns them on.
- **Rename everywhere refuses more than it must.** A name that is in use, a name that the game itself looks for, and characters that the parser of the game splits are not possible.
- **Ready-made scripts are code, not files.** They are few, and each is checked for both games by a test.

## What this costs

A landscape of 8192 units takes about 45 ms to make on the laptop of the user. The sliders of a slower one follow only when the mouse lets go.

## Later

Compiling only a part of a map, moving the picture on a wall with handles, flights of a camera, and saving as `.obj`.
