# Plan the match
group: Objectives
text: Several objectives in an order, where each one opens the next, with spawn points that move along and the whole script.
also: Plan the match..., Stages, Campaign, Order of objectives

![Three stages: build a bridge, blow up a gate, steal the plans.](plan.png)

Good maps tell a story: the attackers build a bridge, then they blow up the gate behind it, and then they steal the documents. **Plan the match** makes all of it at once.

1. Press **Plan the match...** (Shift+F6).
2. Choose who attacks.
3. For each stage, choose what it is about and write the name that players read. **Add a stage** adds one, **Earlier** changes the order.
4. Look at a place in the map and press **Put it where I look**, or leave it, and the stages stand on the way between both teams.
5. Press **Keep it**.
6. Drag each part to where it belongs, and build around it.

| Setting | Meaning |
|---|---|
| They spawn here next | When this stage is done, the attackers get new spawn points beside it |
| One after the other | A stage is locked until the one before it is done. Without this, all are open from the start |
| Spawn points for both teams | Puts them at the beginning and at the end of the way |
| It begins where I look, It ends where I look | Where the teams start |

## The stages

| Stage | What the attackers do |
|---|---|
| Blow up | Plant dynamite at a wall |
| Build | Build a bridge with pliers |
| Capture a flag | Touch a flag, and spawn there |
| Steal documents | Take them, and carry them to a place |
| Escort a vehicle | Repair it and stay near it while it drives |

## The script

![The script that comes with it. Each event tells which stage it belongs to.](plan-script.png)

It holds the rules of the match, the messages, what counts for winning, and what opens the next stage. You can change every node. The event `stage1_done` of **game_manager** is the place for something of your own that should happen after the first stage.

## Good to know

- The bridge stands on level ground at first. Make a ditch or a river below it with [Shapes for the ground](ground-shapes).
- On an empty map, make [a whole landscape](landscape) first.
- Bots need goals and waypoints. See [Goals for bots](bot-goals).
