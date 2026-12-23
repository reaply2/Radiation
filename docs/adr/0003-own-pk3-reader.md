# 3. Our own pk3 reader on libdeflate

Date: 2026-12-23. Status: accepted.

## Situation

A pk3 is a zip file, and maps from the internet are hostile input. The brief names no zip library.

## Decision

We read the zip directory ourselves, about 200 lines, and use libdeflate to unpack. Game archives use stored and deflated entries, so there is little to cover. Reading it ourselves lets us copy the behaviour of the game, such as which of two entries with the same name wins, and put a limit on every size before memory is used.

## Consequences

- One small dependency, which is also fast.
- `fuzz_pk3` and a repeatable test check damaged archives.
- Zip64, encryption and other compression methods give a clear message, not support. We have not checked what ET: Legacy does with such files.
