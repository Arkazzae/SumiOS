# Map

[Instrukcja po polsku](../../docs/pl/apps.md#apki-które-dostajesz)

### Download a city on the Cardputer

Map 1.5 uses the same streaming HTTPS service as Map 1.2–1.4. Update Map in the Store. Existing maps still open. To change the detail of a saved map, download it again. Older dev firmware can still use Map 1.1 and BMP files.

1. Insert a writable microSD card, connect to Wi-Fi and open **Map**.
2. Press `D`, type a place name and press `Enter`. The app sends the search to [Open-Meteo](https://open-meteo.com/en/docs/geocoding-api) (GeoNames data).
3. Check the country and region. Select the place with the arrows and press `Enter`.
4. Choose **Center** or **Whole city** and press `Enter`. For the whole city, the app looks up the boundaries first.
5. Use the arrows to compare **Overview**, **Detailed** and **Maximum**. Each row estimates the final file size on microSD. Check the coverage, tile count and free space. Press `Enter` to download or `Esc` to go back.
6. Press `Enter` to open the saved map. Later, choose it from the list even without Wi-Fi. Press `R` to refresh the list.

Both areas use the same three [OpenFreeMap](https://openfreemap.org/) source zooms. **Overview** (11) emphasizes main roads. **Detailed** (13) is the default from Map 1.4. **Maximum** (14) can include more paths and street names. Each level includes at least the original four zoom 13 center tiles’ footprint. The app rounds coverage out to complete tiles, so Overview can include more surrounding land.

The app estimates file size locally by counting tiles and allowing for denser data in the center. Road and land cover density vary by location. During download the Wi-Fi counter measures transfer bytes. After saving, the app shows the finished file size. For example, a test of the whole of Kraków gave these results.

| Detail | Tiles | Estimated on microSD | Saved |
| --- | ---: | ---: | ---: |
| Overview | 8 | 304 KB | 308 KB |
| Detailed | 77 | 2.1 MB | 2.04 MB |
| Maximum | 252 | 8.4 MB | 8.83 MB |

**Whole city** sends the selected place name and its center coordinates to [Photon](https://github.com/komoot/photon) on request. The app checks the country, location and reported OpenStreetMap bounds. It downloads the rectangle of tiles covering those bounds at the selected level. If no suitable bounds are available, press `Esc` to return to the center option.

The app accepts up to 3,000 tiles per map and 255 tiles along either side. If an area is too large for one level, choose another level or return to the center. For large transfers, [OpenFreeMap’s offline limits](https://openfreemap.org/) apply. The app pauses before the next tile could take the transfer over 50 MB. Press `Enter` to start the next part or `Esc` to cancel the entire download. All parts go into one indexed file on microSD.

The downloaded area is fixed. Zooming changes the display without fetching more details. There is no GPS or route planning. The app keeps roads, paths, water, green areas and selected labels. Data © [OpenMapTiles](https://openmaptiles.org/) and [OpenStreetMap contributors](https://www.openstreetmap.org/copyright).

Downloads go to `/maps/<place>.smap` for the center and `/maps/<place> - city.smap` for the whole city. The city suffix follows the app language. Overview and Maximum files also have `z11` and `z14` suffixes. A duplicate gets a numbered suffix. Only a completed download appears in the list. The low space warning allows for the estimated file and one temporary tile of up to 1 MiB. A download needs at least 512 KiB free to start. The list holds 32 maps including BMPs.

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

Arrows move the cursor. On indexed maps (whole cities and new zoom 11 or 14 centers), `W`, `A`, `S` and `D` jump one tile north, west, south and east. Press `Enter` to save a pin, `P` to return to it or `C` to recenter. Use `+` and `-` for zoom. Map 1.1 adds two wider views for converted files. Press `I` for the cursor’s latitude and longitude in decimal degrees, then `Esc` to go back.

The main image is a top-down 24-bit BMP, readable in Map 1.0. Map 1.1 also reads the 20 bytes between the 54-byte header and the pixels. They contain `OSM1` and the south, west, north and east bounds as signed little-endian 32-bit millionths of a degree. Half- and quarter-size views follow the main pixels in the same row format, with dimensions rounded up and rows padded to four bytes. Editing and re-saving the BMP can discard these extra views and the coordinates.

Data © OpenStreetMap contributors, available under the [Open Database License](https://www.openstreetmap.org/copyright). Keep the credit with maps you share.
