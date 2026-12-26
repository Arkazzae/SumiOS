/* Draw the downloaded paths in batches and keep the result until the next move. */
static bool city_header(map_t *a, const uint8_t *head, uint32_t size)
{
    city_map_t *m = &a->city;
    if (size < sizeof *m + 2 || size > MAP_LIMIT)
        return false;
    memcpy(m, head, sizeof *m);
    if (m->left > GRID - 2 || m->top > GRID - 2 || m->cx >= SIDE || m->cy >= SIDE)
        return false;
    a->width = a->height = SIDE;
    a->bytes = size;
    a->x = m->cx;
    a->y = m->cy;
    a->level = 0;
    a->geo = a->vector = true;
    a->info = false;
    a->hash = size;
    for (size_t i = 0; i < sizeof *m; i++)
        a->hash = (a->hash ^ head[i]) * 16777619u;
    return true;
}

static int latitude(const map_t *a)
{
    const double pi = 3.141592653589793;
    double y = (a->city.top + (double)a->y / TILE) / GRID;
    return (int)lround((360 / pi * atan(exp(pi * (1 - 2 * y))) - 90) * 1000000);
}

static int longitude(const map_t *a)
{
    double x = (a->city.left + (double)a->x / TILE) / GRID;
    return (int)lround((360 * x - 180) * 1000000);
}

static int screen(int offset, int scale)
{
    return (offset + (offset < 0 ? -scale / 2 : scale / 2)) / scale;
}

static void city_label(paint_t *p, const char *name, int x, int y)
{
    int w = width(name, CaptionB);
    if (p->count == 9 || w > 148 || x < 0 || x >= GFX_W || y < 9 || y > VIEW - 8)
        return;
    if (x < w / 2 + 5)
        x = w / 2 + 5;
    if (x > GFX_W - w / 2 - 5)
        x = GFX_W - w / 2 - 5;
    if (y < 33 && x + w / 2 > 210)
        return; /* Keep the I key visible. */
    if (abs(x - 120) < w / 2 + 13 && abs(y - 56) < 20)
        y = y < 56 ? 34 : 78;
    for (int i = 0; i < p->count; ++i)
        if (!strcmp(p->labels[i].name, name) ||
            (abs(p->labels[i].y - y) < 17 && abs(p->labels[i].x - x) < (w + p->labels[i].w) / 2 + 8))
            return;
    p->labels[p->count].x = x;
    p->labels[p->count].y = y;
    p->labels[p->count].w = w;
    strcpy(p->labels[p->count++].name, name);
}

static void captions(paint_t *p, gfx_surface_t *s)
{
    for (int i = 0; i < p->count; ++i) {
        int x = p->labels[i].x, y = p->labels[i].y, w = p->labels[i].w;
        box(s, x - w / 2 - 3, y - 8, w + 6, 16, 3, WHITE);
        C(x, y + 4, p->labels[i].name, CaptionB, NIGHT);
    }
}

static bool paint_city(map_t *a, gfx_surface_t *s)
{
    paint_t *p = &a->paint;
    input_t *in = &p->in;
    const int scale = (8 << a->level) / a->zoom;
    if (!a->row) {
        in->file = a->file;
        in->size = a->bytes;
        in->start = in->used = 0;
        in->at = sizeof(city_map_t);
        p->count = 0;
        a->row = 1;
        clear(s, 0xeeeae2);
    }
    uint32_t start = in->at;
    static const unsigned colors[] = {0, 0x9bd3a9, 0x74c1ed, 0x65b7ed, 0xd4cabe,
                                      0xffffff, 0xffc15d, 0xed8b46};
    for (unsigned batch = 0; batch < 320 && in->at - start < 12288; ++batch) {
        uint8_t head[2];
        if (!take(in, head, 2))
            return false;
        int kind = head[0], count = head[1];
        if (!kind && !count) {
            if (in->at != in->size)
                return false;
            captions(p, s);
            a->row = VIEW;
            return true;
        }
        if (!kind || kind > PLACE || count <= 0 || count > MAX_PATH)
            return false;
        if (kind >= STREET) {
            point_t pt;
            char name[64];
            if (count >= 64 || !take(in, &pt, sizeof pt) || !take(in, name, count) ||
                !valid_utf8(name, count))
                return false;
            name[count] = 0;
            if (kind == PLACE || scale <= 16)
                city_label(p, name, 120 + screen(pt.x - a->x, scale), 56 + screen(pt.y - a->y, scale));
            continue;
        }
        if (kind == TRACK && scale >= 16) {
            in->at += count * sizeof(point_t);
            continue;
        }
        int outside = 15, used = 0;
        for (int i = 0; i < count; ++i) {
            point_t pt;
            if (!take(in, &pt, sizeof pt) || pt.x < -TILE || pt.y < -TILE ||
                pt.x > SIDE + TILE || pt.y > SIDE + TILE)
                return false;
            int x = 120 + screen(pt.x - a->x, scale), y = 56 + screen(pt.y - a->y, scale);
            outside &= (x < -6) | ((x > 246) << 1) | ((y < -6) << 2) | ((y > VIEW + 6) << 3);
            if (!used || p->points[used - 1].x != FX(x) || p->points[used - 1].y != FX(y))
                p->points[used++] = (gfx_point_t){FX(x), FX(y)};
        }
        if (outside || used < 2)
            continue;
        if (kind < RIVER) {
            if (used >= 3)
                gfx_polygon(s, p->points, used, ink(colors[kind]));
        } else {
            int w = kind == TRACK ? 1 : kind == LOCAL || kind == RIVER ? 2 : 3;
            if (scale <= 4)
                w++;
            else if (scale >= 16 && w > 1)
                w--;
            if (kind == LOCAL && scale <= 8)
                gfx_polyline(s, p->points, used, FX(w + 1), ink(0xc3bfb9));
            gfx_polyline(s, p->points, used, FX(w), ink(colors[kind]));
        }
    }
    return true;
}
