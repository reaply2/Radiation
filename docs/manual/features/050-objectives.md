# Objectives
group: Objectives
text: Ready-made parts of a match, with everything that belongs to them and their script.
also: Objective..., Add objective...

![Choose what the match is about.](objective-window.png)

1. Press **Objective...** (F6).
2. Choose one. The text below says what happens.
3. Write the name that players will read, such as "Coastal Radar", and choose who attacks.
4. Press **Add**. It appears in the middle of your view.
5. Move it to where you want it.

You get the things in the map, their links, and the script. All of it is one step for undo.

| Objective | Counts for winning |
|---|---|
| [Rules of the match](objective-rules) | It decides who wins at the end of the time |
| [Blow up a wall](objective-dynamite) | Yes |
| [Steal documents](objective-documents) | Yes |
| [Build a bridge](objective-bridge) | No, it helps the attackers |
| [Command post](objective-post) | No, it helps whoever builds it |
| [Capture a flag](objective-flag) | No, it gives a place to start |
| [Escort a vehicle](objective-vehicle) | Yes |

The attackers win when everything that counts is done. If you add a wall and a vehicle, they need both. The script counts by itself.

## Use your own shapes

Select a wall, a door or a model of yours before you press **Objective...**. The window then asks whether to **Make a new block for it** or to **Use the shapes that are selected now**. Your own things then explode or drive away.

To let only a part of a wall break, use [Break...](breaking).

The ground cannot be used for this, because the whole ground would go away.

## A map with a story

Good maps have a chain: first the attackers build a bridge, then they capture the flag behind it, then they blow up the wall, and then they steal the documents. Each step opens the way to the next.

**[Plan the match](plan)** makes such a chain in one step. By hand it goes like this:

1. Add the objectives one after the other.
2. Build the map around them, so that the second is behind the first.
3. Leave the defenders a way back to each of them.

## Good to know

- Everything is ordinary: you can change each thing and each node afterwards.
- [Bots](bot-goals) need to know what to do there. Press **Goals** in the Bots window, and add the suggestions.
- Look at the script that was made. It is a good way to learn how things work.

