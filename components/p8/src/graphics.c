#include "api.h"

const uint32_t p8_colours[32] = {
    0x000000, 0x1d2b53, 0x7e2553, 0x008751, 0xab5236, 0x5f574f, 0xc2c3c7, 0xfff1e8,
    0xff004d, 0xffa300, 0xffec27, 0x00e436, 0x29adff, 0x83769c, 0xff77a8, 0xffccaa,
    0x291814, 0x111d35, 0x422136, 0x125359, 0x742f29, 0x49333b, 0xa28879, 0xf3ef7d,
    0xbe1250, 0xff6c24, 0xa8e72e, 0x00b543, 0x065ab5, 0x754665, 0xff6e59, 0xff9d81};

void p8_palette(p8_t *p)
{
    p->transparent = 1;
    p->pattern_bits = 0;
    for (int i = 0; i < 16; i++)
        p->draw[i] = p->display[i] = i;
}

static uint8_t get(const uint8_t *ram, int x, int y)
{
    if ((unsigned)x >= 128 || (unsigned)y >= 128)
        return 0;
    return (ram[y * 64 + (x >> 1)] >> ((x & 1) * 4)) & 15;
}

uint8_t p8_pixel(const p8_t *p, unsigned x, unsigned y)
{
    return p->display[get(p->ram + P8_SCREEN, x, y)];
}

static void set(uint8_t *ram, int x, int y, int c)
{
    uint8_t *byte = ram + y * 64 + (x >> 1);
    int shift = (x & 1) * 4;
    *byte = (*byte & ~(15 << shift)) | ((c & 15) << shift);
}

static void plot(p8_t *p, int x, int y, int c)
{
    if (x < p->x0 || x >= p->x1 || y < p->y0 || y >= p->y1)
        return;
    if (p->pattern_bits & (0x8000u >> ((x & 3) + 4 * (y & 3)))) {
        if (p->pattern_bits & 65536)
            return;
        c >>= 4;
    }
    set(p->ram + P8_SCREEN, x, y, p->draw[c & 15]);
}

static void span(p8_t *p, int x, int u, int y, int colour)
{
    x = max(x, p->x0);
    u = min(u, p->x1 - 1);
    if (x > u || y < p->y0 || y >= p->y1 || !spend(p, 1 + (u - x) / 8))
        return;
    if (p->pattern_bits) {
        for (; x <= u; x++)
            plot(p, x, y, colour);
        return;
    }
    int c = p->draw[colour & 15];
    uint8_t *line = p->ram + P8_SCREEN + y * 64;
    if (x & 1) {
        set(line, x, 0, c);
        x++;
    }
    if (!(u & 1)) {
        set(line, u, 0, c);
        u--;
    }
    if (u >= x)
        memset(line + x / 2, c * 17, (u - x + 1) / 2);
}

static void line(p8_t *p, int x, int y, int u, int w, int colour)
{
    int dx = max(x, u) - min(x, u), dy = min(y, w) - max(y, w);
    if (!spend(p, 1 + max(dx, -dy)))
        return;
    int err = dx + dy;
    for (;;) {
        plot(p, x, y, colour);
        if (x == u && y == w)
            break;
        int e = err * 2;
        if (e >= dy) {
            err += dy;
            x += x < u ? 1 : -1;
        }
        if (e <= dx) {
            err += dx;
            y += y < w ? 1 : -1;
        }
    }
}

static void ellipse(p8_t *p, int x, int y, int rx, int ry, int c, bool filled)
{
    if (rx < 0 || ry < 0 || !spend(p, 8 + min(128, rx + ry) * 2))
        return;
    if (!ry) {
        span(p, x - rx, x + rx, y, c);
        return;
    }
    if (!rx) {
        line(p, x, y - ry, x, y + ry, c);
        return;
    }
    for (int j = max(p->y0, y - ry); j < min(p->y1, y + ry + 1); j++) {
        float t = (float)(j - y) / ry;
        int r = (int)(rx * sqrtf(1 - t * t) + 0.5f);
        if (filled)
            span(p, x - r, x + r, j, c);
        else {
            plot(p, x - r, j, c);
            plot(p, x + r, j, c);
        }
    }
    if (!filled)
        for (int i = max(p->x0, x - rx); i < min(p->x1, x + rx + 1); i++) {
            float t = (float)(i - x) / rx;
            int r = (int)(ry * sqrtf(1 - t * t) + 0.5f);
            plot(p, i, y - r, c);
            plot(p, i, y + r, c);
        }
}

/* Three dots per row. Each octal digit is one row of the small device font. */
static const uint16_t glyphs[96] = {
    000000, 022202, 055000, 057575, 037263, 051245, 025635, 022000, 012221, 042224, 005250, 002720,
    000024, 000700, 000002, 011244, 075557, 026227, 071747, 071717, 055711, 074717, 074757, 071222,
    075757, 075717, 002020, 002024, 012421, 007070, 042124, 071202, 035743, 025755, 065656, 034443,
    065556, 074647, 074644, 034553, 055755, 072227, 011152, 055655, 044447, 057755, 065555, 025552,
    065644, 025573, 065655, 034217, 072222, 055557, 055552, 055775, 055255, 055222, 071247, 032223,
    044211, 062226, 025000, 000007, 042000, 025755, 065656, 034443, 065556, 074647, 074644, 034553,
    055755, 072227, 011152, 055655, 044447, 057755, 065555, 025552, 065644, 025573, 065655, 034217,
    072222, 055557, 055552, 055775, 055255, 055222, 071247, 032623, 022222, 062326, 003600, 077777};

static int print(p8_t *p, const char *s, int x, int y, int c)
{
    int start = x;
    for (; *s && spend(p, 8); s++) {
        if (*s == '\n') {
            x = start;
            y += 6;
            continue;
        }
        unsigned ch = (unsigned char)*s;
        int mask = glyphs[ch >= 32 && ch < 128 ? ch - 32 : 31];
        for (int j = 0; j < 5; j++)
            for (int i = 0; i < 3; i++)
                if (mask & (1 << (14 - i - j * 3)))
                    plot(p, x + i - p->cam_x, y + j - p->cam_y, c);
        x += 4;
    }
    p->cursor_x = start;
    p->cursor_y = y + 6;
    return x;
}

static int tile(int x, int y)
{
    if ((unsigned)x > 127 || (unsigned)y > 63)
        return -1;
    return (y < 32 ? 0x2000 : 0x1000) + (y & 31) * 128 + x;
}

static void blit(p8_t *p, int sx, int sy, int sw, int sh, int x, int y, int w, int h, bool fx,
                 bool fy)
{
    if (w <= 0 || h <= 0 || sw <= 0 || sh <= 0)
        return;
    int left = max(p->x0, x), right = min(p->x1, x + w);
    int top = max(p->y0, y), bottom = min(p->y1, y + h);
    if (left >= right || top >= bottom || !spend(p, (right - left) * (bottom - top) / 2 + 1))
        return;
    for (int j = top; j < bottom; j++) {
        int b = (j - y) * sh / h;
        int py = sy + (fy ? sh - 1 - b : b);
        for (int i = left; i < right; i++) {
            int a = (i - x) * sw / w;
            int px = sx + (fx ? sw - 1 - a : a);
            int colour = get(p->ram, px, py);
            if (!(p->transparent & (1u << colour)))
                set(p->ram + P8_SCREEN, i, j, p->draw[colour]);
        }
    }
}

static int pen(p8_t *p, int argc, const value_t *v, int index)
{
    if (index < argc)
        p->pen = whole(v[index]);
    return p->pen;
}

value_t p8_graphics(p8_t *p, int id, const value_t *v, int argc)
{
    int a = I(0), b = I(1), c = I(2), d = I(3);
    int x = a - p->cam_x, y = b - p->cam_y, u = c - p->cam_x, w = d - p->cam_y;
    switch (id) {
    case A_cls:
        if (spend(p, 512))
            memset(p->ram + P8_SCREEN, (a & 15) * 17, 8192);
        p->cursor_x = p->cursor_y = 0;
        break;
    case A_color: {
        int old = p->pen;
        p->pen = argc ? a : 6;
        return num(old);
    }
    case A_cursor:
        p->cursor_x = a;
        p->cursor_y = b;
        pen(p, argc, v, 2);
        break;
    case A_pset:
        plot(p, x, y, pen(p, argc, v, 2));
        break;
    case A_pget:
        return num(get(p->ram + P8_SCREEN, x, y));
    case A_sget:
        return num(get(p->ram, a, b));
    case A_sset:
        if ((unsigned)a < 128 && (unsigned)b < 128)
            set(p->ram, a, b, pen(p, argc, v, 2));
        break;
    case A_line:
        if (argc >= 4)
            line(p, x, y, u, w, pen(p, argc, v, 4));
        else if (argc >= 2)
            line(p, p->line_x, p->line_y, x, y, pen(p, argc, v, 2));
        p->line_x = argc >= 4 ? u : x;
        p->line_y = argc >= 4 ? w : y;
        break;
    case A_rect:
    case A_rectfill: {
        if (id == A_rect && !spend(p, min(128, max(y, w) - min(y, w))))
            break;
        int ink = pen(p, argc, v, 4), left = min(x, u), right = max(x, u), top = min(y, w),
            bottom = max(y, w);
        for (int j = max(top, p->y0); j <= min(bottom, p->y1 - 1); j++) {
            if (id == A_rectfill || j == top || j == bottom)
                span(p, left, right, j, ink);
            else {
                plot(p, left, j, ink);
                plot(p, right, j, ink);
            }
        }
        break;
    }
    case A_circ:
    case A_circfill:
        if (argc < 3)
            c = 4;
        ellipse(p, x, y, c, c, pen(p, argc, v, 3), id == A_circfill);
        break;
    case A_oval:
    case A_ovalfill:
        ellipse(p, (x + u) / 2, (y + w) / 2, (max(x, u) - min(x, u)) / 2,
                (max(y, w) - min(y, w)) / 2, pen(p, argc, v, 4), id == A_ovalfill);
        break;
    case A_print: {
        char buf[24];
        const char *s = p8_string(p, V(0), buf);
        return num(print(p, s, argc >= 3 ? b : p->cursor_x, argc >= 3 ? c : p->cursor_y,
                         pen(p, argc, v, argc >= 3 ? 3 : 1)));
    }
    case A_camera:
        p->cam_x = a;
        p->cam_y = b;
        break;
    case A_clip: {
        bool intersect = B(4);
        p->x0 = max(intersect ? p->x0 : 0, a);
        p->y0 = max(intersect ? p->y0 : 0, b);
        p->x1 = argc ? min(intersect ? p->x1 : 128, a + c) : 128;
        p->y1 = argc ? min(intersect ? p->y1 : 128, b + d) : 128;
        break;
    }
    case A_pal:
        if (!argc)
            p8_palette(p);
        else if (c == 1)
            p->display[a & 15] = (b & 15) + ((b & 128) ? 16 : 0);
        else
            p->draw[a & 15] = b & 15;
        break;
    case A_palt:
        if (!argc)
            p->transparent = 1;
        else if (argc == 1) {
            p->transparent = 0;
            for (int i = 0; i < 16; i++)
                if (a & (1 << (15 - i)))
                    p->transparent |= 1u << i;
        } else if (B(1))
            p->transparent |= 1u << (a & 15);
        else
            p->transparent &= ~(1u << (a & 15));
        break;
    case A_fillp:
        p->pattern_bits = (a & 65535) | ((N(0) & 32768) << 1);
        break;
    case A_spr: {
        int width = argc > 3 ? bound(N(3) >> 13, 0, 128) : 8;
        int height = argc > 4 ? bound(N(4) >> 13, 0, 128) : 8;
        blit(p, (a & 15) * 8, ((a >> 4) & 15) * 8, width, height, b - p->cam_x, c - p->cam_y, width,
             height, B(5), B(6));
        break;
    }
    case A_sspr:
        blit(p, a, b, c, d, I(4) - p->cam_x, I(5) - p->cam_y, argc > 6 ? I(6) : c,
             argc > 7 ? I(7) : d, B(8), B(9));
        break;
    case A_mget:
        return num(tile(a, b) < 0 ? 0 : p->ram[tile(a, b)]);
    case A_mset:
        if (tile(a, b) >= 0)
            p->ram[tile(a, b)] = c;
        break;
    case A_fget: {
        int bits = p->ram[0x3000 + (a & 255)];
        return argc < 2 ? num(bits) : boolean(bits & (1 << (b & 7)));
    }
    case A_fset: {
        uint8_t *bits = p->ram + 0x3000 + (a & 255);
        if (argc == 2)
            *bits = b;
        else if (B(2))
            *bits |= 1 << (b & 7);
        else
            *bits &= ~(1 << (b & 7));
        break;
    }
    case A_map:
    case A_mapdraw: {
        int width = argc > 4 ? min(128, I(4)) : 128, height = argc > 5 ? min(64, I(5)) : 32;
        if (!spend(p, max(0, width) * max(0, height) / 8))
            break;
        int layer = I(6);
        for (int j = 0; j < height; j++) {
            if (w + j * 8 >= 128 || w + j * 8 <= -8)
                continue;
            for (int i = 0; i < width; i++) {
                if (u + i * 8 >= 128 || u + i * 8 <= -8)
                    continue;
                int at = tile(a + i, b + j), n = at < 0 ? 0 : p->ram[at];
                if (n && (!layer || (layer & p->ram[0x3000 + n])))
                    blit(p, (n & 15) * 8, (n >> 4) * 8, 8, 8, u + i * 8, w + j * 8, 8, 8, false,
                         false);
            }
        }
        break;
    }
    }
    return (value_t){0};
}
