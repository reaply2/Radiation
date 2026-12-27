# Play your map
group: Start
text: Compiles the map and starts the game in it, with one button.
also: Play, Play here, Compile only

A map must be compiled before the game can load it. The compiler finds out what can be seen from where, and calculates the light. The **Play** button does all of that for you.

![The options in the Compile window.](compile-options.png)

## Three buttons

| Button | Key | What it does |
|---|---|---|
| **Play** | F9 | Saves the map, compiles what changed, and starts the game in it |
| **Play here** | Ctrl+F9 | The same, but you begin where the camera is. Good to test one corner without walking there. It works on a copy, so your map stays as it is |
| **Compile only** | Shift+F9 | Makes the map without starting the game. Then look at it in the editor with [Compiled light](compiled-light) |

Fly into a room before you use **Play here**. From outside you would fall out of the map.

## Options

Open **Options** in the **Compile** window.

- **Quality:** **Quick look** is for building. The light is rough but it takes only seconds. **Normal** is for a serious test. **Final** is for the version that you give away, and may take many minutes.
- **Copy and change:** makes your own preset from the current one. You then see the options of the three stages as text: **Shapes**, **Visibility** and **Light**. Those are the options of q3map2, so you only need this when you know them.
- **Start as:** the team and the class that you begin with. Only ET: Legacy can do this by itself.
- **Bots:** how many Omni-bot players come along. If your map has no waypoints yet, temporary ones are made.
- **Screen:** as in your game, a window of a size that you choose, or full screen. The game remembers this for later, so choose **As in my game** if you do not want that.
- **More options:** anything else for the command line of the game, such as `+set g_gravity 400`.
- **The exact commands:** shows what the editor runs. Copy it when you want to do it by hand.

## While it runs

The bar shows the stage. The text below is what the compiler says. **Stop** ends it at any time. You can go on building meanwhile, but what you change now is only in the next compile.

![After compiling: green text, and the whole log below it.](compiled.png)

A second Play is quicker. The editor remembers what it compiled and skips the stages that did not change. **Play > Compile everything again** starts from the beginning.

## When it does not work

- **Red lines in the Compile window** tell what is wrong. A click goes to the thing in the map.
- **"The map has a hole":** read [Holes in the map](leak).
- **The game starts but stops with an error:** look at [Problems](problems), then at the problems of the [Script window](script-problems). A script with an unknown word stops the game.
- **You see an old version of the map:** a pk3 file with the same map lies in your game folder and hides the new one. The editor warns about this and names the file.
- **Everything is black:** there is no light in the map. Place one, or give the map a sky that shines.
- **The ground needs a picture:** older maps, such as goldrush, paint their ground with a small picture like `goldrush.pcx`. Keep it in the same folder as the map. Without it the map still compiles, but the ground keeps the textures of its blocks, and a message names the missing file.
- **The compiler is missing:** the editor comes with one. If it says that it cannot find it, choose `q3map2.exe` in **File > Game folders... > Programs and more folders**.

