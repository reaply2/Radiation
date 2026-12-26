# 18. Imported assets

Date: 2026-12-26. State: accepted.

## Problem

The user wants to drag textures, shaders, models and sounds into the editor. The game install is read-only except for the map output folder, and the games are strict about formats, sizes and names.

## Decisions

- **One folder for all maps**: `imported` in the data folder, laid out like a game folder. `Vfs` has it as its last source, so nothing in it can hide a file of the game. The compiler gets it with `-fs_pakpath`, and a release collects from it like from any folder.
- **Names of their own**: `textures/imported/`, `models/imported/<model>/`, `sound/imported/` and `scripts/imported_*.shader`, at most 63 characters (`MAX_QPATH`). Only pictures that a shader file names keep the name in it.
- **Everything is converted at import**, not later: pictures to TGA with sizes of 2^n (`Upload32` in `tr_image.c` stretches others), sounds to WAV with one channel, 16 bits and 22050 Hz (`S_LoadSound` in `snd_mem.c` refuses stereo), OBJ to MD3 with at most 4,000 vertices in a surface (`SHADER_MAX_VERTEXES`).
- **The game gets one archive**, `spline_imported.pk3` in the etmain folder for maps. It is written again only when something changed, and goes away with the last asset. Loose files would stay behind when an asset is removed. The editor does not read this archive.
- **Removing moves files** to the folder `removed`. The list `imported.txt` says which files belong together and where they came from. The same file again replaces its asset, another one with that name gets a number.
- **MP3 and FLAC** are read with the decoders in miniaudio, which was there already.

## What this costs

The archive holds everything that was imported, not only what the map uses, because scripts can name files in many ways. `spline-mcp --headless` does not know the data folder of the editor, so it misses these assets.
