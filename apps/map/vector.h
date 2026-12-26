/* Turn one OpenMapTiles vector tile at a time into simple paths on the card.
 * The file has an SMV1 header, then (kind, count) and signed 16-bit xy pairs.
 * Labels carry one point and count UTF-8 bytes. A zero pair ends SMV1.
 * SMV2 adds a grid after the header, then paths in tile-local coordinates.
 * Its last N+1 little-endian uint32 offsets delimit the N tiles in row order.
 * SMV3 has the same grid and index, with 32-bit center coordinates to cover
 * cities more than 16 tiles across at the same detail as the center. */
#pragma once
#include <math.h>

enum { TILE = 4096, SIDE = TILE * 2, CHUNK = 4096, MAX_PATH = 200,
       ZOOM = 13, OVERVIEW_ZOOM = 11, MAX_ZOOM = 14, MIN_LEGACY_ZOOM = 9, MAX_TILES = 3000,
       TILE_LIMIT = 1024 * 1024, MAP_LIMIT = INT32_MAX, DOWNLOAD_LIMIT = 50000000 };
enum { LAND = 1, BLUE, RIVER, TRACK, LOCAL, MAIN, FAST, STREET, PLACE };
typedef struct {
    char magic[4];
    uint16_t left, top, cx, cy;
} legacy_map_t;
typedef struct {
    char magic[4];
    uint16_t left, top;
    int32_t cx, cy;
} city_map_t;
typedef struct {
    uint8_t cols, rows, zoom, reserved;
} grid_t;
typedef struct {
    city_map_t map;
    grid_t grid;
} area_t;
_Static_assert(sizeof(grid_t) == 4 && sizeof(area_t) == 20, "SMV3 layout");
_Static_assert(MAX_TILES <= UINT32_MAX / TILE_LIMIT, "transfer counter");

static int tile_count(grid_t grid)
{
    return grid.cols * grid.rows;
}
typedef struct { int16_t x, y; } point_t;
_Static_assert(sizeof(legacy_map_t) == 12 && sizeof(point_t) == 4, "SMV1 layout");

typedef struct {
    os_file_t *file;
    uint32_t size, at, start, used;
    uint8_t bytes[CHUNK];
} input_t;

static bool take(input_t *in, void *data, size_t n)
{
    if (in->at > in->size || n > in->size - in->at)
        return false;
    while (n) {
        if (in->at < in->start || in->at >= in->start + in->used) {
            if (in->at != in->start + in->used && !os_seek(in->file, in->at))
                return false;
            in->start = in->at;
            in->used = os_read(in->file, in->bytes, CHUNK);
            if (!in->used)
                return false;
        }
        size_t pos = in->at - in->start, m = in->used - pos;
        if (m > n)
            m = n;
        memcpy(data, in->bytes + pos, m);
        data = (uint8_t *)data + m;
        in->at += m;
        n -= m;
    }
    return true;
}

/* The protobuf cursor always stays within the enclosing message. */
static bool number(input_t *in, uint32_t end, uint32_t *value)
{
    *value = 0;
    for (unsigned shift = 0; shift < 35; shift += 7) {
        uint8_t b;
        if (in->at >= end || !take(in, &b, 1) || (shift == 28 && b > 15))
            return false;
        *value |= (uint32_t)(b & 127) << shift;
        if (!(b & 128))
            return true;
    }
    return false;
}

typedef struct {
    uint32_t tag, end, value;
} part_t;

static bool part(input_t *in, uint32_t end, part_t *p)
{
    uint32_t size;
    if (!number(in, end, &p->tag) || p->tag < 8)
        return false;
    switch (p->tag & 7) {
    case 0:
        /* IDs may be 64-bit. Only the small type and extent fields matter. */
        p->value = 0;
        for (unsigned i = 0; i < 10; ++i) {
            uint8_t b;
            if (in->at >= end || !take(in, &b, 1) || (i == 9 && b > 1))
                return false;
            if (i < 4)
                p->value |= (uint32_t)(b & 127) << (7 * i);
            if (!(b & 128)) {
                p->end = in->at;
                return true;
            }
        }
        return false;
    case 1: size = 8; break;
    case 2:
        if (!number(in, end, &size))
            return false;
        break;
    case 5: size = 4; break;
    default: return false;
    }
    if (size > end - in->at)
        return false;
    p->end = in->at + size;
    return true;
}

typedef struct {
    input_t in;
    os_file_t *out;
    uint32_t written, buffered, end;
    uint8_t buf[CHUNK];
    int tile, kind, key, values, names;
    uint16_t offsets[512];
    /* A request finishes before the tile dictionary is built. */
    union {
        char pool[8192];
        uint8_t response[8192];
    };
    point_t points[MAX_PATH];
    bool bad_card, seen, local;
} compiler_t;

static bool flush_paths(compiler_t *c)
{
    if (c->buffered && !os_write(c->out, c->buf, c->buffered)) {
        c->bad_card = true;
        return false;
    }
    c->buffered = 0;
    return true;
}

static bool append(compiler_t *c, const void *data, unsigned n)
{
    if (n > CHUNK || n > MAP_LIMIT - c->written)
        return false;
    if (c->buffered + n > CHUNK && !flush_paths(c))
        return false;
    memcpy(c->buf + c->buffered, data, n);
    c->buffered += n;
    c->written += n;
    return true;
}

static bool record(compiler_t *c, int kind, int count, const char *name)
{
    if (kind >= STREET) {
        if (!name || !*name || !count || !valid_utf8(name, strlen(name)))
            return true;
        unsigned n = strlen(name);
        uint8_t head[] = {kind, n};
        return append(c, head, 2) && append(c, &c->points[count / 2], sizeof(point_t)) &&
               append(c, name, n);
    }
    if (count < (kind < RIVER ? 3 : 2))
        return true;
    uint8_t head[] = {kind, count};
    return append(c, head, 2) && append(c, c->points, count * sizeof(point_t));
}

static int style(const char *layer)
{
    if (!strcmp(layer, "transportation")) return LOCAL;
    if (!strcmp(layer, "water")) return BLUE;
    if (!strcmp(layer, "waterway")) return RIVER;
    if (!strcmp(layer, "park") || !strcmp(layer, "landcover")) return LAND;
    if (!strcmp(layer, "transportation_name")) return STREET;
    if (!strcmp(layer, "place")) return PLACE;
    return 0;
}

static int road_kind(const char *name)
{
    if (!strcmp(name, "motorway") || !strcmp(name, "trunk") || !strcmp(name, "primary"))
        return FAST;
    if (!strcmp(name, "secondary") || !strcmp(name, "tertiary"))
        return MAIN;
    if (!strcmp(name, "path") || !strcmp(name, "service") || !strcmp(name, "track") ||
        !strcmp(name, "rail") || !strcmp(name, "transit"))
        return TRACK;
    return LOCAL;
}

static bool text_field(input_t *in, uint32_t end, char *out, unsigned max)
{
    unsigned n = end - in->at;
    out[0] = 0;
    if (n >= max)
        return true;
    if (!take(in, out, n))
        return false;
    out[n] = 0;
    return true;
}

/* A layer stores its dictionary after its features. Only one key is needed
 * per layer. Oversized names and unknown layers are safe to skip. */
static bool dictionary(compiler_t *c, uint32_t end)
{
    input_t *in = &c->in;
    uint32_t start = in->at, extent = TILE;
    int keys = 0;
    c->values = c->kind = 0;
    c->key = -1;
    c->pool[0] = 0;
    c->names = 1;
    while (in->at < end) {
        part_t p;
        char word[64];
        if (!part(in, end, &p))
            return false;
        if (p.tag == 10) {
            if (!text_field(in, p.end, word, sizeof word))
                return false;
            c->kind = style(word);
            c->seen = true;
            if (!c->kind)
                break;
        } else if (p.tag == 26) {
            if (!text_field(in, p.end, word, sizeof word))
                return false;
            if (!strcmp(word, c->kind >= STREET ? "name" : "class"))
                c->key = keys;
            ++keys;
        } else if (p.tag == 34 && c->values < 512) {
            c->offsets[c->values] = 0;
            part_t v;
            if (in->at < p.end && part(in, p.end, &v) && v.tag == 10) {
                unsigned n = v.end - in->at;
                if (n && n < 64 && c->names + n < sizeof c->pool) {
                    if (!text_field(in, v.end, c->pool + c->names, 64))
                        return false;
                    c->offsets[c->values] = c->names;
                    c->names += n + 1;
                }
            }
            ++c->values;
        } else if (p.tag == 40)
            extent = p.value;
        in->at = p.end;
    }
    if (!c->kind || extent != TILE) {
        in->at = end;
        return true;
    }
    c->end = end;
    in->at = start;
    return true;
}

static int delta_value(uint32_t v)
{
    return (v & 1) ? -1 - (int)(v >> 1) : (int)(v >> 1);
}

static bool geometry(compiler_t *c, uint32_t end, int kind, const char *name)
{
    input_t *in = &c->in;
    int x = 0, y = 0, n = 0, every = 1, seen = 0;
    while (in->at < end) {
        uint32_t cmd;
        if (!number(in, end, &cmd) || cmd < 8)
            return false;
        int op = cmd & 7;
        if (op == 7)
            continue;
        if (op != 1 && op != 2)
            return false;
        for (uint32_t left = cmd >> 3; left; --left) {
            uint32_t dx, dy;
            if (!number(in, end, &dx) || !number(in, end, &dy) || dx > 65535 || dy > 65535)
                return false;
            x += delta_value(dx);
            y += delta_value(dy);
            if (x < -TILE || x > SIDE || y < -TILE || y > SIDE)
                return false;
            if (op == 1) {
                if (!record(c, kind, n, name))
                    return false;
                n = seen = 0;
                every = 1;
            }
            if (seen++ % every)
                continue;
            if (n == MAX_PATH) {
                if (kind >= RIVER && kind < STREET) {
                    if (!record(c, kind, n, name))
                        return false;
                    c->points[0] = c->points[n - 1];
                    n = 1;
                } else {
                    for (int i = 0; i < n / 2; ++i)
                        c->points[i] = c->points[i * 2];
                    n /= 2;
                    every *= 2;
                }
            }
            int index = c->local ? 0 : c->tile;
            c->points[n++] = (point_t){x + (index % 2) * TILE, y + (index / 2) * TILE};
        }
    }
    return record(c, kind, n, name);
}

static bool feature(compiler_t *c, uint32_t end)
{
    input_t *in = &c->in;
    const char *word = "";
    uint32_t type = 0, from = 0, to = 0;
    while (in->at < end) {
        part_t p;
        if (!part(in, end, &p))
            return false;
        if (p.tag == 18) {
            while (in->at < p.end) {
                uint32_t key, value;
                if (!number(in, p.end, &key) || !number(in, p.end, &value))
                    return false;
                if ((int)key == c->key && value < (unsigned)c->values)
                    word = c->pool + c->offsets[value];
            }
        } else if (p.tag == 24)
            type = p.value;
        else if (p.tag == 34) {
            from = in->at;
            to = p.end;
        }
        in->at = p.end;
    }
    int kind = c->kind;
    if (!from || (kind < RIVER && type != 3) || (kind >= RIVER && kind < PLACE && type != 2))
        return true;
    if (kind == LOCAL)
        kind = road_kind(word);
    in->at = from;
    return geometry(c, to, kind, word);
}

/* One bounded batch of features. Advance monotonically except for the
 * dictionary pass and the geometry inside the current feature. */
static int compile_step(compiler_t *c)
{
    input_t *in = &c->in;
    uint32_t start = in->at;
    for (unsigned i = 0; i < 192 && in->at < in->size; ++i) {
        if (in->at == c->end)
            c->end = 0;
        part_t p;
        if (!part(in, c->end ? c->end : in->size, &p))
            return -1;
        if (!c->end && p.tag == 26) {
            if (!dictionary(c, p.end))
                return -1;
            break;
        }
        if (c->end && p.tag == 18 && !feature(c, p.end))
            return -1;
        in->at = p.end;
        if (in->at - start >= 8192)
            break;
    }
    return in->at < in->size ? 0 : c->seen ? 1 : -1;
}
