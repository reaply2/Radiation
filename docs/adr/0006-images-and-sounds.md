# 6. Pictures and sounds are read with stb and miniaudio

Date: 2026-12-23. Status: accepted.

## Decision

- JPG and PNG go through `stb_image`. TGA has its own small reader, because the game accepts only some kinds of TGA and we want the same rules.
- WAV and OGG go through miniaudio, with `stb_vorbis` for OGG.
- MD3 and MDC models have our own readers.
- Every size is checked before memory is taken, and a picture may have at most 8192 pixels on a side.

## Consequences

- `stb_image` does not promise to be safe against hostile files. Our limits come first, and the fuzzer `fuzz_asset` runs over all of it with the address sanitizer.
- Thumbnails of models are drawn on the processor. They need no window, so tests and the MCP server can use them.
