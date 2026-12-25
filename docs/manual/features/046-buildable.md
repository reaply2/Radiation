# Things that engineers build
group: Things in the map
text: Makes a bridge, a ladder or a tank that engineers build with their pliers.
also: Buildable, Construction, Let engineers build it...

In the game, an engineer stands at a pile of crates, uses the pliers, and a bridge appears. Making this by hand needs four things with the right links and a script. **Buildable** makes all of it with two clicks.

## Two clicks

![First click: the thing that they build.](site-1.png)

1. Build the finished bridge, ladder, barrier or whatever it is, or place a model.
2. Press **Buildable** (K).
3. Click the thing. If it has several parts, Ctrl+click them, then press **That is all of it**. What was selected before is used as it is.

![Second click: the place of the crates.](site-2.png)

4. Click where the crates should stand. Engineers must be able to walk there, also before it is built.

![Finished: the bridge, the crates, and the green area where engineers work.](site-3.png)

## Settings above the map

| Setting | Meaning |
|---|---|
| Name for players | They read "Allies built the Bridge!" |
| Built by | The team |
| Can be blown up | The other team can destroy it with dynamite or a satchel. Then it can be built again |
| Seconds | How long one engineer needs. Two are twice as fast |
| On the list of objectives | Shows it among the objectives of the match |

## Change it later

Select any part. The Inspector shows **Engineers build this** with:

- **Build something else instead:** click another thing, and it takes over.
- **Put the crates elsewhere:** click the new place. The area comes along.
- **Fit the area:** puts the green area around the crates again, after you moved things by hand.

## What happens in the game

At the start only the crates are there. The thing itself is invisible and nobody bumps into it. While an engineer works, a bar fills. When it is done, the thing appears, the crates go away, and the script says so. After it is destroyed, the crates come back.

## Good to know

- To let something else happen when it is built, open the script: the event is **When it is built**, for its name. Add nodes below it.
- "I built a bridge and do not see it in the game" is normal: engineers have to build it first.
- For more, look at the nodes in the group Building, such as **Set the build time** or **Build it now**.

