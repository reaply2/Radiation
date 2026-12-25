# Sounds
group: Things in the map
text: Wind, machines, music and alarms.
also: Sound

![Sounds in Assets. A click plays one.](assets-sounds.png)

## Listen and choose

In **Assets** choose **Sounds**. A click plays one, another click stops it. The game wants WAV files with one channel and 22 or 44 kHz. All sounds of the game are like this.

## Put one into the map

1. Press **Sound**, choose one in Assets, and click in the map. Or drag it there.
2. Set it up in the Inspector:

| Setting | Meaning |
|---|---|
| `noise` | The file |
| LOOPED_ON | Plays all the time, from the beginning. For wind, water and machines |
| LOOPED_OFF | Plays all the time once it was started |
| GLOBAL | Everybody hears it, equally loud everywhere |
| `wait` and `random` | Plays every so many seconds, a bit more or less. For birds and far guns |
| `volume` | 255 is the normal value |

A sound without **LOOPED_ON** and without `wait` plays each time that something starts it, such as a button that targets it.

## Sounds from a script

Often this is easier: the node **Play a sound** plays one where the thing stands, **Sound for everybody** is heard in the whole map, and **Sound at a place** plays at any point. For music there are [nodes for music](node-mu_start).

## Good to know

- Quiet sounds that nobody notices make a map alive. Take them away, and it feels dead.
- A looped sound is heard over a certain distance. Two of the same kind should stand far apart.

