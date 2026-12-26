# Spiral stairs
group: Build
text: Steps around a pole, or around an open middle.
also: Spiral stairs, Spiral, Winding stairs, Staircase

![A spiral with a pole. It turns once from the ground to the top.](spiral.png)

1. Press **Spiral** on the left.
2. Set the **Height**: how far up it goes. For the floor above, that is the height of the room and the thickness of the floor.
3. Drag on the ground for the size of the circle, or click for a standard size. The first step is on the side where you begin to drag.

The editor works out how many steps it needs.

## Settings above the map

| Setting | Meaning |
|---|---|
| Height | From the ground to the top |
| Step | How high one step is at most. The number of steps follows from it. Players climb at most 18 |
| Turn | From the first step to the last, in degrees. 360 is once around, 720 is twice |
| Middle | How wide the pole or the hole is |
| Pole | Without it the middle stays open |
| Left, Right | Which way it turns on the way up |
| Steps fit the size | New steps when you scale it later. See below |
| Railing | Posts and a handrail on the outside, which turn along with the steps |

## Make it larger

With **Steps fit the size**, drag the white dots or use **Scale**, and the spiral is built again in the new size. Higher adds steps on top, and the spiral **turns on with them**: twice as high goes around twice as far. Lower takes steps away. Wider leaves the turn as it is, and the pole stays as thick as before.

![The same spiral, dragged to twice the height: twice the steps and two turns.](spiral-higher.png)

A low spiral, whose steps are lower than **Step** allows, makes its steps higher first. Otherwise players could not stand between the turns.
Its textures stay. Without the switch, the steps are only stretched. You can turn the switch on and off at any time, above the map or in the Inspector.

## Change it later

Select it. The Inspector shows **Spiral stairs** with the number of steps and all settings, and two more:

- **Thickness of a step:** for steps that hang free.
- **Solid below:** every step goes down to the ground. Only for up to one turn.

## Good to know

- Players are 36 wide. A circle of at least 128 with a middle of 32 lets one walk up, 192 is comfortable.
- With more than one turn, there must be 80 units between the turns. The Inspector warns you when players would hit their head.
- For the hole in the floor above, draw a block there and use **Cut out**. See [Cut](cut).
- While the switch is on, a click always takes the whole spiral. To move or stretch single steps, turn it off and click again on the step.
- If you change a single step by hand, the editor keeps your work and only stretches the spiral. **Make the steps new** in the Inspector builds it again.
