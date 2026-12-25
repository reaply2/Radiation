# AI assistants
group: Settings and help
text: Lets an AI program look at your map and change it, while you watch.
also: spline-mcp, AI assistants may connect to this window, MCP

Programs such as Claude can work with your map through `spline-mcp`, a small program that comes with the editor. It speaks MCP, a common language for such tools.

It is switched off until you want it.

## Two ways

- **In the open editor:** the assistant sees your map, changes it in front of you, and takes pictures.
- **Without a window:** it works on files in one folder that you name.

## Switch it on

1. Tick **AI assistants may connect to this window** in **Edit > Preferences...**.
2. Put this into the settings of your assistant, with the right paths:

```
{
  "mcpServers": {
    "spline": {
      "command": "C:/path/to/spline-mcp.exe",
      "args": ["--attach", "--root", "C:/path/to/my-maps"]
    }
  }
}
```

3. For work without the window, write `--headless` in place of `--attach`.

## What it may do

- Only programs that you run on this computer can connect.
- It can only read and write in the folders that you name.
- Everything that it changes is a step in the [history](undo), so you can take it back.
- It can start the game only if you also tick **and may start the game**.

