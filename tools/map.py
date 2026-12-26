#!/usr/bin/env python3
# /// script
# requires-python = ">=3.9"
# dependencies = ["pillow>=10"]
# ///
"""Render a small OpenStreetMap extract as a SumiOS map. See apps/map/README.md."""
import argparse
import math
import os
from pathlib import Path
import struct
import tempfile
from http.client import HTTPException
from urllib.parse import urlencode
from urllib.request import Request, urlopen
import xml.etree.ElementTree as ET

try:
    from PIL import Image, ImageDraw, ImageFont
except ImportError:
    Image = None

MAX_BYTES = 48 * 1024 * 1024
KM = 111.195  # Local equirectangular projection, km per degree of latitude.
ENDPOINT = "https://overpass-api.de/api/interpreter"
CREDIT = "© OpenStreetMap contributors · openstreetmap.org/copyright"


def checked(bounds):
    south, west, north, east = bounds
    if not (-85 <= south < north <= 85 and -180 <= west < east <= 180 and east - west < 180):
        raise ValueError("Invalid bounds. Choose a small area away from the poles and date line")
    return bounds


def square(lat, lon, km):
    if not (-85 < lat < 85 and -180 < lon < 180 and 0.1 <= km <= 4):
        raise ValueError("Choose a latitude between -85 and 85, longitude between -180 and 180 and 0.1–4 km")
    dy = km / (2 * KM)
    dx = dy / math.cos(math.radians(lat))
    return checked((lat - dy, lon - dx, lat + dy, lon + dx))


def request(bounds):
    # One small, explicit extract. No raster tile requests or background polling.
    bbox = ",".join(f"{n:.7f}" for n in bounds)
    q = f"""[out:xml][timeout:35][bbox:{bbox}];
(way[highway];way[building];way[natural~"^(water|wood|scrub|sand)$"];
way[waterway];way[leisure~"^(park|garden|pitch|playground)$"];way[landuse];
way[railway~"^(rail|tram|light_rail)$"];way[place=square];
node[place];node[tourism~"^(museum|attraction|viewpoint)$"];node[railway=station];);
(._;>;);out body qt;"""
    return Request(ENDPOINT + "?" + urlencode({"data": q}),
                   headers={"User-Agent": "SumiOS-map/1.0 (+https://github.com/Arkazzae/SumiOS)"})


def read(source, bounds):
    with (source.open("rb") if source else urlopen(request(bounds), timeout=55)) as stream:
        raw = stream.read(MAX_BYTES + 1)
    if len(raw) > MAX_BYTES:
        raise ValueError("Extract exceeds 48 MiB. Choose a smaller area")
    if b"<!DOCTYPE" in raw or b"\0" in raw:
        raise ValueError("Expected OSM XML without a DTD")
    root = ET.fromstring(raw)
    if root.tag != "osm" or root.find("remark") is not None:
        raise ValueError(root.findtext("remark") or "Expected OpenStreetMap XML (.osm)")
    nodes, features = {}, []
    for node in root.iterfind("node"):
        point = float(node.get("lon")), float(node.get("lat"))
        if not (-180 <= point[0] <= 180 and -90 <= point[1] <= 90):
            raise ValueError("Invalid node coordinates")
        nodes[node.attrib["id"]] = point
        if len(node):
            tags = {t.attrib["k"]: t.attrib["v"] for t in node.iterfind("tag")}
            if tags.get("name") and ("place" in tags or tags.get("railway") == "station" or
                                     tags.get("tourism") in ("museum", "attraction", "viewpoint")):
                features.append((tags, [point]))
    for way in root.iterfind("way"):
        tags = {t.attrib["k"]: t.attrib["v"] for t in way.iterfind("tag")}
        points = [nodes.get(nd.attrib["ref"]) for nd in way.iterfind("nd")]
        # Incomplete extracts must never join unrelated ends of a road.
        if len(points) > 1 and None not in points:
            features.append((tags, points))
    if not features:
        raise ValueError("No complete ways or named places in this extract")
    if not bounds:
        box = root.find("bounds")
        if box is not None:
            bounds = tuple(float(box.attrib[key]) for key in ("minlat", "minlon", "maxlat", "maxlon"))
        else:
            xs, ys = zip(*nodes.values())
            bounds = min(ys), min(xs), max(ys), max(xs)
    return checked(bounds), features


def dimensions(bounds, pixels):
    if not 240 <= pixels <= 4096:
        raise ValueError("Choose 240–4096 pixels for the long edge")
    south, west, north, east = checked(bounds)
    w = (east - west) * math.cos(math.radians((south + north) / 2))
    h = north - south
    scale = (pixels - 1) / max(w, h)
    size = round(w * scale) + 1, round(h * scale) + 1
    if min(size) < 32 or min(north - south, east - west) < 0.0001:
        raise ValueError("Area is too narrow")
    return size


def font_path(chosen):
    if Image is None:
        raise ValueError("Install Pillow or run with uv run tools/map.py")
    if chosen:
        return ImageFont.truetype(chosen, 12).path
    for name in ("DejaVuSans.ttf", "Arial.ttf", "LiberationSans-Regular.ttf",
                 "/System/Library/Fonts/Supplemental/Arial.ttf"):
        try:
            return ImageFont.truetype(name, 12).path
        except OSError:
            pass
    raise ValueError("Supply a TrueType font with --font")


def area(tags):
    if tags.get("natural") == "water" or tags.get("waterway") == "riverbank":
        return 2, "#66bafb"
    if tags.get("natural") in ("wood", "scrub") or tags.get("landuse") in ("forest", "orchard"):
        return 1, "#70c580"
    if tags.get("leisure") in ("park", "garden", "pitch", "playground") or tags.get("landuse") in (
            "grass", "recreation_ground", "meadow", "village_green", "allotments", "cemetery"):
        return 1, "#96da92"
    if tags.get("building", "no") != "no":
        return 3, "#bdb5a8"
    if tags.get("place") == "square" or tags.get("area") == "yes" and "highway" in tags:
        return 0, "#ffe7b0"
    if tags.get("landuse") in ("industrial", "railway", "commercial"):
        return 0, "#d5d5d5"


def road(tags):
    kind = tags.get("highway", "").removesuffix("_link")
    if kind in ("trunk", "motorway", "primary"):
        return 4
    if kind in ("secondary", "tertiary"):
        return 3
    if kind in ("residential", "unclassified", "living_street", "pedestrian", "road"):
        return 2
    if kind in ("service", "cycleway", "footway", "steps", "track", "path", "bridleway"):
        return 1
    return 0

def labels(image, names, face):
    """Keep names upright, with space around them even at the overview scale."""
    fonts = {n: ImageFont.truetype(face, n) for n in (12, 14)}
    occupied = Image.new("1", image.size)
    used = set()
    draw = ImageDraw.Draw(image)
    cx, cy = image.width // 2, image.height // 2
    # Keep credit in the bottom corner of the BMP in ordinary image viewers.
    credit = CREDIT
    font = fonts[12]
    if draw.textlength(credit, font) > image.width - 8:
        credit = "© OpenStreetMap"
    cw = round(draw.textlength(credit, font)) + 8
    if cw <= image.width:
        x0, y0 = image.width - cw, image.height - 18
        draw.rectangle((x0, y0, image.width, image.height), fill="white")
        draw.text((x0 + 4, y0 + 9), credit, font=font, anchor="lm", fill="#162745")
        occupied.paste(1, (x0, y0, image.width, image.height))
    for rank, span, name, x, y in sorted(names, reverse=True):
        if not name or name in used or len(name) > 42 or "\n" in name:
            continue
        font = fonts[14 if rank >= 6 else 12]
        w = round(draw.textlength(name, font))
        if (rank <= 4 and span < w * .55) or w > 180:
            continue
        if abs(x - cx) < w // 2 + 10 and abs(y - cy) < 20:
            y = cy - 22 if y < cy else cy + 22
        box = (x - w // 2 - 4, y - 10, x + w // 2 + 5, y + 11)
        if box[0] < 0 or box[1] < 0 or box[2] > image.width or box[3] > image.height:
            continue
        if occupied.crop(box).getbbox():
            continue
        occupied.paste(1, box)
        used.add(name)
        draw.text((x, y), name, font=font, anchor="mm", fill="#162745" if rank <= 4 else "#6c2140",
                  stroke_width=2, stroke_fill="white")


def render(bounds, features, size, step, face):
    south, west, north, east = bounds
    sx, sy = (size[0] - 1) / (east - west) / step, (size[1] - 1) / (north - south) / step
    w, h = ((n + step - 1) // step for n in size)
    meters = (north - south) * KM * 1000 / (size[1] - 1) * step
    image = Image.new("RGB", (w, h), "#f6f5ee")
    draw = ImageDraw.Draw(image)
    fills = [[] for _ in range(4)]
    roads = [[] for _ in range(5)]
    water, rail, names = [], [], []
    for tags, points in features:
        xy = [(round((lon - west) * sx), round((north - lat) * sy)) for lon, lat in points]
        xs, ys = zip(*xy)
        l, r, t, b = min(xs), max(xs), min(ys), max(ys)
        if r < 0 or b < 0 or l >= w or t >= h:
            continue
        span, name = max(r - l, b - t), tags.get("name", "")
        if len(xy) == 1:
            if "place" in tags or tags.get("railway") == "station":
                names.append((7, 0, name, l, t))
            elif meters < 2 and tags.get("tourism") != "attraction":
                names.append((5, 0, name, l, t))
            continue
        if not span:
            continue
        if len(xy) >= 4 and points[0] == points[-1] and (style := area(tags)):
            layer, color = style
            if layer != 3 or (span > 3 and meters < 8):
                fills[layer].append((xy, color))
            if tags.get("place") == "square" and span > 40:
                names.append((8, span, name, (l + r) // 2, (t + b) // 2 - 20))
            elif layer in (1, 2) and span > 40:
                names.append((6, span, name, (l + r) // 2, (t + b) // 2))
            elif layer == 3 and span > 55 and ("tourism" in tags or "historic" in tags):
                names.append((5, span, name, (l + r) // 2, (t + b) // 2 + 12))
        if "waterway" in tags and tags["waterway"] in ("river", "canal", "stream", "ditch"):
            water.append((xy, tags["waterway"] in ("river", "canal")))
        if tags.get("railway") in ("rail", "tram", "light_rail") and tags.get("tunnel") != "yes":
            rail.append(xy)
        level = road(tags)
        if not level or tags.get("area") == "yes" or (level == 1 and meters > 3):
            continue
        roads[level].append(xy)
        if level >= 2 and name:
            a, z = max(zip(xy, xy[1:]), key=lambda edge: math.dist(*edge))
            names.append((level, span, name, (a[0] + z[0]) // 2, (a[1] + z[1]) // 2))

    if not any(fills) and not any(roads) and not rail and not names and not water:
        raise ValueError("No map features inside the selected area")
    for layer in fills:
        for xy, color in layer:
            draw.polygon(xy, color)
    for xy, wide in water:
        draw.line(xy, "#58b2eb", min(64, max(2, round((12 if wide else 2) / meters))), joint="curve")
    for outer in (True, False):
        for level, group in enumerate(roads):
            if not group or outer and level == 1:
                continue
            width = max(1, round((0, 1, 5, 7, 9)[level] / math.sqrt(max(.5, meters))))
            color = ("", "#aa9e8e", "#ffffff", "#ffcb62", "#ffa332")[level]
            for xy in group:
                draw.line(xy, "#818391" if outer else color, width + 2 * outer, joint="curve")
    for xy in rail:
        draw.line(xy, "#775576", 1)
    labels(image, names, face)
    return image


def build(dest, bounds, features, pixels=1537, font=None):
    """BMP with an OSM1 tag and 1:2 and 1:4 overviews in the same row format."""
    size = dimensions(bounds, pixels)
    face = font or font_path(None)
    geo = struct.pack("<4s4i", b"OSM1", *(round(v * 1_000_000) for v in bounds))
    offset = 54 + len(geo)
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        path = Path(tmp) / "map.bmp"
        with path.open("wb") as out:
            out.write(bytes(offset))
            for step in (1, 2, 4):
                image = render(bounds, features, size, step, face)
                stride = (image.width * 3 + 3) & ~3
                out.write(image.tobytes("raw", "BGR", stride, 1))
            length = out.tell()
            out.seek(0)
            out.write(struct.pack("<2sIII", b"BM", length, 0, offset))
            out.write(struct.pack("<IiiHHIIiiII", 40, size[0], -size[1], 1, 24, 0,
                                  ((size[0] * 3 + 3) & ~3) * size[1], 0, 0, 0, 0))
            out.write(geo)
        os.replace(path, dest)
    return size


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dest", type=Path, help="Output .bmp for /maps on the card")
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--osm", type=Path, help="Local .osm XML export, no network access")
    group.add_argument("--center", type=float, nargs=2, metavar=("LAT", "LON"),
                       help="Request a small area from Overpass API")
    parser.add_argument("--km", type=float, help="Side of the requested square in km (default 2, max 4)")
    parser.add_argument("--pixels", type=int, default=1537, help="Long edge in pixels (default 1537)")
    parser.add_argument("--font", help="Path to a TrueType font with local characters")
    args = parser.parse_args()
    if args.dest.suffix.lower() != ".bmp" or args.osm and args.osm.resolve() == args.dest.resolve():
        parser.error("Choose a separate .bmp output file")
    if not 240 <= args.pixels <= 4096:
        parser.error("Choose 240–4096 pixels for the long edge")
    if args.osm and args.km is not None:
        parser.error("--km needs --center")
    try:
        box = square(*args.center, args.km if args.km is not None else 2) if args.center else None
        face = font_path(args.font)
        bounds, features = read(args.osm, box)
        w, h = build(args.dest, bounds, features, args.pixels, face)
        print(f"{args.dest} · {w} × {h} · {args.dest.stat().st_size:,} bytes\n{CREDIT}")
    except (OSError, HTTPException, ValueError, KeyError, TypeError, ET.ParseError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
