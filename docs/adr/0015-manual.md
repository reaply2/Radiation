# 15. The manual

Date: 2026-12-24. State: accepted.

## Problem

There are more than two hundred script nodes and some seventy features. A manual that is written by hand beside the program is soon wrong, and pictures of the window grow old even faster.

## Decisions

- **Plain HTML pages that come with the editor.** They need no network and no server. **Help > Manual** (F1) opens the page of the node, tool or window in hand in the browser of the user.
- **Long texts are in `docs/manual`**, one Markdown file for each feature and ten for the nodes. Everything that can be known comes from the catalogue and the lessons: settings, script text, which game has the node, what happens in the test run. So it cannot differ from the editor.
- **`src/script/manual.cpp` makes the pages**, with the small part of Markdown that the texts use. The target `spline_manual_pages` runs it in each build. No library was added.
- **A test fails when something is missing:** a node without a text or a picture, a dead link, a command that the list does not have, a tool whose F1 page does not exist.
- **Pictures are made by the real window**, hidden, in `tests/test_manual_pictures.cpp`. They show textures, models and sounds that the test makes itself, never those of the game. They are PNG files with 256 colours, which are about a fifth as large. They are in the repository, because making them needs a graphics card.

## Make the pictures again

After the look of the editor has changed, in Git Bash:

```sh
SPLINE_MANUAL="$(cygpath -m "$PWD")/docs/manual" ./build/windows-release/bin/spline_window_tests "[manual-pictures]"
```

This takes about four minutes and also writes the list of commands. One subject alone: `[manual-pictures][land]`, with `nodes`, `build`, `land`, `things`, `panels`, `windows`, `script`, `bots` or `effects`.

## What this costs

About 22 MB of pictures in the repository and in the installer. The repository grows by the pictures that change each time that they are made.
