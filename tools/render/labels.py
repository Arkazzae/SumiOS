"""The two stickers of a Cardputer ADV, traced from M5Stack's photos: the Stamp-S3A on the front and
the wiring on the back.

Places are in the pixels of those photos, with u to the right and v down. A text fills the box it
has there, so it lands where it is printed even if the typeface is not quite the same."""

import math
from types import SimpleNamespace

import bmesh
import bpy
from mathutils import Matrix

DARK, RED, WHITE = "#2b2526", "#ee1c2e", "#fbfbfb"
GREEN, SKY, LIME, PERI, BRICK = "#2fd09a", "#19cbfd", "#c3cf1f", "#7f9dfb", "#d23206"
R = 1140  # Where the second half of the enlarged photo of the front begins.


def kit(put, paint, fonts, corner, scale, top, side, quarter):
    """Shapes and texts on a sticker. `corner` is the place of its pixel 0, 0 in millimetres, `scale`
    the pixels in one, `top` its height, `side` turns the front of the case to it and a text runs at
    `quarter` degrees."""
    def place(u, v):
        return corner[0] + u / scale, corner[1] - v / scale

    def add(name, data, mat):
        o = put(name, data, mat)
        o.matrix_world = side
        return o

    def flat(points, colour, level=1):
        bm = bmesh.new()
        face = bm.faces.new([bm.verts.new((*place(u, v), top + .006 * level)) for u, v in points])
        bm.normal_update()
        if face.normal.z < 0:
            bmesh.ops.reverse_faces(bm, faces=[face])
        bmesh.ops.triangulate(bm, faces=bm.faces[:])
        me = bpy.data.meshes.new("sticker")
        bm.to_mesh(me)
        bm.free()
        return add("sticker", me, paint(colour))

    def many(quads, colour, level):
        bm = bmesh.new()
        for i, q in enumerate(quads):  # Each a hair higher, or two that cross show spots.
            f = bm.faces.new([bm.verts.new((*place(u, v), top + .006 * level + .0004 * (i % 8))) for u, v in q])
            f.normal_update()
            if f.normal.z < 0:
                f.normal_flip()
        me = bpy.data.meshes.new("sticker")
        bm.to_mesh(me)
        bm.free()
        return add("sticker", me, paint(colour))

    def ring(u, v, r, colour, level=1):
        flat([(u + r * math.cos(math.tau * i / 48), v + r * math.sin(math.tau * i / 48)) for i in range(48)],
             colour, level)

    def box(u0, v0, u1, v1, colour, level=1, r=0):
        if not r:
            return flat([(u0, v0), (u1, v0), (u1, v1), (u0, v1)], colour, level)
        r = min(r, (u1 - u0) / 2 - .01, (v1 - v0) / 2 - .01)
        out = []
        for cu, cv, a in ((u1 - r, v1 - r, 0), (u0 + r, v1 - r, 90), (u0 + r, v0 + r, 180), (u1 - r, v0 + r, 270)):
            out += [(cu + r * math.cos(math.radians(a + 9 * i)), cv + r * math.sin(math.radians(a + 9 * i)))
                    for i in range(11)]
        flat(out, colour, level)

    def pill(u0, v0, u1, v1, colour, level=1):
        box(u0, v0, u1, v1, colour, level, 1e9)

    def arc(u, v, r0, r1, a0, a1, colour, level=1, inside=None):
        """Degrees run clockwise from the right, as v runs down. `inside` is a circle that cuts it."""
        n, m = max(6, int(abs(a1 - a0) / 5)), 1 if not inside else 5
        quads = []
        for i in range(n):
            for k in range(m):
                q = []
                for a, r in ((i, k), (i + 1, k), (i + 1, k + 1), (i, k + 1)):
                    t = math.radians(a0 + (a1 - a0) * a / n)
                    q.append((u + (r0 + (r1 - r0) * r / m) * math.cos(t), v + (r0 + (r1 - r0) * r / m) * math.sin(t)))
                if inside:
                    cu, cv, cr = inside
                    if any(math.hypot(x - cu, y - cv) > cr for x, y in q):
                        continue
                quads.append(q)
        many(quads, colour, level)

    def line(points, width, colour, level=1, dash=None, close=False):
        if close:
            points = points + points[:1]
        quads, left, on = [], dash[0] if dash else 1e9, True
        for (u0, v0), (u1, v1) in zip(points, points[1:]):
            length = math.hypot(u1 - u0, v1 - v0)
            if not length:
                continue
            du, dv = (u1 - u0) / length, (v1 - v0) / length
            done, over = 0, 0 if dash else width * .3
            while done < length:
                step = min(left, length - done)
                if on:
                    a, b, h = done - over, done + step + over, width / 2
                    quads.append([(u0 + du * a - dv * h, v0 + dv * a + du * h), (u0 + du * b - dv * h, v0 + dv * b + du * h),
                                  (u0 + du * b + dv * h, v0 + dv * b - du * h), (u0 + du * a + dv * h, v0 + dv * a - du * h)])
                done += step
                left -= step
                if left <= 1e-6:
                    on = not on
                    left = dash[0] if on else dash[1]
        many(quads, colour, level)

    def says(text, u0, v0, u1, v1, colour=DARK, font="Barlow-Medium", turn=quarter, level=3):
        """Fills the box. Aslant it gives the middle, the length and the height."""
        c = bpy.data.curves.new("print", "FONT")
        c.body, c.size, c.font, c.resolution_u = text, 1, fonts[font], 4
        o = put("print", c, paint(colour))
        bpy.context.view_layer.update()
        x0, y0 = (min(p[i] for p in o.bound_box) for i in (0, 1))
        x1, y1 = (max(p[i] for p in o.bound_box) for i in (0, 1))
        if turn % 90:
            (u, v), length, height = (u0, v0), u1, v1
        else:
            u, v = (u0 + u1) / 2, (v0 + v1) / 2
            length, height = (v1 - v0, u1 - u0) if turn % 180 else (u1 - u0, v1 - v0)
        x, y = place(u, v)
        o.matrix_world = (side @ Matrix.Translation((x, y, top + .006 * level)) @ Matrix.Rotation(math.radians(turn), 4, "Z")
                          @ Matrix.Diagonal((length / scale / (x1 - x0), height / scale / (y1 - y0), 1, 1))
                          @ Matrix.Translation((-(x0 + x1) / 2, -(y0 + y1) / 2, 0)))

    def number(text, u, v, colour, ink=DARK, r=69, level=2, font="Barlow-SemiBold"):
        ring(u, v, r, colour, level)
        w = {"1": 24, "7": 31, "0": 31}.get(text, 28) if len(text) == 1 else 51
        says(text, u - 41, v - w, u + 41, v + w, ink, font, level=level + 1)

    return SimpleNamespace(**locals())


def front(put, paint, fonts):
    k = kit(put, paint, fonts, (15.8 + 17 / 103.1, 25.47 - 20 / 103.1), 103.1, 10.70, Matrix(), 90)
    flat, ring, box, pill, arc, line, says, number = (
        k.flat, k.ring, k.box, k.pill, k.arc, k.line, k.says, k.number)

    # The paper, with its corners cut.
    flat([(180, 45), (R + 1165, 45), (R + 1268, 150), (R + 1268, 1668), (R + 1168, 1772), (175, 1772), (75, 1665),
          (75, 150)], "#e6e8ea", 0)

    # The name, in a dashed frame.
    grey, thin = "#8f9296", (15, 12)
    line([(215, 75), (585, 75), (612, 87), (622, 115), (622, 1375), (612, 1401), (585, 1413), (160, 1413),
          (134, 1401), (125, 1375), (125, 680)], 6, grey, 1, thin)
    says("STAMP", 155, 695, 310, 1365, font="Montserrat-Regular")
    says("S3A", 165, 105, 398, 678, RED, "Montserrat-Bold")
    says("ESP32", 343, 738, 440, 1070, "#c8424a", "Barlow-Regular")
    says("S3FN8", 465, 722, 598, 1083, "#0d9ff0", "Barlow-Bold")
    says("3D-ANT", 450, 135, 580, 680, font="Barlow-Regular")
    box(340, 1122, 598, 1378, "#d93a0b", 1, 26)
    globe = (465, 1252, 96)
    for r0, r1 in ((0, 24), (48, 76), (96, 123), (143, 166)):
        arc(522, 1306, r0, r1, 150, 300, WHITE, 2, globe)
    arc(465, 1252, 86, 96, 20, 150, WHITE, 2)

    # Who made it and what it passed.
    blue = "#1c86d6"
    line([(838, 332), (692, 332), (778, 280), (692, 228), (838, 228)], 21, blue, 2)
    line([(692, 90), (692, 190), (750, 190), (750, 130), (768, 104), (806, 104), (826, 130), (826, 202)], 21, blue, 2)
    says("ST", 850, 242, 898, 342, font="Montserrat-Bold")
    says("V", 850, 188, 898, 245, font="Montserrat-Bold", turn=270)
    says("CK", 850, 90, 898, 188, font="Montserrat-Bold")
    says("Model Name: M5Cardputer", 668, 512, 728, 1368)
    says("FCC ID:2AN3WM5CARDPUTER", 748, 380, 795, 1368)
    says("219-249271", 893, 402, 962, 920)
    line([(866, 974), (986, 974), (986, 1101), (866, 1101)], 9, "#6d6d6d", 1, close=True)
    says("R", 895, 1012, 958, 1060, "#5a5a5a", "Barlow-Regular")
    arc(925, 1238, 99, 109, 0, 360, DARK)
    line([(893, 1140), (916, 1212), (882, 1204), (906, 1340)], 9, DARK)
    line([(944, 1175), (944, 1290)], 10, DARK)
    line([(972, 1175), (972, 1290)], 10, DARK)
    line([(972, 1232), (1024, 1232)], 10, DARK)
    line([(1040, 1366), (1310, 1110)], 6, DARK)
    line([(1040, 1096), (1310, 1366)], 6, DARK)
    line([(1098, 1172), (1098, 1284), (1282, 1262), (1282, 1196)], 7, DARK, close=True)
    line([(1068, 1164), (1068, 1292), (1098, 1300), (1098, 1156)], 9, DARK, close=True)
    box(1120, 1206, 1140, 1256, DARK)
    arc(1272, 1186, 8, 22, 0, 360, DARK)
    box(R + 228, 1122, R + 279, 1346, "#050505")

    # The button.
    box(1034, 350, 1312, 1048, "#053d3c", 1, 138)
    ring(1175, 480, 103, "#ff5f2b", 2)
    says("0", 1100, 440, 1248, 520, "#fbe9df", "Barlow-Regular")
    says("BTN", 1065, 625, 1172, 965, WHITE, "Montserrat-Bold")
    says("DOWNLOAD", 1192, 622, 1235, 970, "#dcdc00", "Barlow-SemiBold")
    says("MODE", 1248, 712, 1290, 880, "#dcdc00", "Barlow-SemiBold")

    # FCC and CE.
    ink = "#3a3232"
    box(R + 228, 1046, R + 440, 1082, ink)
    box(R + 228, 966, R + 262, 1046, ink)
    box(R + 318, 985, R + 354, 1046, ink)
    arc(R + 337, 893, 68, 103, -42, 222, ink)
    arc(R + 337, 893, 30, 51, -42, 222, ink)
    for v in (652, 467):
        arc(R + 332, v, 78, 108, 0, 180, ink)
    box(R + 318, 490, R + 346, 552, ink, 2)
    for text, u0, v0, u1, v1 in (("M5Stack", 318, 1135, 360, 1355), ("Technology", 375, 1100, 430, 1390),
                                 ("Co., Ltd", 432, 1148, 482, 1350)):
        says(text, R + u0, v0, R + u1, v1, "#5c5a5c", "Barlow-Regular")

    # USB.
    says("USB", R + 492, 862, R + 652, 1342, font="Montserrat-Bold")
    says("D-:G19", R + 498, 492, R + 580, 820)
    says("D+:G20", R + 600, 485, R + 685, 820)
    pill(R + 670, 848, R + 775, 1360, "#f0077f")
    says("OTG/SERIAL", R + 695, 880, R + 750, 1330, WHITE)

    # The display's connector, printed upside down.
    dots = (9, 14)
    line([(R + 1258, 475), (R + 775, 475), (R + 740, 490), (R + 725, 525), (R + 725, 835)], 8, "#55585c", 1, dots)
    line([(R + 785, 1351), (R + 1258, 1351)], 8, "#55585c", 1, dots)
    navy, purple, leaf, fire = "#3b78b0", "#a03593", "#3fa173", "#e0481a"
    for text, u, v, colour in (("12-G37/CS", 805, 512, navy), ("11-3V3", 920, 582, fire), ("10-G36/SCK", 762, 652, navy),
                               ("9-G35/DAT", 792, 735, navy), ("8-G34/RS", 840, 812, navy), ("7-G33/RST", 805, 895, navy),
                               ("6-GND", 930, 965, DARK), ("5-BL-G38", 850, 1032, purple), ("4-G16", 950, 1095, leaf),
                               ("3-G17", 955, 1158, leaf), ("2-G18", 950, 1225, leaf), ("1-5V", 1000, 1288, fire)):
        says(text, R + u, v, R + 1140, v + 48, colour, turn=180)
    says("BACKSIDE", R + 868, 1196, 318, 50, navy, turn=123.7)
    box(R + 1155, 490, R + 1257, 1086, "#ff9b98")
    box(R + 1155, 1086, R + 1257, 1336, "#ffcfcc")
    says("LCD.PORT", R + 1178, 605, R + 1230, 985, font="Barlow-SemiBold")
    says("Ext.", R + 1178, 1140, R + 1230, 1285, font="Barlow-SemiBold")

    # The pins along the lower edge.
    faint = "#5f8cc4"
    line([(195, 1585), (195, 1485), (203, 1458), (228, 1444), (625, 1444)], 5, faint, 1, thin)
    line([(R + 80, 1444), (R + 180, 1444), (R + 205, 1458), (R + 222, 1484)], 5, faint, 1, thin)
    says("GPIO+ADC", 650, 1403, 1192, 1465, font="Montserrat-SemiBold", turn=180)
    for i, (u, v) in enumerate(((208, 1680), (333, 1557), (467, 1680), (592, 1557), (722, 1682), (850, 1557), (980, 1682),
                                (1110, 1557), (R + 100, 1682), (R + 210, 1570)), 1):
        if i % 2 == 0:
            pill(u - 32, 1580, u + 32, 1738, "#d3d6da")
        number(str(i), u, v, SKY)
    pill(R + 297, 1492, R + 421, 1753, ink)
    says("GND", R + 326, 1530, R + 393, 1714, WHITE, "Montserrat-Bold")
    pill(R + 552, 1492, R + 681, 1753, BRICK)
    says("5V", R + 580, 1565, R + 655, 1682, WHITE, "Montserrat-Bold")
    for text, u in (("11", 490), ("12", 748), ("14", 1005)):
        number(text, R + u, 1448, GREEN)
        says("GPIO", R + u - 25, 1530, R + u + 22, 1705, font="Montserrat-SemiBold")
    box(R + 822, 1365, R + 915, 1682, "#f3d36a")
    says("SDA", R + 850, 1430, R + 898, 1578, font="Montserrat-SemiBold")
    number("13", R + 873, 1682, "#ffd11a")
    pill(R + 1090, 1372, R + 1174, 1690, "#f1f2f4")
    says("SCL", R + 1112, 1440, R + 1158, 1570, font="Montserrat-SemiBold")
    number("15", R + 1132, 1685, "#b9babb", r=66)

    # The pins along the upper edge.
    pill(916, 60, 1041, 300, BRICK)
    says("3V3", 942, 92, 1018, 265, WHITE, "Barlow-Bold")
    number("46", 1112, 277, GREEN)
    says("GP", 1090, 100, 1138, 192, font="Montserrat-SemiBold")
    number("43", R + 105, 133, PERI, WHITE)
    says("U0", R + 62, 225, R + 97, 298, font="Barlow-SemiBold")
    says("Tx", R + 108, 225, R + 143, 280, font="Barlow-SemiBold")
    number("42", R + 230, 328, LIME)
    says("MMS", R + 205, 110, R + 250, 240, font="Barlow-SemiBold")
    pill(R + 322, 133, R + 408, 432, "#f1f2f4")
    says("U0Rx", R + 340, 222, R + 385, 408, font="Barlow-SemiBold")
    number("44", R + 365, 133, PERI, WHITE)
    number("41", R + 490, 368, LIME)
    says("MDI", R + 470, 140, R + 515, 270, font="Barlow-SemiBold")
    pill(R + 575, 100, R + 665, 402, "#ee8bfa")
    says("RST", R + 598, 230, R + 645, 355, "#3b1040", "Barlow-SemiBold")
    number("EN", R + 620, 133, "#8c0a9c", WHITE, font="Barlow-Bold")
    number("40", R + 748, 365, LIME)
    says("MDO", R + 725, 110, R + 770, 272, font="Barlow-SemiBold")
    pill(R + 828, 100, R + 925, 452, "#f8a3a8")
    says("GPIO", R + 852, 225, R + 900, 400, font="Barlow-SemiBold")
    number("0", R + 875, 133, "#ff5f2b", WHITE)
    number("39", R + 1035, 150, LIME)
    says("G21", R + 952, 262, R + 1015, 398)
    box(R + 1030, 215, R + 1098, 438, "#f7dc8d")
    for text, v0, v1, colour in (("R", 368, 410, "#e0381a"), ("G", 312, 360, "#1f9e57"), ("B", 255, 303, "#2f6fd0")):
        says(text, R + 1042, v0, R + 1086, v1, colour, "Barlow-Bold")
    says("STATUS", R + 1105, 230, R + 1138, 425)
    line([(R + 1135, 70), (R + 1135, 140), (R + 1180, 208)], 7, DARK)
    pill(R + 1153, 205, R + 1252, 412, ink)
    says("GND", R + 1178, 226, R + 1230, 392, WHITE, "Montserrat-Bold")


def bend(a, b, c, d, steps=14):
    """A curve from a to d that starts towards b and comes from c."""
    out = []
    for i in range(steps + 1):
        t = i / steps
        w = ((1 - t) ** 3, 3 * t * (1 - t) ** 2, 3 * t * t * (1 - t), t ** 3)
        out.append(tuple(sum(k * p[n] for k, p in zip(w, (a, b, c, d))) for n in (0, 1)))
    return out


def back(put, paint, fonts, screws):
    side = Matrix.Rotation(math.pi, 4, "Y")
    k = kit(put, paint, fonts, (-42 - 45 / 24.8, 27 + 30 / 24.8), 24.8, 8.81, side, 0)
    flat, ring, box, arc, line, says = k.flat, k.ring, k.box, k.arc, k.line, k.says
    ink, power, data, sound, chip = "#1d1d1f", "#c8371b", "#1c8fd0", "#8a2a94", "#47474b"
    plain, half, bold, thin = "Montserrat-Regular", "Montserrat-SemiBold", "Montserrat-Bold", "Barlow-Regular"

    # The paper, with a hole for each screw.
    c = bpy.data.curves.new("paper", "CURVE")
    c.dimensions, c.fill_mode = "2D", "BOTH"
    edge = [(80, 245), (100, 225), (660, 225), (830, 62), (1355, 62), (1520, 225), (2075, 225), (2095, 245),
            (2095, 1250), (2075, 1270), (1540, 1270), (1375, 1107), (805, 1107), (635, 1270), (100, 1270), (80, 1250)]
    for points in (edge, *([(u + 74 * math.cos(math.tau * i / 64), v + 74 * math.sin(math.tau * i / 64))
                            for i in range(64)] for u, v in screws)):
        spline = c.splines.new("POLY")
        spline.points.add(len(points) - 1)
        spline.use_cyclic_u = True
        for p, (u, v) in zip(spline.points, points):
            p.co = (*k.place(u, v), 0, 1)
    paper = put("paper", c, paint("#eeeff0"))
    paper.matrix_world = side @ Matrix.Translation((0, 0, 8.81))

    def tip(u, v, turn, colour, size=17):
        """An arrow's head. Its point is at u, v and `turn` is where it points, clockwise from the right."""
        a, h = math.radians(turn), size * .42
        dx, dy = math.cos(a), math.sin(a)
        flat([(u, v), (u - dx * size - dy * h, v - dy * size + dx * h), (u - dx * size + dy * h, v - dy * size - dx * h)],
             colour, 3)

    def wire(points, colour, ends="", width=4):
        """With a head at its start (<), its end (>) or both."""
        line(points, width, colour, 2)
        for mark, a, b in (("<", points[1], points[0]), (">", points[-2], points[-1])):
            if mark in ends:
                tip(*b, math.degrees(math.atan2(b[1] - a[1], b[0] - a[0])), colour, 20)

    def pair(first, second, u0, u1, u2, v0, v1, gap=2):
        """A name and its pin."""
        says(first, u0, v0, u1, v1, ink, plain)
        says(second, u1 + gap, v0, u2, v1, ink, bold)

    def part(u0, v0, u1, v1, name, kind, split):
        box(u0, v0, u1, v1, chip, 2, 16)
        w, n = (u1 - u0) / 2, (u0 + u1) / 2
        says(name, n - w * .56, v0 + (v1 - v0) * .13, n + w * .56, split, WHITE, thin)
        says(kind, n - w * .72, split + (v1 - v0) * .11, n + w * .72, split + (v1 - v0) * .36, WHITE, thin)

    # The socket for modules.
    box(850, 72, 1330, 217, "#a2a2a6", 2)
    pale, grey = "#ececee", "#c9c9cc"
    upper = (("G3", pale), ("G4", grey), ("G6", pale), ("G40", grey), ("G14", pale), ("G39", grey), ("G5", pale))
    lower = (("5V", "IN", "#9b1414", WHITE), ("GND", "", "#050505", WHITE), ("5V", "OUT", "#d43a0e", WHITE),
             ("G8", "SDA", "#5ceac4", ink), ("G9", "SCL", "#fbfb55", ink), ("G13", "", pale, ink), ("G15", "", grey, ink))
    for i in range(7):
        u0, u1 = 854 + 67.4 * i, 854 + 67.4 * (i + 1)
        u, (name, colour) = (u0 + u1) / 2, upper[i]
        box(u0, 76, u1, 145, colour, 3)
        says(name, u - (24 if len(name) < 3 else 31), 101, u + (24 if len(name) < 3 else 31), 125, ink, half, level=4)
        name, more, colour, on = lower[i]
        box(u0, 145, u1, 213, colour, 3)
        if name == "GND":
            says(name, u, 179, 74, 22, on, half, turn=45, level=4)
        elif more:
            says(name, u - 20, 151, u + 20, 173, on, half, level=4)
            says(more, u - (17 if more == "IN" else 30), 183, u + (17 if more == "IN" else 30), 205, on, half, level=4)
        else:
            says(name, u - 26, 168, u + 26, 192, on, half, level=4)

    # Sound.
    says("Mic", 784, 112, 840, 141, "#77777b", plain)
    box(803, 149, 821, 184, "#ef7d1a", 3, 9)
    arc(812, 174, 15, 19, 0, 180, ink, 2)
    line([(812, 191), (812, 203)], 5, ink, 2)
    line([(799, 203), (825, 203)], 5, ink, 2)
    wire([(782, 192), (721, 265), (566, 265)], sound, ">")
    box(91, 246, 132, 304, "#27b43a", 2)
    box(120, 238, 157, 311, "#27b43a", 2)
    box(168, 248, 200, 300, "#76767a", 2)
    box(211, 248, 243, 300, "#b8872a", 2)
    box(254, 248, 272, 300, "#f7b90f", 2)
    box(268, 258, 336, 292, "#f7b90f", 2, 12)
    says("GND", 96, 331, 158, 354, ink, plain)
    wire([(165, 343), (184, 343), (184, 312)], sound, ">")
    wire([(235, 312), (235, 348), (265, 348), (265, 312)], sound, "<>")
    says("OUT_LR", 194, 362, 304, 389, ink, plain)
    says("HP_DET", 291, 322, 414, 349, ink, plain)
    tip(341, 316, 90, data)
    wire([(351, 352), (351, 366)], data)
    line([(334, 368), (369, 368), (351, 396)], 4, ink, 2, close=True)
    arc(351, 403, 5, 9, 0, 360, ink, 2)
    wire([(351, 412), (351, 474)], data, ">")
    part(426, 237, 556, 361, "ES", "8311", 304)
    tip(567, 320, 180, power)
    says("3V3", 586, 309, 648, 332, power, half)
    arc(137, 419, 29, 34, 180, 360, "#e0127c", 2)
    for u in (103, 171):
        arc(u, 436, 7, 17, 90 if u < 137 else -90, 270 if u < 137 else 90, ink, 2)
    says("Output", 195, 405, 288, 432, "#e0127c", plain)
    says("Only", 195, 436, 257, 462, "#e0127c", plain)
    for r in (0, 18):
        arc(140 - r, 523, 24, 29, 145, 215, "#55555a", 2)
    flat([(138, 508), (152, 508), (174, 488), (174, 556), (152, 538), (138, 538)], "#7c50d8", 2)
    wire([(181, 521), (246, 521)], sound)
    says("1W", 188, 543, 244, 572, ink, plain)
    says("SPEAKER", 123, 583, 244, 606, ink, plain)
    part(259, 482, 369, 587, "NS", "4150", 541)
    tip(377, 566, 180, power)
    says("3V3", 397, 555, 459, 578, power, half)
    wire([(449, 372), (449, 470), (424, 496), (376, 496)], sound, ">")
    for i, (a, b, end) in enumerate((("ASDOUT:", "G46", 703), ("LRCK:", "G43", 645), ("SCK:", "G41", 617),
                                     ("DSDIN:", "G42", 666))):
        pair(a, b, 486, end - 66, end, 380 + 41 * i, 404 + 41 * i)

    # Power.
    says("SWITCH", 794, 224, 906, 245, ink, half)
    box(768, 252, 930, 350, "#1f2a38", 2, 1e9)
    box(772, 256, 926, 346, "#2d64a0", 3, 1e9)
    ring(881, 301, 40, WHITE, 4)
    says("ON", 851, 288, 911, 314, ink, bold, level=5)
    flat([(792, 291), (811, 291), (811, 281), (832, 300), (811, 319), (811, 309), (792, 309)], "#2ab8f5", 4)
    wire([(937, 321), (988, 321), (988, 372)], data, ">")

    def mos(u, v):
        box(u - 58, v - 31, u + 58, v + 31, ink, 2, 1e9)
        box(u - 54, v - 27, u + 54, v + 27, "#f6f6f7", 3, 1e9)
        says("MOS", u - 38, v - 16, u + 38, v + 16, ink, "Barlow-Bold", level=4)

    mos(989, 408)
    mos(1129, 499)
    box(1127, 252, 1151, 306, "#f0077f", 2)
    box(1163, 232, 1366, 325, "#c8502f", 2, 18)
    box(1167, 236, 1362, 321, "#f3f3f4", 3, 15)
    says("BAT", 1189, 254, 1340, 305, ink, bold, level=4)
    says("1500mAh", 1180, 335, 1350, 365, ink, plain)
    says("*INSIDE", 1207, 380, 1322, 403, ink, plain)
    wire(bend((1016, 368), (1045, 330), (1070, 295), (1117, 285)), power, "<>")
    wire(bend((935, 438), (885, 478), (890, 520), (905, 580)), power, "<>")
    box(606, 571, 752, 664, "#fb9a96", 2, 9)
    box(606, 571, 752, 616, BRICK, 3, 9)
    says("CHG-IC", 621, 582, 739, 606, WHITE, half, level=4)
    says("TP4057", 617, 628, 743, 652, ink, half, level=4)
    wire(bend((291, 682), (400, 685), (380, 640), (465, 630)), power)
    wire(bend((482, 628), (530, 622), (530, 634), (597, 631)), power, ">")
    says("5VIN", 291, 643, 369, 667, power, half)
    says("BAT-IN", 763, 568, 880, 593, power, half)
    wire(bend((760, 603), (960, 604), (930, 512), (1056, 499), 20), power, ">")
    wire([(990, 530), (1012, 552)], power)
    for v in (552, 621):
        box(994, v, 1030, v + 52, ink, 2)
        box(998, v + 4, 1026, v + 48, "#f6f6f7", 3)
    wire([(1012, 604), (1012, 621)], power)
    wire([(1012, 673), (1012, 692)], power)
    for i, w in enumerate((20, 13, 6)):
        line([(1012 - w, 702 + 12 * i), (1012 + w, 702 + 12 * i)], 4, "#77777b", 2)
    wire([(1003, 614), (868, 614), (446, 925)], data, ">")
    says("1/2VBAT:G10", 634, 760, 192, 24, ink, half, turn=36.5)
    says("BAT_OUT", 1200, 465, 1355, 490, power, half)
    wire([(1201, 499), (1428, 499)], power, ">")
    wire(bend((1370, 490), (1372, 350), (1400, 318), (1566, 318), 20), power, ">")
    for u, v, name in ((1580, 259, "SY8089"), (1438, 449, "SY7088")):
        box(u, v, u + 185, v + 118, "#fb6a9c", 2, 10)
        box(u, v, u + 185, v + 58, "#cd2a63", 3, 10)
        says("DC/DC", u + 23, v + 13, u + 160, v + 45, WHITE, half, level=4)
        says(name, u + 13, v + 73, u + 172, v + 104, ink, half, level=4)
    tip(1803, 315, 0, power, 23)
    says("3V3", 1814, 301, 1889, 329, power, half)
    tip(1657, 508, 0, power, 23)
    says("5V", 1669, 477, 1719, 505, power, half)
    says("OUT", 1650, 520, 1737, 549, power, half)
    part(1087, 578, 1172, 659, "CN", "809", 623)
    tip(1129, 544, 270, data, 25)
    tip(1129, 664, 270, power, 25)
    says("5VIN", 1087, 701, 1175, 729, power, half)
    wire(bend((1191, 709), (1330, 712), (1330, 690), (1330, 620), 18), power)
    line([(1312, 579), (1346, 579)], 6, ink, 2)
    flat([(1330, 582), (1346, 617), (1314, 617)], ink, 2)
    wire([(1330, 575), (1330, 545)], power)
    tip(1330, 514, 270, power, 25)

    # The other socket.
    for i, (name, colour, on, w) in enumerate((("GND", "#050505", WHITE, 34), ("*5V", "#d43a0e", WHITE, 30),
                                               ("G2", "#f9c40c", ink, 29), ("G1", "#dcdcdf", ink, 23))):
        box(2014, 236 + 43 * i, 2089, 279 + 43 * i, colour, 2)
        says(name, 2051 - w, 245 + 43 * i, 2051 + w, 270 + 43 * i, on, half)
    wire(bend((2007, 293), (1910, 300), (1935, 470), (1960, 500), 18) + bend((1962, 503), (1990, 530), (2028, 520), (2030, 566)),
         power, "<>")
    wire(bend((2007, 310), (1930, 320), (1955, 440), (1970, 478), 18) + bend((1972, 482), (1990, 520), (2030, 520), (2030, 480)),
         power, "<")
    says("5VOUT", 1971, 422, 2087, 445, power, half)
    tip(2029, 471, 90, power)
    flat([(2071, 465), (2088, 482), (2054, 482)], "#77777b", 2)
    says("SW", 2031, 503, 2087, 526, ink, half)
    flat([(2071, 563), (2088, 546), (2054, 546)], "#77777b", 2)
    says("5VIN", 2011, 588, 2087, 611, power, half)

    # The chips along the left edge.
    says("USB", 101, 642, 188, 672, ink, bold)
    arc(144, 717, 24, 38, 45, 315, "#f36a30", 2)
    line([(193, 649), (216, 649), (216, 672), (240, 672)], 9, ink, 2)
    line([(193, 748), (216, 748), (216, 726), (240, 726)], 9, ink, 2)
    line([(230, 665), (276, 665), (276, 731), (230, 731)], 7, ink, 2, close=True)
    for v in (686, 709):
        arc(254, v, 4, 8, 0, 360, "#f36a30", 2)
    wire([(137, 770), (137, 878)], data, "<>")
    says("OTG", 162, 768, 227, 792, ink, plain)
    pair("D-:", "G19", 161, 201, 257, 813, 835)
    pair("D+:", "G20", 161, 208, 270, 846, 868)
    says("3V3", 421, 662, 482, 685, power, half)
    tip(451, 703, 90, power)
    box(371, 710, 475, 802, "#8fd2f3", 2, 8)
    ring(344, 738, 34, ink, 3)
    ring(344, 738, 29, "#3aa5df", 4)
    line([(326, 756), (362, 720)], 5, ink, 5)
    arc(344, 738, 11, 16, 0, 360, ink, 5)
    says("BMI", 383, 723, 461, 759, ink, "Barlow-Bold")
    says("270", 393, 769, 452, 796, "#3b5f78", thin)
    pair("SCL:", "G9", 352, 419, 461, 813, 835)
    pair("SDA:", "G8", 352, 424, 468, 846, 868)
    wire([(341, 779), (324, 824), (324, 881)], data, ">")
    wire([(470, 372), (470, 640), (498, 658), (498, 842), (442, 910)], data, "<>")
    box(107, 897, 434, 1187, ink, 2, 36)
    flat([(425, 978)] + [(cu + 26 * math.cos(math.radians(a)), 1152 + 26 * math.sin(math.radians(a)))
                         for cu, a0 in ((399, 0), (142, 90)) for a in range(a0, a0 + 91, 9)] + [(116, 978)], "#f4f4f5", 3)
    says("STAMP", 143, 917, 400, 963, WHITE, half)
    says("S3A", 134, 1024, 408, 1135, "#e8202f", bold, level=4)
    says("ESP32", 111, 1207, 267, 1241, power, plain)
    says("S3FN8", 270, 1207, 429, 1241, power, bold)
    box(580, 1225, 623, 1240, "#e8202f", 2, 6)
    says("3V3", 572, 866, 634, 889, power, half)
    tip(601, 911, 90, power)
    part(491, 921, 635, 1057, "TCA", "8418", 992)
    wire([(547, 1069), (547, 1158), (446, 1158)], data, "<>")
    pair("SCL:", "G9", 579, 645, 687, 1075, 1098)
    pair("SDA:", "G8", 579, 649, 694, 1110, 1133)
    pair("INT:", "G11", 577, 635, 682, 1148, 1171)

    # The keys.
    wire([(641, 925), (741, 783)], ink, ">")
    wire([(643, 1034), (743, 1051)], ink, ">")
    for i in range(8):
        v = 786 + 37.4 * i
        says(f"Y{i}", 753, v - 13, 787, v + 13, ink, thin)
        line([(807, v), (1669, v)], 4, "#8f8f55", 2)
    for i in range(7):
        u = 848 + 129.6 * i
        says(f"C{i}", u - 17, 743, u + 17, 770, ink, thin)
        line([(u, 774), (u, 1058)], 4, "#5c5c60", 3)
    says("KEY MATRIX : 4x14", 931, 1069, 1297, 1096, ink, plain)

    # The display.
    says("3V3", 1598, 634, 1671, 660, power, half)
    tip(1700, 645, 0, power, 21)
    flat([(1722, 632), (2029, 632), (2055, 658), (2055, 892), (1722, 892)], ink, 2)
    flat([(1727, 637), (2027, 637), (2050, 660), (2050, 822), (1727, 822)], "#f4f4f5", 3)
    says("1.14\"", 1776, 662, 1994, 732, ink, bold, level=4)
    says("IPS-LCD", 1743, 756, 2033, 802, ink, half, level=4)
    says("ST7789V2", 1742, 838, 2036, 876, WHITE, bold)
    for i, (a, b, u0, u1, u2, c, d, u3) in enumerate((("DATA:", "G35", 1723, 1819, 1885, "RST:", "G33", 1974),
                                                      ("SCK:", "G36", 1747, 1819, 1885, "CS:", "G37", 1958),
                                                      ("RS:", "G34", 1770, 1818, 1885, "BL:", "G38", 1958))):
        v = 913 + 41 * i
        pair(a, b, u0, u1, u2, v, v + 24)
        pair(c, d, 1909, u3, u3 + 66, v, v + 24)

    # Who made it.
    line([(1612, 1095), (1845, 1095), (1858, 1108), (1858, 1184), (1845, 1197), (1612, 1197), (1599, 1184),
          (1599, 1108)], 4, ink, 2, (13, 9), close=True)
    wire(bend((1621, 1122), (1665, 1080), (1665, 1170), (1711, 1130)), power)
    says("POWER", 1727, 1116, 1842, 1141, power, plain)
    wire([(1621, 1167), (1711, 1167)], data)
    says("DATA", 1727, 1155, 1805, 1180, "#2f68a8", plain)
    blue = "#1385d0"
    line([(1900, 1199), (1900, 1094), (1941, 1142), (1982, 1094), (1982, 1199)], 16, blue, 2)
    line([(2071, 1095), (2009, 1095), (2009, 1135), (2042, 1135), (2063, 1150), (2063, 1178), (2042, 1192), (1998, 1192)],
         16, blue, 2)
    says("ST", 1894, 1211, 1958, 1241, ink, bold)
    says("V", 1958, 1211, 1994, 1241, ink, bold, turn=180)
    says("CK", 1998, 1211, 2070, 1241, ink, bold)
    flat([(1377, 1106), (1490, 1106), (1650, 1268), (1540, 1268)], "#1385d0", 2)
    says("ADV", 1520, 1188, 158, 48, WHITE, half, turn=-45)
