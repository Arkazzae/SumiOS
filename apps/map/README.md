# Map

[Instrukcja po polsku](../../docs/pl/apps.md#apki-które-dostajesz)

Make a small offline map on your computer. Copy one BMP into `/maps/` on the microSD card. Open **Map**, select the file and press `Enter`. Press `R` on the file list to look again.

### Choose an area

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

Arrows move the cursor. Press `Enter` to save a pin, `P` to return to it or `C` to recenter. Use `+` and `-` for zoom. Map 1.1 adds two wider views for converted files. Press `I` for the cursor’s latitude and longitude in decimal degrees, then `Esc` to go back.

The main image is a top-down 24-bit BMP, readable in Map 1.0. Map 1.1 also reads the 20 bytes between the 54-byte header and the pixels. They contain `OSM1` and the south, west, north and east bounds as signed little-endian 32-bit millionths of a degree. Half- and quarter-size views follow the main pixels in the same row format, with dimensions rounded up and rows padded to four bytes. Editing and re-saving the BMP can discard these extra views and the coordinates.

Data © OpenStreetMap contributors, available under the [Open Database License](https://www.openstreetmap.org/copyright). Keep the credit with maps you share.
