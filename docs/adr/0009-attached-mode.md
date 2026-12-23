# 9. The MCP server runs inside the open editor

Date: 2026-12-23. Status: accepted.

## Decision

- `spline-mcp --attach` only passes lines on. The server and its tools run in the editor, with the same code as without a window. So there is one copy of the map and one undo history.
- The connection is a named pipe on Windows and a socket file on Linux. Only programs of the same user can open it, never another computer. The client also checks that the other side belongs to the same user.
- It is off until the user turns it on in the preferences. Starting the game has a second switch.
- Each client has a thread. Changes to the map run on the main thread. Tools that only read get a copy of the map, which is cheap because it shares all brushes.
- `spline-mcp` tells the editor which project folders its user gave it. Tools can save the open map where it already is, and everything else only in those folders.
- Tools cannot use the clipboard, close the user's map, or open another map while there are unsaved changes.

## Consequences

- Only one editor for each user can wait for connections. A second one says so in its preferences.
- A client keeps the game profiles that were set when it connected.
