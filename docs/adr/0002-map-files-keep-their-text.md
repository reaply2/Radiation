# 2. Map files keep their original text

Date: 2026-12-23. Status: accepted.

## Situation

People keep maps for years, share them, and put them under version control. Rewriting the whole file on each save changes every line, loses comments, and can lose blocks that this editor does not know.

## Decision

Every object keeps a view of the text it was read from, including the space and comments before it. Saving copies that text for everything that was not edited. An edited brush or key is written anew. Blocks we do not understand are kept as text and cannot be edited.

Numbers are written with the fewest digits that give the same `double` again, and never with an exponent.

Before a save replaces anything, the new text is read back and compared with the document. If they differ, nothing is saved.

## Consequences

- An unedited map is written back byte for byte, and one edit changes one block. Tests and the fuzzer check both.
- The original text stays in memory while the document is open. For map L that is a few megabytes.
- Comments inside an edited block are kept, but not the spacing between its numbers.
- `// brush 12` numbers are only renewed when objects were added or removed.
