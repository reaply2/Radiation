# Game folders
group: Start
text: Tells the editor where your game is, so that it finds textures, models and sounds.
also: Set up your game, Game folders...

The editor has no textures or models of its own. It takes them from your game. Nothing there is changed, the files are only read.

![The window for game folders. The line in green says that the folder works.](setup.png)

## Step by step

1. When you start the editor for the first time, a window lists the games that it found on your computer. Later you find it under **File > Game folders...**.
2. Press **Use** or **Add** beside your game.
3. Is yours not in the list? Press **Choose another folder...** and pick the folder that has `etmain` in it. That is the folder of the game itself, not `etmain`.
4. Look at the line below **Game folder**. Green means that the folder works. It lists which of the three standard archives of the game it found: `pak0.pk3`, `pak1.pk3` and `pak2.pk3`. A yellow line names those that are missing.
5. Press **Use this game**.

After a few moments the **Assets** window fills with pictures.

## What the fields mean

| Field | Meaning |
|---|---|
| Name | How this entry is called in the list. Choose what you like |
| Game | The original game (2.60b) or ET: Legacy. The two know different script nodes and different numbers, and the editor checks your map for the one that you choose |
| Game folder | Where the game is installed. It has `etmain` in it |
| Home folder | Where the game keeps your own files, such as settings and downloaded maps. Your finished maps go there |
| Mod | If you play with a mod, its folder. Its files are then used too |
| Programs and more folders | Where the game, the map compiler and Omni-bot are, if the editor did not find them, and extra folders with textures |

You can have several games in the list and change between them with one click. This is useful to test a map in both.

## Which files it reads

All `pk3` files in `etmain` and in the folder of your mod, whatever their names are, in the game folder and in the home folder. When two of them have the same file, the one that the game would use counts: `pak2.pk3` before `pak1.pk3` before `pak0.pk3`, and a mod before all of them.

## When something does not work

- **"etmain has no pak0.pk3":** this folder belongs to an unfinished installation, or it is the home folder. Choose the other one.
- **pak1.pk3 or pak2.pk3 is missing:** they come with the patches of the game. You can still build, because nearly all textures, models and sounds are in `pak0.pk3`. Copy the missing ones from an install of version 2.60b.
- **Textures of another map are missing:** maps that you downloaded are in the home folder. Check that it is the right one.
- **You added files while the editor was open:** the editor notices this by itself. If not, press F5.
- **You have no game on this computer:** you can still build. Surfaces then have plain colours, and there are no models.

