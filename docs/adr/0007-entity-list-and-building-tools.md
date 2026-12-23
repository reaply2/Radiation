# 7. The entity list comes from the game source, and tools share one library

Date: 2026-12-23. Status: accepted.

## Decision

- `data/catalogue/entities.json` is made by `tools/make_catalogue.cpp` from the `QUAKED` comments in the source of both games. Each class names the games that have it. Nobody edits the file by hand.
- Rooms, openings, cutting and joining are functions in `src/map/building.h`. The mouse tools, the menus and the MCP server call the same ones.
- A drag is one open `MapEdit`. Each movement takes the last try back and makes a new one, so that a drag is one undo step, or none after Escape.
- Rooms and stairs are made as a `func_group`. One click selects all of it, and the compiler treats it as part of the world.
- New walls get `common/caulk` on all sides that nobody sees.
- Unsaved work is copied to the data folder of the editor, never beside the map. The name of the copy is the number of the running program, so two editors do not take each other's copy.
- The spatial tree keeps up to 256 new objects beside it instead of being built again, because drawing a room makes new objects for every picture.

## Consequences

- Settings that the source does not describe in a comment are missing from the list. The inspector still shows and edits every key of a map.
- When the games change, the list has to be made again.
