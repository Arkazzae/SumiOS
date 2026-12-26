#include "../common/picker.h"

enum { ACCENT = 0x70e2cc, VIEW = 112 };
#include "vector.h"
static int bound(int x, int max);
static void degrees(char out[16], int64_t value, int divisor);
#include "download.h"

typedef struct {
    input_t in;
    grid_t grid;
    uint32_t offsets[MAX_TILES + 1];
    int next, ox, oy;
    bool indexed;
    gfx_point_t points[MAX_PATH];
    struct { int x, y, w; char name[64]; } labels[9];
    int count;
} paint_t;

typedef struct {
    uint32_t hash;
    int x, y;
} pin_t;
typedef struct {
    uint32_t offset, stride;
    int width, height;
} layer_t;
typedef struct {
    picker_t list;
    os_file_t *file;
    uint32_t offset, hash;
    layer_t layers[3];
    int level, south, west, north, east;
    bool geo, info;
    int width, height, x, y, zoom, row;
    bool topdown, marked, failed;
    pin_t pin;
    int mode;
    bool vector, rescan;
    uint32_t bytes;
    city_map_t city;
    union {
        uint8_t view[VIEW][GFX_W];
        paint_t paint;
        download_t download;
    };
} map_t;
_Static_assert(sizeof(map_t) <= OS_MEMORY_MAX, "map state");

#include "paint.h"

/* Keep one list of both map formats, including old desktop exports. */
static bool ends(const char *name, const char *suffix)
{
    size_t n = strlen(name), m = strlen(suffix);
    if (n <= m)
        return false;
    for (size_t i = 0; i < m; ++i)
        if (lower((uint8_t)name[n - m + i]) != suffix[i])
            return false;
    return true;
}

static int64_t library(picker_t *p, gfx_surface_t *s, int64_t now)
{
    for (int i = 0; p->scan && i < 24; ++i) {
        os_entry_t e;
        if (!os_folder_next(p->scan, &e)) {
            stop_scan(p);
            break;
        }
        if (e.folder || e.name[0] == '.' || (!ends(e.name, ".bmp") && !ends(e.name, ".smap")))
            continue;
        if (p->count == PICKS) {
            p->more = true;
            stop_scan(p);
            break;
        }
        int j = p->count++;
        while (j && strcmp(e.name, p->names[j - 1]) < 0) {
            strcpy(p->names[j], p->names[j - 1]);
            --j;
        }
        if (p->selected && j <= p->selected)
            p->selected++;
        copy_text(p->names[j], sizeof p->names[j], e.name);
    }
    os_folder_t *scan = p->scan;
    p->scan = NULL;
    pick_draw(p, s, now, T(TITLE), ACCENT);
    p->scan = scan;
    if (!p->count && !p->failed && !p->no_card) {
        fill(s, 0, 42, GFX_W, 55, NIGHT);
        C(120, 59, T(EMPTY), RowB, WHITE);
        C(120, 85, T(NEW), SmallB, ACCENT);
    }
    return scan ? now : OS_NEVER;
}

static void start(void *app, int64_t now)
{
    (void)now;
    map_t *a = app;
    browse(&a->list, "/maps", ".bmp, *.smap", NULL);
}
static void finish(void *app)
{
    map_t *a = app;
    stop_scan(&a->list);
    if (a->mode != LIBRARY) {
        if (pending_http(a->mode))
            os_cancel();
        cleanup(&a->download);
        a->mode = LIBRARY;
        os_typing(false);
    }
    if (a->file)
        os_close(a->file);
    a->file = NULL;
}
static uint32_t u32(const uint8_t *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}
/* tools/map.py writes a normal BMP followed by two smaller views. A pixel
 * in those views represents 2 or 4 pixels on the original map. Pins and the
 * cursor always use the original coordinates. */
static bool layers(map_t *a, uint32_t size, uint32_t header)
{
    uint8_t tag[20];
    a->geo = a->info = false;
    a->level = 0;
    a->hash = size;
    if (header == 40 && a->offset == 54 + sizeof tag) {
        if (os_read(a->file, tag, sizeof tag) != sizeof tag)
            return false;
        if (!memcmp(tag, "OSM1", 4)) {
            a->south = (int32_t)u32(tag + 4);
            a->west = (int32_t)u32(tag + 8);
            a->north = (int32_t)u32(tag + 12);
            a->east = (int32_t)u32(tag + 16);
            if (!a->topdown || a->width < 2 || a->height < 2 ||
                a->south < -85000000 || a->north > 85000000 || a->south >= a->north ||
                a->west < -180000000 || a->east > 180000000 || a->west >= a->east)
                return false;
            a->geo = true;
            for (size_t i = 0; i < sizeof tag; ++i)
                a->hash = (a->hash ^ tag[i]) * 16777619u;
        }
    }
    uint32_t offset = a->offset;
    for (int i = 0; i < (a->geo ? 3 : 1); ++i) {
        layer_t *layer = &a->layers[i];
        int scale = 1 << i;
        layer->width = (a->width + scale - 1) / scale;
        layer->height = (a->height + scale - 1) / scale;
        layer->stride = (layer->width * 3 + 3) & ~3;
        layer->offset = offset;
        uint32_t length = layer->stride * layer->height;
        if (length > size - offset)
            return false;
        offset += length;
    }
    return true;
}

static bool bitmap(map_t *a, uint32_t size)
{
    uint8_t h[54];
    if (os_read(a->file, h, sizeof h) != sizeof h || memcmp(h, "BM", 2) ||
        u32(h + 14) < 40 || u32(h + 26) != 0x00180001 || u32(h + 30))
        return false;
    a->offset = u32(h + 10);
    a->width = (int32_t)u32(h + 18);
    a->height = (int32_t)u32(h + 22);
    if (a->width < 1 || a->width > 16384 || !a->height || a->height < -16384 || a->height > 16384 ||
        a->offset < sizeof h || a->offset > size || u32(h + 14) > a->offset - 14)
        return false;
    a->topdown = a->height < 0;
    if (a->topdown)
        a->height = -a->height;
    if (!layers(a, size, u32(h + 14)))
        return false;
    a->x = a->width / 2;
    a->y = a->height / 2;
    return true;
}

static bool load_map(map_t *a)
{
    uint32_t size;
    a->file = pick_file(&a->list, &size);
    if (!a->file)
        return false;
    a->vector = false;
    if (ends(a->list.names[a->list.selected], ".smap")) {
        uint8_t h[sizeof(city_map_t)];
        if (os_read(a->file, h, sizeof h) != sizeof h || !city_header(a, h, size))
            return false;
    } else if (!bitmap(a, size))
        return false;
    a->zoom = 1;
    a->row = 0;
    a->failed = false;
    for (const char *p = a->list.names[a->list.selected]; *p; p++)
        a->hash = (a->hash ^ (unsigned char)*p) * 16777619u;
    a->marked = os_load("pin", &a->pin, sizeof a->pin) == sizeof a->pin && a->pin.hash == a->hash &&
                a->pin.x >= 0 && a->pin.x < a->width && a->pin.y >= 0 && a->pin.y < a->height;
    return true;
}
static int bound(int x, int max)
{
    return x < 0 ? 0 : x >= max ? max - 1 : x;
}
static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    map_t *a = app;
    if (a->mode != LIBRARY) {
        if (a->mode == COMPLETE && k->code == OS_KEY_ENTER && k->kind == OS_PRESS) {
            copy_text(a->list.names[0], sizeof a->list.names[0], a->download.dest + 6);
            a->list.selected = 0;
            a->list.count = 1;
            a->mode = LIBRARY;
            a->rescan = true;
            if (!load_map(a)) {
                finish(a);
                a->list.failed = true;
            }
        } else {
            download_key(&a->download, &a->mode, k);
            if (a->mode == LIBRARY)
                start(a, now);
        }
        return true;
    }
    if (!a->file) {
        if (k->kind == OS_PRESS && (lower(k->code) == 'd' ||
            (k->code == OS_KEY_ENTER && !a->list.count && !a->list.failed))) {
            if (a->list.scan)
                return true;
            memset(&a->download, 0, sizeof a->download);
            uint32_t free_kb, total;
            if (!os_space(&free_kb, &total))
                notice(&a->download, &a->mode, TEXT_NOCARD);
            else if (a->list.count >= PICKS)
                notice(&a->download, &a->mode, TEXT_CROWDED);
            else {
                a->mode = TYPING;
                os_typing(true);
            }
            return true;
        }
        if (pick_key(&a->list, k))
            return true;
        if (k->code != OS_KEY_ENTER)
            return false;
        if (a->list.count && !load_map(a)) {
            finish(a);
            a->list.failed = true;
        }
        return true;
    }
    if (k->kind == OS_RELEASE)
        return true;
    if (a->geo && lower(k->code) == 'i') {
        if (k->kind == OS_PRESS)
            a->info = !a->info;
        if (a->vector)
            a->row = 0;
        return true;
    }
    if (a->info) {
        if (k->code == OS_KEY_ESC || k->code == OS_KEY_ENTER)
            a->info = false;
        return true;
    }
    int delta = ((a->vector ? 192 : 24) << a->level) / a->zoom;
    unsigned code = lower(k->code);
    if (a->vector && a->paint.indexed && (code == 'w' || code == 'a' || code == 's' || code == 'd')) {
        delta = TILE;
        code = code == 'w' ? OS_KEY_UP : code == 's' ? OS_KEY_DOWN :
               code == 'a' ? OS_KEY_LEFT : OS_KEY_RIGHT;
    }
    switch (code) {
    case OS_KEY_ESC:
        finish(a);
        if (a->rescan) {
            start(a, now);
            a->rescan = false;
        }
        return true;
    case OS_KEY_LEFT:
        a->x -= delta;
        break;
    case OS_KEY_RIGHT:
        a->x += delta;
        break;
    case OS_KEY_UP:
        a->y -= delta;
        break;
    case OS_KEY_DOWN:
        a->y += delta;
        break;
    case '=':
    case '+':
        if (a->level)
            --a->level;
        else if (a->zoom < (a->vector ? 8 : 4))
            a->zoom *= 2;
        break;
    case '-':
        if (a->zoom > 1)
            a->zoom /= 2;
        else if (a->geo && a->level < 2)
            ++a->level;
        break;
    case 'c':
        a->x = a->vector ? a->city.cx : a->width / 2;
        a->y = a->vector ? a->city.cy : a->height / 2;
        break;
    case 'p':
        if (!a->marked)
            return true;
        a->x = a->pin.x;
        a->y = a->pin.y;
        break;
    case OS_KEY_ENTER:
        if (k->kind == OS_PRESS) {
            a->pin = (pin_t){a->hash, a->x, a->y};
            a->marked = true;
            a->failed = !os_save("pin", &a->pin, sizeof a->pin);
            if (a->vector)
                a->row = 0;
        }
        return true;
    default:
        return true;
    }
    a->x = bound(a->x, a->width);
    a->y = bound(a->y, a->height);
    a->row = 0;
    return true;
}

/* Decode only visible spans. Read bottom-up files in storage order too,
 * so a forward scan does not have to walk the FAT from the start. */
static bool strip(map_t *a)
{
    int z = a->zoom;
    const layer_t *layer = &a->layers[a->level];
    int left = (a->x >> a->level) - GFX_W / 2 / z, right = left + GFX_W / z;
    int from = left < 0 ? 0 : left, to = right > layer->width ? layer->width : right;
    size_t bytes = (to - from) * 3;
    uint8_t bgr[GFX_W * 3];
    for (int n = 0; n < 12 && a->row < VIEW; n++) {
        int y = a->topdown ? a->row : VIEW - z - a->row;
        int sy = (a->y >> a->level) + (y - VIEW / 2) / z;
        a->row += z;
        if (sy < 0 || sy >= layer->height)
            continue;
        int at = a->topdown ? sy : layer->height - 1 - sy;
        if (!os_seek(a->file, layer->offset + layer->stride * at + 3 * from) ||
            os_read(a->file, bgr, bytes) != bytes)
            return false;
        for (int x = from; x < to; x++) {
            const uint8_t *c = &bgr[3 * (x - from)];
            uint8_t shade = (c[2] & 0xe0) | ((c[1] & 0xe0) >> 3) | (c[0] >> 6);
            memset(a->view[y] + (x - left) * z, shade, z);
        }
        for (int i = 1; i < z; i++)
            memcpy(a->view[y + i], a->view[y], GFX_W);
    }
    return true;
}
/* Signed millionths of a degree. Round only after interpolation, including
 * at negative longitudes and south of the equator. */
static void degrees(char out[16], int64_t value, int divisor)
{
    int units = (int)(((value < 0 ? -value : value) + divisor / 2) / divisor);
    snprintf(out, 16, "%s%d.%05d", value < 0 && units ? "-" : "", units / 100000, units % 100000);
}

static void coordinate(char out[16], int first, int last, int position, int extent)
{
    int64_t sum = (int64_t)first * (extent - 1 - position) + (int64_t)last * position;
    degrees(out, sum, 10 * (extent - 1));
}

static void details(const map_t *a, gfx_surface_t *s)
{
    char lat[16], lon[16], coords[36];
    if (a->vector) {
        degrees(lat, latitude(a), 10);
        degrees(lon, longitude(a), 10);
    } else {
        coordinate(lat, a->north, a->south, a->y, a->height);
        coordinate(lon, a->west, a->east, a->x, a->width);
    }
    snprintf(coords, sizeof coords, "%s, %s", lat, lon);
    clear(s, NIGHT);
    C(120, 23, T(POSITION), SmallB, ACCENT);
    C(120, 46, coords, Mono, WHITE);
    if (a->vector)
        C(120, 62, "OpenFreeMap · © OpenMapTiles", Caption, SOFT);
    C(120, 76, "© OpenStreetMap contributors", CaptionB, WHITE);
    C(120, 92, "openstreetmap.org/copyright", Caption, SOFT);
    C(120, 122, a->vector && a->paint.indexed ? T(MOVE) : T(BACK), CaptionB, ACCENT);
}

static void paint_bitmap(map_t *a, gfx_surface_t *s)
{
    clear(s, NIGHT);
    uint16_t *dst = s->pixels;
    int z = a->zoom, cx = a->x >> a->level, cy = a->y >> a->level;
    const layer_t *layer = &a->layers[a->level];
    for (int y = 0; y < VIEW; y++) {
        if ((a->topdown ? y : VIEW - y - 1) >= a->row)
            continue;
        int sy = cy + (y / z - VIEW / 2 / z);
        if (sy < 0 || sy >= layer->height)
            continue;
        for (int x = 0; x < GFX_W; x++) {
            int sx = cx + (x / z - GFX_W / 2 / z);
            if (sx < 0 || sx >= layer->width)
                continue;
            unsigned c = a->view[y][x];
            dst[y * GFX_W + x] =
                gfx_rgb((c >> 5) * 255 / 7, ((c >> 2) & 7) * 255 / 7, (c & 3) * 85);
        }
    }
    gfx_surface_dirty(s, 0, GFX_W);
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    map_t *a = app;
    if (a->mode != LIBRARY)
        return download_draw(&a->download, &a->mode, s, now);
    if (a->file && a->info) {
        details(a, s);
        return OS_NEVER;
    }
    if (a->file && a->row < VIEW && !(a->vector ? paint_city(a, s) : strip(a))) {
        finish(a);
        a->list.failed = true;
    }
    if (!a->file)
        return library(&a->list, s, now);
    if (!a->vector)
        paint_bitmap(a, s);
    else if (a->row < VIEW)
        return now;
    fill(s, 0, VIEW, GFX_W, GFX_H - VIEW, NIGHT);
    int z = a->zoom, scale = (8 << a->level) / z;
    int dx = 0, dy = 0;
    if (a->marked) {
        dx = a->vector ? screen(a->pin.x - a->x, scale) : ((a->pin.x >> a->level) - (a->x >> a->level)) * z;
        dy = a->vector ? screen(a->pin.y - a->y, scale) : ((a->pin.y >> a->level) - (a->y >> a->level)) * z;
    }
    if (a->marked && abs(dx) < 114 && abs(dy) < 50) {
        circle(s, 120 + dx, 56 + dy, 6, WHITE);
        circle(s, 120 + dx, 56 + dy, 4, 0xe34958);
    }
    ring(s, 120, 56, 9, 3, NIGHT);
    ring(s, 120, 56, 9, 1, WHITE);
    char coords[36];
    if (a->geo) {
        snprintf(coords, sizeof coords, a->level ? "1/%dx" : "%dx", a->level ? 1 << a->level : z);
        L(6, 128, coords, CaptionB, WHITE);
        L(40, 128, "© OpenStreetMap", Caption, SOFT);
        box(s, 215, 5, 20, 19, 5, NIGHT);
        L(223, 19, "I", SmallB, ACCENT);
    } else {
        snprintf(coords, sizeof coords, "%dx  %d, %d", z, a->x, a->y);
        L(9, 128, coords, Mono, WHITE);
    }
    R(231, 128,
      a->failed    ? T(SAVE)
      : !a->marked ? T(PIN)
      : dx || dy   ? T(JUMP)
                   : T(SAVED),
      CaptionB, ACCENT);
    return a->row < VIEW ? now : OS_NEVER;
}
const os_app_t app_map = {SUMIOS_API, sizeof(map_t), start, finish, key, draw};
