"""Draws a Cardputer ADV with a SumiOS screen on it. Runs inside Blender 5:

    blender -b --factory-startup --python-exit-code 1 -P tools/render/cardputer.py -- \\
        --model Cardputer-Adv.stl --fonts FOLDER --screen screen.png --out picture.png
    ... --reel FOLDER --out FOLDER     one picture per frame of a recording made by reel.py

The case is M5Stack's own model. It has no display, screws, USB socket or printing, so those are
made here. One unit is a millimetre: x runs right, y up along the front, z out of it."""

import argparse
import json
import math
import shutil
import sys
from pathlib import Path

import bmesh
import bpy
from mathutils import Matrix, Vector

PITCH, FIRST = 5.8, -37.7  # The columns of keys.
ROWS = (0.0, -7.5, -15.0, -22.5)
STRIPS = (3.65, -3.72, -11.22, -18.72)  # The middle of the printed strip above each row.
INK, ORANGE, BLUE, GREEN, GREY, CYAN = "#141414", "#ff5f2b", "#2f68a8", "#2fcb93", "#cfcfcf", "#17b9f2"
LABEL = "#ececec"

args = argparse.ArgumentParser()
args.add_argument("--model", required=True)
args.add_argument("--fonts", required=True)
args.add_argument("--screen")
args.add_argument("--reel")
args.add_argument("--out", required=True)
args.add_argument("--width", type=int, default=1600)
args.add_argument("--height", type=int, default=1000)
args.add_argument("--samples", type=int, default=128)
args.add_argument("--view", default="hero", help="hero, front, stamp, flat or back")
args.add_argument("--clear", action="store_true", help="no background")
args.add_argument("--only", help="frames of the reel, first:last:step")
args = args.parse_args(sys.argv[sys.argv.index("--") + 1:])
reel = json.loads((Path(args.reel) / "reel.json").read_text()) if args.reel else []
held = bool(reel and "pose" in reel[0])  # In the air instead of on a table.

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene


def linear(colour):
    out = []
    for i in (1, 3, 5):
        c = int(colour[i:i + 2], 16) / 255
        out.append(c / 12.92 if c <= .04045 else ((c + .055) / 1.055) ** 2.4)
    return (*out, 1)


def material(name, colour, rough=.5, metal=0.0, bevel=0.0, grain=0.0, coat=0.0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nodes, links = m.node_tree.nodes, m.node_tree.links
    p = nodes["Principled BSDF"]
    p.inputs["Base Color"].default_value = linear(colour)
    p.inputs["Roughness"].default_value = rough
    p.inputs["Metallic"].default_value = metal
    p.inputs["Coat Weight"].default_value = coat
    normal = None
    if bevel:
        b = nodes.new("ShaderNodeBevel")
        b.samples, b.inputs["Radius"].default_value = 6, bevel
        normal = b.outputs[0]
    if grain:
        n, bump = nodes.new("ShaderNodeTexNoise"), nodes.new("ShaderNodeBump")
        where = nodes.new("ShaderNodeTexCoord")
        n.inputs["Scale"].default_value = 9
        bump.inputs["Strength"].default_value = grain
        bump.inputs["Distance"].default_value = .02
        links.new(where.outputs["Object"], n.inputs["Vector"])
        links.new(n.outputs[0], bump.inputs["Height"])
        if normal:
            links.new(normal, bump.inputs["Normal"])
        normal = bump.outputs[0]
    if normal:
        links.new(normal, p.inputs["Normal"])
    return m


paints = {}


def paint(colour):
    if colour not in paints:
        paints[colour] = material("paint " + colour, colour, .55)
    return paints[colour]


def add(name, data, mat):
    o = bpy.data.objects.new(name, data)
    data.materials.append(mat)
    scene.collection.objects.link(o)
    return o


# --- The case ---

bpy.ops.wm.stl_import(filepath=args.model)
whole = bpy.context.object
bpy.ops.object.mode_set(mode="EDIT")
bpy.ops.mesh.select_all(action="SELECT")
bpy.ops.mesh.remove_doubles(threshold=.0005)
bpy.ops.mesh.separate(type="LOOSE")
bpy.ops.object.mode_set(mode="OBJECT")

CASE = {
    "top": material("top", "#c9c9ca", .48, bevel=.12, grain=.25),
    "bottom": material("bottom", "#58595d", .5, bevel=.15, grain=.25),
    "keys": material("keys", "#161617", .42, bevel=.12),
    "stamp": material("stamp", "#0c0c0d", .4, bevel=.08),
    "part": material("part", "#1b1b1c", .5),
}
keys = None
for o in list(bpy.data.objects):
    me = o.data
    me.transform(Matrix(((0, 1, 0, 0), (-1, 0, 0, 0), (0, 0, 1, 0), (0, 0, 0, 1))))
    low = [min(v.co[a] for v in me.vertices) for a in range(3)]
    high = [max(v.co[a] for v in me.vertices) for a in range(3)]
    if low[0] > 50:  # The same parts again, lying beside the whole.
        bpy.data.objects.remove(o)
        continue
    width = high[0] - low[0]
    what = ("bottom" if low[2] < -8 else "top" if width > 83 else "keys" if width > 79
            else "stamp" if high[2] > 10.6 and width > 20 else "part")
    o.name = what
    me.materials.clear()
    me.materials.append(CASE[what])
    if what == "keys":
        keys = o

# --- Flat shapes and texts ---


def flat(name, points, z, colour, thick=0.0):
    bm = bmesh.new()
    face = bm.faces.new([bm.verts.new((x, y, z)) for x, y in points])
    if face.normal.z < 0:
        bmesh.ops.reverse_faces(bm, faces=[face])
    if thick:
        bmesh.ops.solidify(bm, geom=[face], thickness=thick)
    bmesh.ops.triangulate(bm, faces=bm.faces[:])
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    return add(name, me, paint(colour) if isinstance(colour, str) else colour)


def rounded(x0, y0, x1, y1, r, steps=8):
    out = []
    for cx, cy, a in ((x1 - r, y1 - r, 0), (x0 + r, y1 - r, 90), (x0 + r, y0 + r, 180), (x1 - r, y0 + r, 270)):
        for i in range(steps + 1):
            t = math.radians(a + 90 * i / steps)
            out.append((cx + r * math.cos(t), cy + r * math.sin(t)))
    return out


def ring(cx, cy, r, steps=40):
    return [(cx + r * math.cos(2 * math.pi * i / steps), cy + r * math.sin(2 * math.pi * i / steps))
            for i in range(steps)]


fonts = {p.stem: bpy.data.fonts.load(str(p)) for p in sorted(Path(args.fonts).glob("*.ttf"))}


def text(says, x, y, size, z, colour=INK, weight="SemiBold", turn=0, width=None, align="CENTER"):
    """Its middle, or its start with LEFT, is at x, y on the base line."""
    c = bpy.data.curves.new("text", "FONT")
    c.body, c.size, c.font, c.align_x = says, size, fonts["Montserrat-" + weight], align
    c.resolution_u = 6
    o = add("text", c, paint(colour))
    o.location, o.rotation_euler = (x, y, z), (0, 0, math.radians(turn))
    if width:
        bpy.context.view_layer.update()
        o.scale.x = width / max(o.dimensions.x, .01)
    return o


# --- The strips above the keys ---

PLATE, BLOCK, PRINT = 6.83, 6.845, 6.86
for y in STRIPS:
    flat("strip", rounded(-40.55, y - 1.85, 40.6, y + 1.85, .45), PLATE, LABEL)


def at(column):
    return FIRST + PITCH * column


def block(column, row, colour, x0=-2.4, x1=2.4):
    y = STRIPS[row]
    flat("block", [(at(column) + x0, y - 1.84), (at(column) + x1, y - 1.84),
                   (at(column) + x1, y + 1.84), (at(column) + x0, y + 1.84)], BLOCK, colour)


def legend(column, row, says, over="", colour=INK, size=2.85, dy=-.98, shift=0.0):
    text(says, at(column) + shift, STRIPS[row] + dy, size, PRINT, colour, "Bold")
    if over:
        text(over, at(column) + 1.75, STRIPS[row] + .05, 2.1, PRINT, BLUE, "Bold")


def shape(column, row, points, colour, z=PRINT):
    flat("shape", [(at(column) + x, STRIPS[row] + y) for x, y in points], z, colour)


for i, (low, high) in enumerate(zip("1234567890", "!@#$%^&*()")):
    legend(i + 1, 0, low, high)
shape(0, 0, [(-2.3, 1.84), (2.4, 1.84), (2.4, .75), (-2.3, -.15)], ORANGE, BLOCK)
text("esc", at(0) - .35, STRIPS[0] + .62, 1.5, PRINT, "#ffffff", "Bold")
shape(0, 0, [(-.95, -.35), (-.2, -.35), (.5, -1.05), (-.1, -1.05)], INK)
text("~", at(0) + 1.4, STRIPS[0] - 1.15, 2.2, PRINT, BLUE, "Bold")
legend(11, 0, "_", "-", shift=-.1)
legend(12, 0, "=", "+", shift=-.2)
block(13, 0, INK)
shape(13, 0, [(-2.4, 1.84), (2.4, 1.84), (2.4, -.75)], ORANGE, BLOCK + .005)
text("del", at(13) + 1.05, STRIPS[0] + .5, 1.45, PRINT, "#ffffff", "Bold")
ARROW = [(-2.1, -.55), (-1.0, .45), (-1.0, -.1), (.35, -.1), (.35, -1.0), (-1.0, -1.0), (-1.0, -1.55)]
shape(13, 0, ARROW, "#ffffff")

block(0, 1, GREY)
legend(0, 1, "tab", size=1.95, dy=-.56)
for i, c in enumerate("QWERTYUIOP"):
    legend(i + 1, 1, c)
legend(11, 1, "[", "{")
legend(12, 1, "]", "}")
legend(13, 1, "\\", "|")

block(0, 2, ORANGE)
legend(0, 2, "fn", colour="#ffffff", size=2.3, dy=-.7)
block(1, 2, BLUE)
legend(1, 2, "Aa", colour="#ffffff", size=2.2, dy=-.76)
for i, c in enumerate("ASDFGHJKL"):
    legend(i + 2, 2, c)
shape(11, 2, [(-1.95, -1.5), (1.95, -1.5), (0, .8)], ORANGE, BLOCK)
legend(11, 2, ";", ":", dy=-.7)
legend(12, 2, "'", '"', dy=-1.1)
block(13, 2, INK)
text("ok", at(13) - 1.0, STRIPS[2] + .45, 1.35, PRINT, "#ffffff", "Bold")
shape(13, 2, [(-1.0, -.85), (0, .1), (0, -.45), (1.2, -.45), (1.2, .6), (1.85, .6), (1.85, -1.2),
              (0, -1.2), (0, -1.75)], "#ffffff")

block(0, 3, GREY)
legend(0, 3, "ctrl", size=1.95, dy=-.56)
block(1, 3, GREEN)
legend(1, 3, "opt", size=1.95, dy=-.5)
block(2, 3, GREY)
legend(2, 3, "alt", size=1.95, dy=-.56)
for i, c in enumerate("ZXCVBNM"):
    legend(i + 3, 3, c)
shape(10, 3, [(-1.3, 0), (.9, 1.35), (.9, -1.35)], ORANGE, BLOCK)
legend(10, 3, ",", "<", dy=-.45, shift=.2)
shape(11, 3, [(-1.9, .9), (1.9, .9), (0, -1.35)], ORANGE, BLOCK)
legend(11, 3, ".", ">", dy=-.6)
shape(12, 3, [(-.9, 1.35), (1.3, 0), (-.9, -1.35)], ORANGE, BLOCK)
legend(12, 3, "/", "?", dy=-.95, shift=-.4)
shape(13, 3, [(-1.65, -.1), (-1.2, -.1), (-1.2, -.65), (1.2, -.65), (1.2, -.1), (1.65, -.1),
              (1.65, -1.1), (-1.65, -1.1)], INK)

# --- The label beside the screen ---

SCREWS = ((-29.0, 9.0), (12.5, 9.0))
plate = []
for x, y in rounded(-40.35, 10.25, -22.85, 25.4, .8):
    plate.append((x, y))
low = [p for p in plate if p[1] < 10.3]
cut = []
for i in range(25):  # Around the screw, from right to left as the outline runs along the bottom.
    a = math.radians(24 + 132 * i / 24)
    cut.append((SCREWS[0][0] - 3.1 * math.cos(a), SCREWS[0][1] + 3.1 * math.sin(a)))
cut = [p for p in cut if p[1] > 10.25]
left = max(i for i, p in enumerate(plate) if p[1] <= 10.2501 and p[0] < SCREWS[0][0])
plate = plate[:left + 1] + cut + plate[left + 1:]
flat("label", plate, 10.43, LABEL)
text("CARDPUTER", -31.65, 21.75, 2.1, 10.45, INK, "Regular", width=14.2)
text("ADV", -31.65, 16.45, 5.7, 10.45, INK, "Bold", width=13.6)
for sx in (-1, 1):
    for sy in (-1, 1):
        cx, cy = -31.7 + sx * 8.3, 20.15 + sy * 4.7
        flat("corner", [(cx, cy), (cx - sx * 1.2, cy), (cx - sx * 1.2, cy - sy * .38),
                        (cx - sx * .38, cy - sy * .38), (cx - sx * .38, cy - sy * 1.2), (cx, cy - sy * 1.2)],
             10.45, CYAN)
MIC = -33.45
flat("mic", rounded(MIC - .6, 12.6, MIC + .6, 14.75, .59), 10.46, ORANGE)
arc = [(MIC + 1.25 * math.cos(math.radians(a)), 13.05 + 1.25 * math.sin(math.radians(a))) for a in range(180, 361, 12)]
arc += [(MIC + .95 * math.cos(math.radians(a)), 13.05 + .95 * math.sin(math.radians(a))) for a in range(360, 179, -12)]
flat("mic", arc, 10.45, INK)
flat("mic", [(MIC - .16, 11.95), (MIC + .16, 11.95), (MIC + .16, 11.35), (MIC - .16, 11.35)], 10.45, INK)
flat("mic", [(MIC - .7, 11.4), (MIC + .7, 11.4), (MIC + .7, 11.1), (MIC - .7, 11.1)], 10.45, INK)

# --- The stickers ---

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import labels  # noqa: E402

labels.front(add, paint, fonts)
labels.back(add, paint, fonts, ((775, 472), (1815, 474)))

# --- Screws, the USB socket, the display ---

steel = material("steel", "#e3e4e6", .3, 1, bevel=.06)
dark = material("dark", "#050505", .6)


def prism(name, points, z0, z1, mat, hole=None):
    bm = bmesh.new()
    n = len(points)
    under, over = ([bm.verts.new((x, y, z)) for x, y in points] for z in (z0, z1))
    for i in range(n):
        bm.faces.new((under[i], under[(i + 1) % n], over[(i + 1) % n], over[i]))
    if hole:
        rim = [bm.verts.new((x, y, z1)) for x, y in hole[0]]
        deep = [bm.verts.new((x, y, z1 - hole[1])) for x, y in hole[0]]
        for i in range(n):
            j = (i + 1) % n
            bm.faces.new((over[i], over[j], rim[j], rim[i]))
            bm.faces.new((rim[i], rim[j], deep[j], deep[i]))
        bm.faces.new(deep)
    else:
        bm.faces.new(over)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    return add(name, me, mat)


def hexagon(cx, cy, r, steps):
    """As many points as a ring, so that both can be joined."""
    out = []
    for i in range(steps):
        a = 2 * math.pi * i / steps
        k = (a + math.pi / 6) % (math.pi / 3) - math.pi / 6
        out.append((cx + r * math.cos(math.pi / 6) / math.cos(k) * math.cos(a),
                    cy + r * math.cos(math.pi / 6) / math.cos(k) * math.sin(a)))
    return out


for x, y in SCREWS:
    prism("screw", ring(x, y, 1.82, 48), 8.6, 10.35, steel, (hexagon(x, y, 1.05, 48), 1.0))
    flat("screw hole", ring(x, y, .9), 9.37, dark)

over = Matrix.Rotation(math.pi, 4, "Y")
for x in (-12.56, 29.37):
    flat("screw", ring(x, 9.2, 2.15), 7.02, dark).matrix_world = over
    prism("screw", ring(x, 9.2, 1.55, 48), 7.0, 8.7, steel, (hexagon(x, 9.2, .8, 48), 1.0)).matrix_world = over
brass = material("brass", "#d9b368", .3, 1, bevel=.05)
for x in (-27.6, 27.9):
    prism("insert", ring(x, 22.6, 1.55, 48), 5.0, 6.2, brass, (ring(x, 22.6, .85, 48), 3.0)).matrix_world = over

usb = prism("usb", [(y, z) for y, z in rounded(-4.47, -1.63, 4.47, 1.63, 1.62)], 0, 9.5, steel,
            ([(y, z) for y, z in rounded(-4.17, -1.33, 4.17, 1.33, 1.32)], 6.5))
usb.matrix_world = Matrix(((0, 0, 1, 32.0), (1, 0, 0, 16.5), (0, 1, 0, 8.95), (0, 0, 0, 1)))
for y in (18.75, 17.65, 15.2, 14.1):
    flat("slot", rounded(39.75, y - .13, 40.85, y + .13, .12), 10.6, dark)
tongue = prism("tongue", rounded(-3.3, -.35, 3.3, .35, .1), 0, 8.2, dark)
tongue.matrix_world = usb.matrix_world

W, H, CX, CY = 24.4, 24.4 * 135 / 240, -8.72, 16.37
flat("glass", rounded(-21.2, 9.25, 3.72, 23.5, .3), 9.0, material("glass", "#020203", .12, coat=.3))
me = bpy.data.meshes.new("panel")
me.from_pydata([(CX - W / 2, CY - H / 2, 9.02), (CX + W / 2, CY - H / 2, 9.02), (CX + W / 2, CY + H / 2, 9.02),
                (CX - W / 2, CY + H / 2, 9.02)], [], [(0, 1, 2, 3)])
uv = me.uv_layers.new()
for i, p in enumerate(((0, 0), (1, 0), (1, 1), (0, 1))):
    uv.data[i].uv = p
lit = material("panel", "#000000", .14)
nodes, links = lit.node_tree.nodes, lit.node_tree.links
picture = nodes.new("ShaderNodeTexImage")
picture.interpolation = "Closest"  # Every pixel of the panel stays a square.
links.new(picture.outputs["Color"], nodes["Principled BSDF"].inputs["Emission Color"])
nodes["Principled BSDF"].inputs["Emission Strength"].default_value = 1.0
nodes["Principled BSDF"].inputs["Specular IOR Level"].default_value = .25
add("panel", me, lit)


def show(path):
    old = picture.image
    picture.image = bpy.data.images.load(str(path))
    if old:
        bpy.data.images.remove(old)


# --- Keys that go down ---

caps = {}
for v in keys.data.vertices:
    if v.co.z > 5.6:
        column = round((v.co.x - FIRST) / PITCH)
        row = min(range(4), key=lambda r: abs(ROWS[r] - v.co.y))
        caps.setdefault((column, row), []).append((v.index, v.co.z))


def press(down):
    for key, points in caps.items():
        depth = down.get(key, 0) * 1.1
        for i, z in points:
            keys.data.vertices[i].co.z = z - depth
    keys.data.update()


# --- Everything printed, as one mesh for each colour ---

bpy.context.view_layer.update()
seen, prints = bpy.context.evaluated_depsgraph_get(), {}
for o in list(scene.collection.objects):
    if o.type in ("MESH", "FONT", "CURVE") and o.data.materials and o.data.materials[0].name.startswith("paint "):
        me = bpy.data.meshes.new_from_object(o.evaluated_get(seen))
        me.transform(o.matrix_world)
        points, faces = prints.setdefault(o.data.materials[0], ([], []))
        first = len(points)
        points += [tuple(v.co) for v in me.vertices]
        faces += [[first + i for i in f.vertices] for f in me.polygons]
        bpy.data.meshes.remove(me)
        bpy.data.objects.remove(o)
for colour, (points, faces) in prints.items():
    me = bpy.data.meshes.new("print")
    me.from_pydata(points, [], faces)
    add("print", me, colour)

# --- Light and camera ---

world = bpy.data.worlds.new("world")
scene.world = world
world.use_nodes = True
world.node_tree.nodes["Background"].inputs[0].default_value = (0, 0, 0, 1)


device = bpy.data.collections.new("device")  # What the lights shine on. The floor stays black.
for o in scene.collection.objects:
    device.objects.link(o)


metal = bpy.data.collections.new("metal")
for o in scene.collection.objects:
    if o.name.startswith(("usb", "screw")):
        metal.objects.link(o)


def light(name, where, to, size, power, colour="#ffffff", on=device):
    a = bpy.data.lights.new(name, "AREA")
    a.shape, a.size, a.size_y, a.energy, a.color = "RECTANGLE", *size, power, linear(colour)[:3]
    o = bpy.data.objects.new(name, a)
    scene.collection.objects.link(o)
    o.location = where
    o.rotation_euler = (Vector(to) - Vector(where)).to_track_quat("-Z", "Y").to_euler()
    o.light_linking.receiver_collection = on


light("key", (-95, 120, 150), (0, 0, 0), (120, 70), 420000)
light("fill", (130, -90, 120), (0, 0, 0), (110, 90), 110000, "#eef3ff")
light("sky", (0, 40, 260), (0, 0, 0), (420, 420), 260000, on=metal)
light("rim left", (-150, 10, 12), (-20, 0, 0), (90, 26), 90000, "#dfe8ff")
light("rim right", (150, 60, 20), (20, 0, 0), (90, 26), 120000)
light("low", (0, -170, 6), (0, -20, 0), (170, 22), 90000)

if not args.clear and not held:
    floor = material("floor", "#08080a", .22)
    flat("floor", [(-900, -900), (900, -900), (900, 900), (-900, 900)], -9.05, floor)

camera = bpy.data.objects.new("camera", bpy.data.cameras.new("camera"))
scene.collection.objects.link(camera)
scene.camera = camera
camera.data.clip_end = 5000


def look(turn, rise, away, at=(0, 0, 0), lens=85, roll=0):
    """From `turn` degrees right of the front and `rise` degrees above the table."""
    a, b = math.radians(turn), math.radians(rise)
    d = Vector((math.sin(a) * math.cos(b), -math.cos(a) * math.cos(b), math.sin(b)))
    camera.location = Vector(at) + d * away
    right = Vector((math.cos(a), math.sin(a), 0))
    turned = Matrix((right, d.cross(right), d)).transposed()
    turned = turned @ Matrix.Rotation(math.radians(roll), 3, "Z")
    if camera.rotation_mode == "QUATERNION":
        camera.rotation_quaternion = turned.to_quaternion()
    else:
        camera.rotation_euler = turned.to_euler()
    camera.data.lens = lens


VIEWS = {
    "hero": dict(turn=-24, rise=46, away=285, at=(0, -1, -1)),
    "front": dict(turn=0, rise=64, away=236, at=(0, -.5, 0)),
    "stamp": dict(turn=0, rise=90, away=95, at=(27.8, 16.5, 10)),
    "flat": dict(turn=0, rise=90, away=250),
    "back": dict(turn=0, rise=90, away=250),
}
look(**VIEWS[args.view])

body = bpy.data.objects.new("body", None)  # What the case and everything on it hangs from.
scene.collection.objects.link(body)
for o in device.objects:
    o.parent = body
body.rotation_mode = "QUATERNION"


def pose(rx, ry, rz):
    """Tilted back, turned over like a card and rolled, in degrees."""
    x, y, z = (Matrix.Rotation(math.radians(a), 3, axis) for a, axis in ((rx, "X"), (ry, "Y"), (rz, "Z")))
    q = (y @ x @ z).to_quaternion()
    if q.dot(body.rotation_quaternion) < 0:  # The same place, by the short way.
        q.negate()
    body.rotation_quaternion = q


if args.view == "back":
    pose(0, 180, 0)

# The name under the device. It stays where it is while the device turns.
caption = bpy.data.curves.new("caption", "FONT")
caption.size, caption.align_x = 5, "CENTER"
ink = bpy.data.materials.new("caption")
ink.use_nodes = True
glow = ink.node_tree.nodes.new("ShaderNodeEmission")
ink.node_tree.links.new(glow.outputs[0], ink.node_tree.nodes["Material Output"].inputs[0])
if held:
    inter = next(Path(bpy.utils.resource_path("LOCAL")).rglob("Inter.woff2"))
    caption.font = bpy.data.fonts.load(str(inter))
    caption.materials.append(ink)
    o = bpy.data.objects.new("caption", caption)
    scene.collection.objects.link(o)
    o.parent, o.location = camera, (0, -31.6, -228)

scene.render.engine = "CYCLES"
scene.cycles.samples = args.samples
scene.cycles.use_denoising = True
scene.cycles.denoiser = "OPENIMAGEDENOISE"
scene.cycles.max_bounces = 6
scene.render.resolution_x, scene.render.resolution_y = args.width, args.height
scene.render.film_transparent = args.clear
scene.render.image_settings.file_format = "PNG"
scene.render.image_settings.color_mode = "RGBA" if args.clear else "RGB"
scene.view_settings.view_transform = "Standard"  # The colours of the panel as they are.
scene.render.use_persistent_data = True
prefs = bpy.context.preferences.addons["cycles"].preferences
prefs.compute_device_type = "METAL"
prefs.get_devices()
for d in prefs.devices:
    d.use = d.type != "CPU"
scene.cycles.device, scene.cycles.denoising_use_gpu = "GPU", True


def name(says, turned):
    """Gone while the back of the device shows."""
    caption.body = says
    glow.inputs["Strength"].default_value = min(max(1.6 - abs(turned) / 50, 0), 1)


if reel:
    # Everything that moves is laid out first, so that a fast turn can be blurred.
    bpy.context.preferences.edit.keyframe_new_interpolation_type = "LINEAR"
    camera.rotation_mode = "QUATERNION"
    for i in range(-1, len(reel) + 1):
        f = reel[i % len(reel)]
        look(**f["view"])
        pose(*f.get("pose", (0, 0, 0)))
        body.keyframe_insert("rotation_quaternion", frame=i)
        camera.keyframe_insert("rotation_quaternion", frame=i)
        camera.keyframe_insert("location", frame=i)
    scene.render.motion_blur_shutter = .35
    span = slice(*(int(n) if n else None for n in args.only.split(":"))) if args.only else slice(None)
    done = {}
    for i in range(len(reel))[span]:
        f, out = reel[i], Path(args.out) / f"{i:04d}.png"
        # Two frames are the same when all that is in them is, and the ones beside them do not move.
        moves = [[reel[j % len(reel)].get(k) for k in ("view", "pose")] for j in (i - 1, i, i + 1)]
        same = json.dumps([f["screen"], f["keys"], f.get("title"), moves])
        if same in done:
            shutil.copy(done[same], out)
            continue
        done[same] = out
        show(Path(args.reel) / f["screen"])
        press({tuple(k[:2]): k[2] for k in f["keys"]})
        scene.render.use_motion_blur = any(m != moves[1] for m in moves)
        if held:
            name(f["title"], f["pose"][1])
        scene.frame_set(i)
        scene.render.filepath = str(out)
        bpy.ops.render.render(write_still=True)
else:
    show(args.screen)
    scene.render.filepath = args.out
    bpy.ops.render.render(write_still=True)
