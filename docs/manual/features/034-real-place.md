# A map of a real place
group: Landscape
text: A town, a street or a valley from the real world, with its hills, houses, streets, water and trees in their true size.
also: Real place..., QGIS, OpenStreetMap, GeoTIFF, GeoJSON, City, Town, Real world

![A town with its streets, houses, a river and a bridge. The window shows the place from above.](real-place.png)

1. Press **Real place...** in the tools on the left. [The World tab](world) opens, a map of the whole Earth.
2. Go anywhere, or search for a town. Click to put the orange frame there, and press **Build this place**.
3. After some seconds the place stands in the map, with the window **Real place**. Drag in its small picture to move the frame a little. **World map...** goes back to the whole Earth.
4. Move the sliders until you like it.
5. Press **Keep it**. Everything is one step for undo.

![On the street, after Keep it.](real-place-street.png)

## Size

| Setting | Meaning |
|---|---|
| Metres wide, Metres long | How much of the real world comes into the map. 300 is good for a normal match, 150 for a small one. The two sides can be different |
| Real size | 100 % is the true size, where a player is as large as a person. With 70 % the walks are shorter, but doors and rooms get smaller too |
| Houses along the grid | Turns the place so that most walls lie on the lines of the grid. That is easier to build on, and faster in the game |
| Turn | Turns it by hand |

The longest side can be 32768 units. That is 830 metres in the true size.

## Ground

| Setting | Meaning |
|---|---|
| Height | 1 is true, 0 is flat, 2 is twice as steep |
| Smooth | Evens out small bumps. The free heights are rough, so 8 metres is a good start. For your own exact heights, choose 0 |
| Fineness | How close the points of the ground are. Fewer units give sharper edges of streets, and a slower map |
| Streets, Water, Walls and hedges | Leaves them out, or puts them in |

## Bridges

All lanes, tracks and paths that OpenStreetMap has for a bridge become one bridge, from bank to bank and above the water. It gets walls at its sides, and pillars when it is long. Ramps and stairs that begin on it join it at its height. It is a group of its own, so you can select it with one click and change it after **Keep it**.

Towers, cables and high arches of famous bridges are not built. Add them by hand.

## Buildings

| Setting | Meaning |
|---|---|
| Windows | Puts windows and a door on the walls |
| Pitched roofs | For small houses of which the map does not know the roof. Houses with corners get slopes along their walls and a flat middle |
| To walk into | So many buildings near the middle get a real door, windows, a room and a lamp. All others are solid |
| Floors, Floor height | For buildings whose height the map does not know |
| Tidy walls | Leaves out small corners |
| At most | So many buildings, those near the middle first |

Each building is a group. Click it to move, turn or delete the whole house.

## Files from QGIS

QGIS is a free program for maps, from qgis.org. With it you can use better data, such as the exact heights that many countries give away, or draw your own streets.

1. In QGIS, right-click a layer with buildings, roads or water. Choose **Export > Save Features As...**, the format **GeoJSON**, and **EPSG:4326**.
2. For heights, right-click the layer and choose **Export > Save As...**, **Raw data**, the format **GeoTIFF**, and **EPSG:4326**. Choose only the area of your map.
3. In the editor, press **Files from QGIS...** and choose all of these files at once.

Layers from OpenStreetMap, for example by the plugin QuickOSM, are understood with all their details. In other layers, areas become buildings, lines become roads and points become trees. A column with the name `height` gives the height of buildings in metres. Coordinates in EPSG:3857 and in UTM work as well, and heights can also be an ASCII grid (`.asc`).

## How exact is it?

- Buildings and streets stand where OpenStreetMap has them. That is mostly right to one or two metres.
- The free heights show hills and valleys well, but not small ditches or walls. In many countries one value stands for 10 to 30 metres.
- Heights of buildings are often not in the data. Then **Floors** decides.
- What the houses look like is a guess. The textures come from your game.

## Good to know

- The search asks OpenStreetMap, the houses and streets come from its Overpass server, and the heights from the free Terrain Tiles on Amazon. Only the place is sent. The answers are kept for a month, so the same place comes at once the next time.
- The servers are free and sometimes busy. Then try again after a minute.
- **When you give your map to others,** write "Map data (c) OpenStreetMap contributors" in its readme or on its loading screen. The licence of the data asks for that.
- Next, press **Plan the match...**. It begins and ends on streets that are far from each other. See [Plan the match](plan).
- All tools for [the ground](ground) and all others work on the result, because it is made of ordinary blocks, curves and models.
