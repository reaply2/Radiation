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
