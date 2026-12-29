#!/usr/bin/env python3
"""Records what runs on the screen of the device in brand/cardputer.webp and brand/apps.webp.

    python3 tools/render/reel.py system FOLDER      from home to a game of Snake and back
    python3 tools/render/reel.py apps FOLDER        five apps, one after another
    python3 tools/render/reel.py webp FOLDER FRAMES OUT.webp    a film of what cardputer.py drew from it
    python3 tools/render/reel.py pictures brand     the screens in brand/screens and brand/apps

The first two build the recorders with the host's compiler, run the shell and the apps as the firmware has
them, and write the pictures with a reel.json that says for each frame which one shows, which keys
are down and how the device is held. cardputer.py draws the device from that. The last one enlarges
pictures of the tests, which the same code draws."""

import json
import math
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / "tools/apps"))
import cover  # noqa: E402

W, H, FRAME = 240, 135, 40
QUICK, CALM = 28, 70  # The quality of a picture that moves and of one that rests.
UP, DOWN, LEFT, RIGHT, ENTER, ESC = 0xF700, 0xF701, 0xF702, 0xF703, 13, 27
# Where each code is on the keyboard. The arrows are the orange signs.
KEYS = {ESC: (0, 0), ENTER: (13, 2), UP: (11, 2), LEFT: (10, 3), DOWN: (11, 3), RIGHT: (12, 3), 32: (13, 3)}
for row, (first, letters) in enumerate(((0, "`1234567890-="), (1, "qwertyuiop[]\\"), (2, "asdfghjkl;'"), (3, "zxcvbnm,./"))):
    KEYS.update({ord(c): (first + i, row) for i, c in enumerate(letters)})


def build(name, target, sources, *flags):
    """With the objects that the tests of `target` are made of."""
    out = ROOT / "build/host/render" / name
    out.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(["make", "-s", "-j8", target, "build/host/launcher_icons.inc"], cwd=ROOT, check=True,
                   stdout=subprocess.DEVNULL)
    recipe = subprocess.run(["make", "-n", "-W", "Makefile", "-B", target], cwd=ROOT, check=True,
                            stdout=subprocess.PIPE, universal_newlines=True).stdout.replace("\\\n", " ")
    line = next(l for l in recipe.splitlines() if f"-o {target} " in l)
    words = [w for w in line.split() if not w.endswith("/test.c") and not w.startswith("tests/")]
    words[words.index(target)] = str(out)
    words = [w.replace("'", "") for w in words]
    subprocess.run([*words, *map(str, sources), *flags, "-Ibuild/host"], cwd=ROOT, check=True)
    return out


def png(path, rows, scale=1):
    """From rows of (r, g, b), with every pixel a square of `scale` by `scale`."""
    raw = b"".join((b"\0" + b"".join(bytes(p) * scale for p in row)) * scale for row in rows)

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    size = struct.pack(">IIBBBBB", len(rows[0]) * scale, len(rows) * scale, 8, 2, 0, 0, 0)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", size) + chunk(b"IDAT", zlib.compress(raw, 9))
                     + chunk(b"IEND", b""))


def colours(pixels):
    """Rows of (r, g, b) from what the recorders write, 16 bits a pixel."""
    out = [(r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2)
           for (p,) in struct.iter_unpack("<H", pixels) for r, g, b in [(p >> 11, p >> 5 & 63, p & 31)]]
    return [out[i:i + W] for i in range(0, len(out), W)]


class Reel:
    def __init__(self, folder):
        self.folder, self.frames, self.names = Path(folder), [], {}
        self.folder.mkdir(parents=True, exist_ok=True)

    def add(self, pictures, **more):
        for i in range(len(pictures) // (W * H * 2)):
            pixels = pictures[i * W * H * 2:(i + 1) * W * H * 2]
            if pixels not in self.names:
                self.names[pixels] = f"screen-{len(self.names):04d}.png"
                png(self.folder / self.names[pixels], colours(pixels))
            self.frames.append({"screen": self.names[pixels], "keys": [], **more})

    def key(self, code, down, up):
        """Down for as long as it was, but at least long enough to be seen."""
        first, last = round(down / FRAME), max(round(up / FRAME), round(down / FRAME) + 3)
        for i in range(first, last + 1):
            if 0 <= i < len(self.frames):
                self.frames[i]["keys"].append([*KEYS[code], .45 if i == last else 1])

    def save(self):
        (self.folder / "reel.json").write_text(json.dumps(self.frames, indent=0))
        print(f"{len(self.frames)} frames, {len(self.frames) * FRAME / 1000} s, {len(self.names)} pictures")


def ease(x):
    x = min(max(x, 0), 1)
    return x * x * x * (x * (6 * x - 15) + 10)


def between(t, points):
    """The value at `t` of a curve that rests at each of `points`, which are (time, value)."""
    for (t0, a), (t1, b) in zip(points, points[1:]):
        if t < t1:
            return a + (b - a) * ease((t - t0) / (t1 - t0))
    return points[-1][1]


# --- The system ---


def system(folder):
    opens, lasts = 5200, 4800
    shell = build("shell", "build/host/test_shell", [HERE / "shell.c"])
    snake = build("snake", "build/host/app_snake", [HERE / "snake.c"])
    covers = Path(folder) / "covers"
    covers.parent.mkdir(parents=True, exist_ok=True)
    covers.write_bytes(b"".join(cover.blob((ROOT / f"apps/{a}/cover.png").read_bytes()) for a in ("fishing", "snake")))
    a = subprocess.run([shell, str(opens), str(lasts), str(covers)], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       check=True)
    best = None
    for seed in range(1, 60):  # The game with the most apples.
        b = subprocess.run([snake, str(lasts), str(seed)], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if not b.returncode:
            score = int(b.stderr.split()[-1])
            if not best or score > best[0]:
                best = score, seed, b
    print(f"snake: seed {best[1]}, {best[0]} apples")
    b = best[2]
    cut = opens // FRAME * W * H * 2
    reel = Reel(folder)
    reel.add(a.stdout[:cut] + b.stdout + a.stdout[cut:])
    for line in a.stderr.decode().splitlines():
        at, code = map(int, line.split())
        reel.key(code, at, at + 90)
    for line in b.stderr.decode().splitlines()[:-1]:
        at, code = map(int, line.split())
        reel.key(code, opens + at, opens + at + 90)
    end = len(reel.frames) * FRAME
    far, near = (-24, 46, 290, 0, .5), (-9, 57, 257, 0, .8)
    for i, f in enumerate(reel.frames):
        t = i * FRAME
        k = between(t, [(200, 0), (1400, 1), (end - 1700, 1), (end - 300, 0)])
        turn, rise, away, x, y = (p + (q - p) * k for p, q in zip(far, near))
        f["view"] = {"turn": round(turn, 4), "rise": round(rise, 4), "away": round(away, 4),
                     "at": [x, round(y, 4), -1]}
    reel.save()


# --- The apps ---

LEAN = 74  # Degrees between the front of the device and the way down, as it is held.


def turned(pose):
    """What the sensor says of gravity for a pose, in the axes of os_tilt."""
    rx, _, rz = (math.radians(a) for a in pose)
    b = math.radians(LEAN)
    y, z = -math.sin(b), -math.cos(b)
    y, z = y * math.cos(rx) + z * math.sin(rx), -y * math.sin(rx) + z * math.cos(rx)
    x, y = y * math.sin(rz), y * math.cos(rz)
    return x * 1000, -y * 1000, -z * 1000


def synth():
    keys, at = [], 480
    for chord in ("zcb", "vnq", "bmw", "cbqe"):
        for i, c in enumerate(chord):
            keys.append((ord(c), at + 80 * i, at + 640))
        at += 760
    return dict(name="synth", keys=keys, lasts=3600)


def level():
    roll = [(300, 0), (1100, -13), (1500, -13), (2350, 8), (2700, 8), (3400, 0)]
    off = [(300, 0), (1100, 26), (2700, 26), (3400, 0)]  # Its corners need more room then.
    return dict(name="level", lasts=4400, pose=lambda t: (0, 0, between(t, roll)), off=lambda t: between(t, off))


def nes():
    return dict(name="nes", before=1500, lasts=3400,
                keys=[(ENTER, -1480, -1440), (ENTER, -700, -640), (DOWN, 160, 300), (RIGHT, 620, 980), (DOWN, 2120, 2320),
                      (ord("x"), 2480, 2960), (RIGHT, 2520, 2820)])


def fishing():
    rod = [(300, 0), (900, -24), (1120, 9), (1500, 0)]

    def push(t):  # What the swing adds to gravity.
        k = max(0, 1 - abs(t - 1010) / 105)
        return 0, 1500 * k, 750 * k
    return dict(name="fishing", lasts=3280, pose=lambda t: (between(t, rod), 0, 0), push=push,
                keys=[(32, 340, 1115)], seed=(1100, 14))


def radio():
    return dict(name="radio", lasts=2880, keys=[(RIGHT, 460 + 400 * i, 560 + 400 * i) for i in range(5)])


TITLES = {"synth": "Synth", "level": "Level", "nes": "NES", "fishing": "Fishing", "radio": "Radio"}
FLIP = 1000  # Half of it is before the cut and half after.
FIRST = 16


def apps(folder):
    reel = Reel(folder)
    parts = [synth(), level(), nes(), fishing(), radio()]
    for n, part in enumerate(parts):
        name, lasts, before = part["name"], part["lasts"], part.get("before", 0)
        pose = part.get("pose", lambda t: (0, 0, 0))
        push = part.get("push", lambda t: (0, 0, 0))
        tool = build(name, f"build/host/app_{name}", [HERE / "app.c"], f"-DAPP=app_{name}", f'-DAPP_ID="{name}"')
        events = []
        for code, down, up in part.get("keys", ()):
            events += [(down + before, 1, f"down {code}"), (up + before, 1, f"up {code}")]
        if "seed" in part:
            events.append((part["seed"][0] + before, 0, f"random {part['seed'][1]}"))
        for t in range(-before, lasts, 10):
            g = [max(-2000, min(2000, round(a + b))) for a, b in zip(turned(pose(t)), push(t))]
            events.append((t + before, 0, "tilt {} {} {}".format(*g)))
        script = "".join(f"{t} {what}\n" for t, _, what in sorted(events))
        shot = subprocess.run([tool, str(before), str(lasts)], input=script.encode(), stdout=subprocess.PIPE, check=True)
        start = len(reel.frames) * FRAME
        reel.add(shot.stdout, title=TITLES[name])
        for code, down, up in part.get("keys", ()):
            if down >= 0:
                reel.key(code, start + down, start + up)
        for i in range(lasts // FRAME):
            t = i * FRAME
            rx, ry, rz = pose(t)
            # In from the back of the card and out to it.
            ry += -180 * (1 - half(t / (FLIP / 2))) + 180 * (1 - half((lasts - t) / (FLIP / 2)))
            # Further off while it turns, so that it stays in the picture.
            over, off = math.radians(ry), part.get("off", lambda t: 0)(t)
            away, up = 228 + 115 * abs(math.sin(over / 2)) + off, 6 * math.sin(over) ** 2 - 3.2 + off / 9
            reel.frames[start // FRAME + i].update(
                pose=[round(a, 4) for a in (rx, ry, rz)],
                view={"turn": 0, "rise": LEAN, "away": round(away, 4), "at": [0, round(up, 4), 0]})
    # The first picture is the one that stands still, so it is not the back of the device.
    reel.frames = reel.frames[FIRST:] + reel.frames[:FIRST]
    reel.save()


def half(x):
    """The second half of a turn: fast at 0, at rest from 1."""
    x = min(max(x, 0), 1)
    return 1 - (1 - x) ** 1.9


# --- The films ---


def webp(folder, drawn, out):
    """Needs Pillow and webpmux. While the picture moves, every frame is whole, and as each is gone at
    once it gets fewer bytes. While it rests, a frame has only the squares that changed. img2webp
    leaves squares of older frames where they are nearly the same, and the shadows break up."""
    from PIL import Image, ImageChops

    frames = json.loads((Path(folder) / "reel.json").read_text())
    shown, moved, parts = None, True, []  # What is on screen, and [picture, time, x, y, over the last one].
    with tempfile.TemporaryDirectory() as room:
        for i, f in enumerate(frames):
            image = Image.open(Path(drawn) / f"{i:04d}.png").convert("RGB")
            moves = any(f.get(k) != frames[i - 1].get(k) for k in ("pose", "view"))
            whole = moves or moved
            squares = None
            if shown:
                r, g, b = ImageChops.difference(image, shown).split()
                most = ImageChops.lighter(ImageChops.lighter(r, g), b).point(lambda v: 255 if v > 4 else 0)
                size = [-(-n // 8) for n in image.size]
                squares = Image.new("L", (size[0] * 8, size[1] * 8))
                squares.paste(most)
                squares = squares.reduce(8).point(lambda v: 255 if v else 0).resize(squares.size, Image.NEAREST)
                squares = squares.crop((0, 0, *image.size))
            moved = moves
            box = squares.getbbox() if shown else (0, 0, *image.size)
            if not box:
                parts[-1][1] += FRAME
                continue
            name = f"{room}/{i}.webp"
            piece = image.crop(box)
            if whole:
                shown = image
            else:
                piece.putalpha(squares.crop(box))
                shown.paste(image, mask=squares)
            piece.save(name, quality=QUICK if moves else CALM, method=6)
            parts.append([name, FRAME, *box[:2], not whole])
        args = [a for name, time, x, y, over in parts
                for a in ("-frame", name, f"+{time}+{x}+{y}+0{'+b' if over else '-b'}")]
        subprocess.run(["webpmux", *args, "-loop", "0", "-bgcolor", "255,0,0,0", "-o", str(out)], check=True)
    print(f"{out}: {len(parts)} frames, {Path(out).stat().st_size} bytes")


# --- The pictures in the README ---

SCREENS = {"home": "home-music", "weather": "home-weather-en", "launcher": "launcher-color", "store": "store-catalogue-en",
           "emulators": "emulators-nes-en", "settings": "settings-en"}
APPS = {"weather": "en-winter", "clock": "world", "notes": "weekend", "calculator": "tape", "snake": "glance",
        "calendar": "month-en", "reader": "en-page", "paint": "draw", "spectrum": "bars", "gameboy": "flux-run",
        "metronome": "six-eight-one", "qr": "link"}


def pictures(folder):
    for part, files in (("screens", {k: f"tests/screens/{v}.png" for k, v in SCREENS.items()}),
                        ("apps", {k: f"apps/{k}/pictures/{v}.png" for k, v in APPS.items()})):
        to = Path(folder) / part
        to.mkdir(parents=True, exist_ok=True)
        for name, source in files.items():
            png(to / f"{name}.png", cover.read((ROOT / source).read_bytes())[2], 3)


WHAT = {"system": (system, 1), "apps": (apps, 1), "webp": (webp, 3), "pictures": (pictures, 1)}

if __name__ == "__main__":
    what, wants = WHAT.get(sys.argv[1] if sys.argv[1:] else "", (None, 0))
    if not what or len(sys.argv) != 2 + wants:
        sys.exit(__doc__)
    what(*sys.argv[2:])
