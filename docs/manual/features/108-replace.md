# Find and replace
group: Windows
text: Finds a texture, a name or any other value in the whole map, and puts another one there.
also: Find and replace..., Search, Replace texture

![Every surface with a texture like this, and the new one for it.](replace.png)

1. Press Ctrl+F in the map.
2. Write what to find. A part of the name is enough. **Find the texture of the selection** takes that of the selected block.
3. Write what should be there instead, or press **Put the texture from Assets there**.
4. The window counts what it has found. **Select them** shows you all of them.
5. Press **Replace all**. One undo takes it back.

| Setting | Meaning |
|---|---|
| Textures | Looks at all surfaces of blocks, curves and the ground |
| Values of things | Looks at what the Inspector shows, such as models and sounds |
| The whole name | Otherwise a part of it is enough: "grass" finds every kind of grass |
| Only in the selection | Leaves everything else as it is |
| Only this key | For values: only in this setting, such as `model` |

## Good to know

- When only a part was found, only this part is replaced. "stucco03" and "stucco02" make one texture out of the other one.
- To rename a thing that a script uses, take [Rename everywhere](names). It changes the script too.
- In the Script window, Ctrl+F searches [the script](names).
