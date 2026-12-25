# Escort a vehicle
group: Objectives
text: A truck or a tank that drives while an attacker is near.
also: Truck, Tank, Escort

![The truck, and the way that it drives.](objective-vehicle.png)

## Make one

![Each click is a point of the way. The boxes show how the truck stands at the start and at the end.](vehicle-draw.png)

1. Press **Truck** on the left.
2. Click where it starts.
3. Click along the way that it drives. Corners become round by themselves, and the way follows the ground.
4. Press Enter, or **Make the vehicle**.

Everything that it needs comes with it: the model, wheels that turn, sounds, the points of the way and the script. Press **Play** to try it.

Before you press Enter you can still change the way:

| Do this | What happens |
|---|---|
| Drag a point | Moves it |
| Click the line | Puts a new point between two others |
| Backspace or Delete | Removes the point under the mouse, or the last one |
| Ctrl+Z | Takes the last change back |

## Settings above the map

The green square shows how near a player has to be. It travels along.

- **Truck, Churchill tank or Jagdpanther tank.** They are models of the game, so every player has them.
- **Escorted by** says whose players make it drive.

**Speed and more...** has the rest:

- **Name for players** is what the messages say, such as "The Truck is on its way!"
- **Speed** in units per second. A player runs about 220.
- **Only while somebody is near**: it stands still when nobody of its team is beside it. Without this, the first one who comes near starts it, and it drives all the way.
- **Counts for winning** puts it on the list of objectives.

## Change the way later

![The way again, with a point that was dragged.](vehicle-change.png)

Click the vehicle and press **Change the way...** in the Inspector. Press Enter when it is right. The script follows the new way.

![The vehicle in the Inspector.](vehicle-inspector.png)

To move all of it, click the vehicle once and drag it. The way moves along. You can turn it in the same manner with **Rotate**.

## What you get

| Thing | Its job |
|---|---|
| `script_mover` | The vehicle. Its setting `model2` is the model that players see, and simple blocks inside stop players and bullets |
| `misc_gamemodel` | Its wheels, or the turret of a tank |
| `info_train_spline_main` | The points of its way. There are more of them than you clicked, for round corners and hills |
| `trigger_multiple` | The area that notices players. It travels along |
| The script | Drives from point to point, stops when nobody is near, and tells everybody |

![Its script.](objective-vehicle-script.png)

## Let something happen on the way

The event `drive` in the script has the way in order, with one [Follow a path](node-followspline) for each part. Put a node after one of them, and it runs when the vehicle gets there: open a gate, show a message, or blow up a wall. Your nodes stay there when you change the way.

## A vehicle of your own

Build it from blocks and select them. Then press **Objective...**, choose **Escort a vehicle** and **Use the shapes that are selected now**. It gets a simple way with three points and an area at each of its two stops. Move the points where you want them.

## Good to know

- It has no health, so it cannot be destroyed, and needs no repairs.
- Keep its way wide. The truck is about 120 units wide, and it crushes players who stand between it and a wall.
- A point that you add between two others by hand is gone when you change the way. Use the button instead.
- Its way should be level from left to right. A [road](ground-shapes) is.
