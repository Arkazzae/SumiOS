/* Painted back to front in whole pixels. The horizon moves down on the city picker. */
typedef struct {
    unsigned top, middle, light, water, land;
} palette_t;

static palette_t palette(text_t kind, int hour)
{
    if (kind == TEXT_STORM)
        return (palette_t){0x1e153e, 0x594187, 0xf3a4b9, 0x594b94, 0x171632};
    if (hour < 6 || hour >= 20)
        return (palette_t){0x090f30, 0x283778, 0x68a6ca, 0x253e75, 0x080f28};
    if (kind == TEXT_RAIN)
        return (palette_t){0x102642, 0x386785, 0xa2e3dd, 0x27738b, 0x102337};
    if (kind == TEXT_SNOW)
        return (palette_t){0x374779, 0x839ac6, 0xffe6d9, 0x799ac0, 0x243257};
    if (kind == TEXT_FOG)
        return (palette_t){0x364459, 0x93aeb0, 0xffe0b2, 0x839795, 0x273b49};
    if (hour < 8 || hour >= 17)
        return (palette_t){0x422866, 0xe75e75, 0xffca71, 0xc34665, 0x1a183b};
    return (palette_t){0x08528c, 0x21a6db, 0xffefbf, 0x0789aa, 0x092e49};
}

static void strip(gfx_surface_t *s, int x, int y, int width, unsigned rgb, int alpha)
{
    gfx_rect(s, x, y, width, 1, (gfx_ink_t){colour(rgb).value, alpha});
}

/* Repeatable grain, waves and showers, including across redraws. */
static unsigned scatter(unsigned *seed)
{
    *seed = *seed * 1664525u + 1013904223u;
    return *seed >> 16;
}

static void beacon(gfx_surface_t *s, int h, palette_t p, bool lit)
{
    int y = h - 36;
    if (lit) {
        for (int i = 0; i < 80; i++)
            gfx_rect(s, 201 - i, y + 3 - i / 9, 1, 2 + i / 5,
                     (gfx_ink_t){colour(0xffdf8b).value, 160 - 2 * i});
        gfx_circle(s, GFX_FX(204), GFX_FX(y + 4), GFX_FX(8),
                   (gfx_ink_t){colour(0xffbe5b).value, 60});
    }
    gfx_rect(s, 204, y - 5, 1, 5, colour(p.land));
    gfx_rect(s, 201, y, 7, 7, colour(p.land));
    gfx_rect(s, 202, y + 2, 5, 4, colour(lit ? 0xffef9d : 0x84bccc));
    gfx_rect(s, 199, y, 11, 2, colour(p.land));
    gfx_rect(s, 202, y - 2, 5, 2, colour(p.land));
    gfx_rect(s, 197, y + 7, 15, 2, colour(p.land));
    for (int i = 0; i < 22; i++) {
        int x = 200 - i / 8;
        unsigned paint = i >= 7 && i < 14 ? 0xfa4939 : 0xfff0d7;
        strip(s, x, y + 9 + i, 409 - x * 2, paint, lit ? 200 : 255);
        strip(s, 205, y + 9 + i, 204 - x, p.land, 136);
    }
    gfx_rect(s, 203, y + 12, 2, 3, colour(p.land));
    gfx_rect(s, 203, y + 24, 3, 5, colour(p.land));
}

static void skyline(gfx_surface_t *s, int h, palette_t p, bool lit)
{
    static const int heights[] = {10, 15, 26, 13, 30, 44, 21, 14, 33, 25, 16};
    for (int i = 0; i < 11; i++) {
        int x = 155 + 8 * i, y = h - heights[i];
        gfx_rect(s, x, y, 9, heights[i], colour(i % 2 ? p.land : p.top));
        if (i == 5)
            gfx_rect(s, x + 5, y - 11, 1, 12, colour(p.land));
        for (int j = y + 3; j < h - 4; j += 4)
            strip(s, x + 2 + j % 3, j, 3, lit ? 0xffca72 : p.light, j % 5 ? 150 : 40);
    }
}

static void coast(gfx_surface_t *s, text_t kind, int hour, int city, int h)
{
    palette_t p = palette(kind, hour);
    bool night = hour < 6 || hour >= 20;
    bool wet = kind == TEXT_RAIN || kind == TEXT_STORM;
    bool lit = wet || hour >= 17 || hour < 8 || kind == TEXT_FOG;
    unsigned seed = 41;
    int high = h + 18;
    for (int y = 0; y < high; y++) {
        unsigned a = y * 2 < h ? p.top : y < h ? p.middle : p.water;
        unsigned b = y * 2 < h ? p.middle : y < h ? p.light : p.land;
        int t = y < h ? y * 2 % h * 255 / h : (y - h) * 13;
        uint16_t c = gfx_mix565(colour(a).value, colour(b).value, t);
        gfx_rect(s, 0, y, GFX_W, 1, (gfx_ink_t){c, 255});
    }

    if (night && !wet)
        for (int i = 0; i < 45; i++) {
            int x = scatter(&seed) % 240;
            strip(s, x, scatter(&seed) % (h - 14), 1, WHITE, 180);
        }
    if (kind == TEXT_SUN || kind == TEXT_FOG) {
        int y = h - (night ? 33 : lit ? 12 : 29);
        int r = night ? 10 : 16;
        for (int i = 3; i >= 0; i--)
            gfx_circle(s, GFX_FX(151), GFX_FX(y), GFX_FX(r + 5 * i),
                       (gfx_ink_t){colour(0xfff1b6).value, i ? 23 : 255});
    }

    /* Staggered cloud banks, broken up along the lower edge. */
    for (int i = 0; i < (kind == TEXT_SUN ? 7 : 34); i++) {
        int x = scatter(&seed) % 260 - 20;
        int y = scatter(&seed) % (h - 20) + 10;
        int width = 16 + scatter(&seed) % 41;
        int depth = kind == TEXT_SUN ? 2 : 3 + scatter(&seed) % 8;
        for (int j = 0; j < depth; j++) {
            int edge = j * j / 3 + scatter(&seed) % 3;
            if (width > 2 * edge)
                strip(s, x + edge, y - j, width - edge * 2, wet ? p.top : WHITE,
                      kind == TEXT_CLOUD ? 145 : wet ? 74 : 42);
        }
    }
    if (kind == TEXT_STORM) {
        for (int i = 0; i < 40; i++) {
            int x = 154 - i / 2 + (i >= 18 ? 9 : 0);
            strip(s, x - 3, h - 49 + i, 9, WHITE, 40);
            strip(s, x, h - 49 + i, i == 18 ? 11 : i < 24 ? 3 : 1, WHITE, 255);
        }
    }

    for (int x = 0; x < GFX_W; x++) {
        int d = x > 155 ? x - 155 : 155 - x;
        int height = d / 5 + scatter(&seed) % 3;
        if (city == 15)
            height += 28 - (x % 60 > 30 ? x % 60 - 30 : 30 - x % 60);
        gfx_rect(s, x, h - height, 1, height, (gfx_ink_t){colour(p.top).value, 104});
    }
    for (int i = 0; i < 104; i++) {
        int x = scatter(&seed) % 240;
        int y = h + scatter(&seed) % 17;
        strip(s, x, y, 2 + scatter(&seed) % 16, p.light, 65);
    }
    for (int i = 0; i < 14; i++) {
        int x = 137 + scatter(&seed) % 15;
        strip(s, x, h + i, 8 + scatter(&seed) % 16, p.light, 192 - i * 10);
    }

    if (city == 0 || city == 7)
        beacon(s, h, p, lit);
    else if (city != 15)
        skyline(s, h, p, lit);
    for (int x = 165; x < 240; x++) {
        int y = h + 10 - (x - 165) / 2 + scatter(&seed) % 3;
        if (x > 198 && x < 222)
            y = h - 7 + scatter(&seed) % 2;
        gfx_rect(s, x, y, 1, high - y, colour(p.land));
        if (kind == TEXT_SNOW)
            gfx_rect(s, x, y, 1, 2, colour(WHITE));
    }
    if (kind == TEXT_FOG)
        for (int i = 0; i < 28; i++)
            strip(s, 0, h - 20 + i, 240, p.light, 6 * i);
    if (wet || kind == TEXT_SNOW)
        for (int i = 0; i < 95; i++) {
            int x = scatter(&seed) % 240;
            int y = scatter(&seed) % (high - 6);
            if (wet) {
                for (int j = 0; j < 6; j++)
                    strip(s, x - j / 2, y + j, 1, 0xc0eaff, 40 + i % 4 * 39);
            } else {
                int r = 1 + i % 2;
                gfx_rect(s, x, y, r, r, colour(WHITE));
            }
        }

    /* Keep both the source and the city legible even in bright clouds. */
    for (int y = 0; y < 25; y++)
        strip(s, 0, y, GFX_W, INK, y < 12 ? 132 : (25 - y) * 10);

    for (int x = 0; x < 150; x++)
        gfx_rect(s, x, 0, 1, high, (gfx_ink_t){colour(INK).value, x < 80 ? 168 : (150 - x) * 12 / 5});
}
