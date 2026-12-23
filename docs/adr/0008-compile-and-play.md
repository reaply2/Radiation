# 8. How maps are compiled and played

Date: 2026-12-23. Status: accepted.

## Decision

- q3map2 runs as a separate program. The editor reads what it prints. It does not use `-connect`, which sends XML over a network port, because every q3map2 prints and no port has to be open.
- `tools/q3map2` builds q3map2 from a copy of the netradiant-custom source. Small files in `shim/` replace glib, libxml2, libpng and libjpeg, so that nothing has to be downloaded. It also gets a UTF-8 manifest for paths with other letters, and prints without delay.
- Compiling happens in a work folder of the editor. Only a finished map is copied to the home folder of the game. A map that fails to compile never replaces one that works.
- A stage is skipped when nothing changed that it depends on. `-onlyents` is used only when all entities stay in the open part of the map.
- A map with a hole still gets light and can be played. The visibility stage is left out, because it needs a closed map.
- "Play here" compiles a changed copy under the name `<map>_here`. Things that the game cannot do without, such as a spawn area, are added only to the copy that is compiled, with a message.
- The screen settings of the game stay as they are, because the game saves whatever it gets on the command line.
- Joining a team works through `autoexec_devmap_<map>.cfg`, which only ET: Legacy reads. A file that the player wrote is never replaced.

## Consequences

- Another version of q3map2 may word its messages differently. Then the log still shows them, but they cannot be clicked.
- In the original game the player has to choose the team.
