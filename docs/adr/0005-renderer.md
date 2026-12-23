# 5. How the map is drawn

Date: 2026-12-23. Status: accepted.

## Decision

- **Own loader.** `src/render/gl.h` lists the OpenGL functions we use and loads them. A generator such as glad would add a build step for about 80 functions. The types come from the official `glcorearb.h`.
- **Neighbouring brushes are joined.** Up to 256 of them share one index range for each material. Selected and see-through objects stay apart, so a drag never rebuilds a joined piece.
- **Commands go through a mapped ring buffer** in three parts and one indirect call for each material.
- **Depth is reversed,** with a 32-bit float buffer and no far plane. Large maps then show no flicker in the distance.
- **Flat views show edges only.** Solid surfaces would hide a map that is closed by a sky.
- **Picking uses the processor,** with the same tree of boxes for each view. It needs no answer from the graphics card.

## Why joined pieces

The first version drew every brush side by its own command. Map L then needed 79,000 commands for each picture. Measured at 1920x1080 on an RTX 4070 Laptop, 99th percentile:

| | One by one | Joined |
|---|---|---|
| Fly through map L | 15.0 ms | 3.4 ms |
| Drag 1,000 brushes | 77.8 ms | 13.8 ms |

The second row also has other changes: moved brushes are written in place, and the scene skips unchanged brushes.

## Consequences

- A new function must be added to the list in `gl.h`.
- Selecting something rebuilds one piece, which takes well below a millisecond.
- When a texture turns out to be see-through after loading, all pieces are built again once.
