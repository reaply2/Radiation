# Import assets
group: Windows
text: Bring your own textures, shaders, models and sounds into the editor and into the game.
also: Imported Assets, Own textures, Custom textures, Drag and drop, OBJ, PNG, MP3, Add models

![Drag files into the window, or press the button.](import-empty.png)

1. Open the **Assets** window and press **Imported Assets**.
2. Drag files or a whole folder from your computer into the editor. Or press **Import...** and choose them.
3. They appear here, sorted into textures, shaders, models and sounds. Use them like everything else in [Assets](assets).

![A folder with two pictures, a model and a sound.](import-assets.png)

## What you can import

| Kind | Files | What the editor does |
|---|---|---|
| Textures | TGA, JPG, PNG | Makes TGA files with sizes that the game likes, such as 256 or 512, at most 2048. JPG files stay as they are |
| Shaders | .shader | Keeps the file, and brings the pictures that it names |
| Models | MD3, MDC, OBJ | Makes MD3 files of OBJ files, and brings the pictures of the model |
| Sounds | WAV, OGG, MP3, FLAC | Makes WAV files with one channel and 22050 Hz, which both games play. At most 15 minutes |

- **Pictures with holes**, such as a fence or leaves, get a shader, so one can see through the holes in the game too. Pictures that are half see-through become glass.
- **Models and shaders need their pictures.** Drop them together, or leave the pictures beside the model or in the folders that it names. What was not found is grey, and the **Messages** window says its name.
- **OBJ** files come from Blender and every other 3D program. Export them with materials, and with Y up, which is the usual setting. Very small ones are taken for metres. Change the size later with the key `modelscale`.

## In the game

**Play** puts all of them into one file, `spline_imported.pk3`, in the etmain folder where your maps go. A [release](release) of a map contains only the ones that this map uses, so other players get them.

## Change or remove something

- Changed the file on your computer? Import it again from the same place. It takes the place of the older one, in all maps. A file with the same name from another folder gets a number and replaces nothing.
- To take something out, click it and press **Remove from Imported Assets** on the right. Its files go to the folder `removed` in the data folder of the editor. Nothing is deleted.

## Good to know

- Your own files are only read. The editor works with copies.
- All your maps can use what you imported. It is not stored in the map.
- A pk3 file is not for here. Copy it into the etmain folder of your game.
- Only use files that you made or that you are allowed to share.
