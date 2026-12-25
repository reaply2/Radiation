# Steal documents
group: Objectives
text: The attackers carry something from one place to another.

![The documents on the left, and the place where they must be brought.](objective-documents.png)

![Its script.](objective-documents-script.png)

## What players do

Somebody of the attackers takes the documents by touching them. Everybody reads it. The carrier runs to the goal. If the carrier dies, the documents lie on the ground: attackers can take them again, and a defender who touches them brings them back.

## What you get

| Thing | Its job |
|---|---|
| `team_CTF_redflag` or `team_CTF_blueflag` | The documents. The colour is that of the team that owns them, which is the defenders |
| `trigger_flagonly_multiple` | The place where they must be brought. It is only for somebody who carries them |
| The script | Messages, the list of objectives, and the count for winning |

## Change it

- Put the documents deep in the base of the defenders, on a table for example.
- Put the goal far away, near the start of the attackers, or at a radio that sends them.
- The distance between the two is the most important number of your map. A minute of walking is good.

## Good to know

- Give the carrier more than one way out.
- The carrier runs as fast as everybody else. A long corridor without cover is unfair.

