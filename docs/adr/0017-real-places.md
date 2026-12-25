# 17. Maps of real places

Date: 2026-12-25. State: accepted.

## Problem

The user wants maps of real locations with QGIS, fast, exact, with many settings and still easy. QGIS itself has no map data. It is a large program that shows and saves data from elsewhere, and it cannot be put inside of the editor.

## Decisions

- **Two ways to the same window.** A search that gets everything with one click, and files that QGIS saves: GeoJSON for shapes, GeoTIFF or ASCII grids for heights.
- **Data:** OpenStreetMap through Nominatim (search) and Overpass (buildings, streets, water), and the Terrain Tiles on Amazon (heights). They are free, need no account, and cover the Earth. Their addresses are in `data/places.json`, so they can change without a new version.
- **Transfers by curl as a separate program**, with a list of arguments. Windows 10 and Linux bring it along, so there is no new library. On Windows only the one in the system folder is used. Only https is possible, answers have a largest size, and `Stop` ends it.
- **Rules of the servers:** one search per click and at most one per second, never while typing. Answers are kept for a month. At most 5000 metres. The name of the client is a general one. Whoever publishes the editor should put its name and an address there, because the rules of Nominatim ask for that.
- **Exact:** coordinates are WGS 84 on the ellipsoid. EPSG:4326, 3857 and UTM are calculated here, others are refused with a hint. The ground goes exactly through the real heights: the middle points of the curves are moved so that the curve meets them.
- **Readers of our own** for GeoTIFF (uncompressed, LZW, Deflate, PackBits) and GeoJSON. GDAL would be a large dependency. All input is checked for its limits, and damaged files are part of the tests.
- **The result is ordinary:** groups of detail brushes, flat curves for windows, ground as before, models for trees. Nothing new is in the map format. The ground has the keys `_place` and `_map_data`, which the game ignores.
- **Water is made of boxes over cells of the ground.** Outlines of rivers as brushes left gaps at the banks.

## What this costs

A town with 865 houses on 500 x 500 metres takes about 60 ms to build without the window, and 39 s to compile before the roofs of odd houses came. The center of Carentan with 205 buildings takes 43 ms with the window, and 10 s to compile. All on the laptop of the user.

## Later

Rooms on all floors, and the pictures of satellites on the ground.

## Addition, 2026-12-25: the World tab

The user wants to move freely over the map and not only get what a search finds.

- **Tiles of OpenStreetMap** (`tile.openstreetmap.org`) in a tab of the main window. Its [rules](https://operations.osmfoundation.org/policies/tiles/) decide how: only tiles that are on the screen, never ahead or for offline use, kept for 30 days (at least 7 are asked for), the credit always visible on the map with a link, a link for corrections, and the address in `data/places.json`. They want a name of the program that is its own. We send a general one, see above. **Before the editor is published, this must become its real name with an address.**
- **Satellite:** Sentinel-2 cloudless by EOX, the version of 2017, because its licence (CC BY 4.0) has no limits for use. Later years are only free for non-commercial use.
- **Hills** are calculated from the same height files that a place is built of, so there is no third server.
- At most two transfers at once, with eight tiles each. Tiles that failed are tried again after 8 seconds at the earliest, and later each time.
- Nothing is asked for while the tab cannot be seen, and never in hidden runs such as tests.
- **Random places** come from our list `data/world_places.json`. A really random point would mostly be sea.

## Addition, 2026-12-25: bridges

OpenStreetMap draws every lane, track and path on a bridge as a line of its own, and cuts lines wherever a tag changes. The Nibelungen Bridge in Linz has ten lines beside each other, and some end above the middle of the river. One block for each line gave many narrow bridges whose ends lay on the bed of the river.

- Lines on the same layer that go on from each other, or run beside each other with less than 6 metres between their edges, are **one deck**. Its axis is the longest line with what goes on from it. The kinds side by side on it (lanes, tracks, paths) become strips without gaps.
- The **height** comes from the ground at both ends only. The ends are moved out of the water onto the bank. The deck is raised until it is 0.4 metres above the water everywhere, and gets a flat arch where ships or cars go below, if its length allows one. The ground at the ends is fitted to it.
- A bridge that begins on a larger one takes its height there, and the wall is open at that place. Sharp bends of ramps are level.
- Pillars stand every 34 metres, never on a street.
- `man_made=bridge`, the outline of the real one, sets the width where somebody has drawn it.
- A river is often there twice, with its shores and as a line. The line no longer changes the water inside the shores.

Not built: the towers, cables and arches above the deck of famous bridges.
