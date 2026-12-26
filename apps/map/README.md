# Map

[Instrukcja po polsku](../../docs/pl/apps.md#apki-które-dostajesz)

### Download a city on the Cardputer

Map 1.3 uses the same streaming HTTPS service as Map 1.2. If you already have 1.2, update Map in the Store. Older dev firmware can still use Map 1.1 and BMP files.

1. Insert a writable microSD card, connect to Wi-Fi and open **Map**.
2. Press `D`, type a place name and press `Enter`. The app sends the search to [Open-Meteo](https://open-meteo.com/en/docs/geocoding-api) (GeoNames data).
3. Check the country and region. Select the place with the arrows and press `Enter`.
4. Choose **Center** for a detailed local map or **Whole city** for the wider area. For the latter, press `Enter` to look up the boundaries. Check the approximate coverage and detail level, then press `Enter` to download. `Esc` cancels.
5. Press `Enter` to open the saved map. Later, choose it from the list even without Wi-Fi. Press `R` to refresh the list.

**Center** downloads four adjacent zoom 13 vector tiles from [OpenFreeMap](https://openfreemap.org/). The area varies with latitude, about 6.3 × 6.3 km in Kraków.

**Whole city** sends the selected place name and its center coordinates to [Photon](https://github.com/komoot/photon) on request. The app checks the country, location and reported OpenStreetMap bounds. It downloads the rectangle of tiles covering those bounds, including some surrounding land. Larger cities use a coarser scale to stay within 36 tiles per download (zoom 9 to 13). For example, Kraków covers about 38 × 25 km in 24 tiles. If no suitable bounds are available, press `Esc` to return to the center option.

The downloaded area is fixed. Zooming changes the display without fetching more details. There is no GPS or route planning. The app keeps roads, paths, water, green areas and selected labels. Data © [OpenMapTiles](https://openmaptiles.org/) and [OpenStreetMap contributors](https://www.openstreetmap.org/copyright).

Downloads go to `/maps/<place>.smap` for the center and `/maps/<place> - city.smap` for the whole city. The suffix follows the app language. A duplicate gets a numbered suffix. Only a completed download appears in the list. Allow space for the map and one temporary tile (up to 1 MiB per tile, up to 8 MiB for the saved map). The list holds 32 maps including BMPs.

### Optional BMP export on a computer

Copy your BMP into `/maps/` on the microSD card and open it from the same list.

With [uv](https://docs.astral.sh/uv/) installed, run either command at the root of the repository. The script declares Pillow as a dependency. With Python 3.9+ and Pillow 10+ already installed, you can replace `uv run` with `python3`.

```sh
uv run tools/map.py Krakow.bmp --center 50.06170 19.93730 --km 2
uv run tools/map.py area.bmp --osm export.osm
```

* `--center LAT LON` requests one square of [OpenStreetMap](https://www.openstreetmap.org/) data from the public [Overpass API](https://dev.overpass-api.de/overpass-doc/en/preface/commons.html). The server receives the bounding box. The default side is 2 km, with a range of 0.1–4 km. For a busy area or a timeout, use a smaller square or a local extract.
* `--osm` reads a local uncompressed [OSM XML](https://wiki.openstreetmap.org/wiki/OSM_XML) export up to 48 MiB. It uses the file’s bounds or the extent of its nodes. The converter needs no network for local data.
* `--pixels 1537` sets the longer edge. The range is 240–4096. A square at the default size uses about 9.3 MB. Use `--font /path/to/font.ttf` if the default system font lacks local characters.

The converter draws streets, paths, railways, buildings, parks, waterways and selected names. It skips incomplete ways and does not assemble multipolygon relations. Some outlines, water and names can be missing. There is no live positioning or route planning.

### On the Cardputer

Arrows move the cursor. On a whole-city map, `W`, `A`, `S` and `D` jump one tile north, west, south and east. Press `Enter` to save a pin, `P` to return to it or `C` to recenter. Use `+` and `-` for zoom. Map 1.1 adds two wider views for converted files. Press `I` for the cursor’s latitude and longitude in decimal degrees, then `Esc` to go back.

The main image is a top-down 24-bit BMP, readable in Map 1.0. Map 1.1 also reads the 20 bytes between the 54-byte header and the pixels. They contain `OSM1` and the south, west, north and east bounds as signed little-endian 32-bit millionths of a degree. Half- and quarter-size views follow the main pixels in the same row format, with dimensions rounded up and rows padded to four bytes. Editing and re-saving the BMP can discard these extra views and the coordinates.

Data © OpenStreetMap contributors, available under the [Open Database License](https://www.openstreetmap.org/copyright). Keep the credit with maps you share.
