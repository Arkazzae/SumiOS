#include "../common/picker.h"

enum { ACCENT = 0x70e2cc, VIEW = 112 };
typedef struct {
    uint32_t hash;
    int x, y;
} pin_t;
typedef struct {
    picker_t list;
    os_file_t *file;
    uint32_t offset, stride, hash;
    int width, height, x, y, zoom, row;
    bool topdown, marked, failed;
    pin_t pin;
    uint8_t view[VIEW][GFX_W];
} map_t;

static void start(void *app, int64_t now)
{
    (void)now;
    map_t *a = app;
    browse(&a->list, "/maps", ".bmp", NULL);
}
static void finish(void *app)
{
    map_t *a = app;
    stop_scan(&a->list);
    if (a->file)
        os_close(a->file);
    a->file = NULL;
}
static uint32_t u32(const uint8_t *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}
static bool load_map(map_t *a)
{
    uint8_t h[54];
    uint32_t size;
    a->file = pick_file(&a->list, &size);
    if (!a->file || os_read(a->file, h, sizeof h) != sizeof h || memcmp(h, "BM", 2) ||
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
    a->stride = (a->width * 3 + 3) & ~3;
    if (a->stride * a->height > size - a->offset)
        return false;
    a->x = a->width / 2;
    a->y = a->height / 2;
    a->zoom = 1;
    a->row = 0;
    a->failed = false;
    a->hash = size;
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
    if (!a->file) {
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
    int delta = 24 / a->zoom;
    switch (lower(k->code)) {
    case OS_KEY_ESC:
        finish(a);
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
        if (a->zoom < 4)
            a->zoom *= 2;
        break;
    case '-':
        if (a->zoom > 1)
            a->zoom /= 2;
        break;
    case 'c':
        a->x = a->width / 2;
        a->y = a->height / 2;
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
    int left = a->x - GFX_W / 2 / z, right = left + GFX_W / z;
    int from = left < 0 ? 0 : left, to = right > a->width ? a->width : right;
    size_t bytes = (to - from) * 3;
    uint8_t bgr[GFX_W * 3];
    for (int n = 0; n < 12 && a->row < VIEW; n++) {
        int y = a->topdown ? a->row : VIEW - z - a->row;
        int sy = a->y + (y - VIEW / 2) / z;
        a->row += z;
        if (sy < 0 || sy >= a->height)
            continue;
        int at = a->topdown ? sy : a->height - 1 - sy;
        if (!os_seek(a->file, a->offset + a->stride * at + 3 * from) ||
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
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    map_t *a = app;
    if (a->file && a->row < VIEW && !strip(a)) {
        finish(a);
        a->list.failed = true;
    }
    if (!a->file)
        return pick_draw(&a->list, s, now, T(TITLE), ACCENT);
    clear(s, NIGHT);
    uint16_t *dst = s->pixels;
    int z = a->zoom;
    for (int y = 0; y < VIEW; y++) {
        if ((a->topdown ? y : VIEW - y - 1) >= a->row)
            continue;
        int sy = a->y + (y / z - VIEW / 2 / z);
        if (sy < 0 || sy >= a->height)
            continue;
        for (int x = 0; x < GFX_W; x++) {
            int sx = a->x + (x / z - GFX_W / 2 / z);
            if (sx < 0 || sx >= a->width)
                continue;
            unsigned c = a->view[y][x];
            dst[y * GFX_W + x] =
                gfx_rgb((c >> 5) * 255 / 7, ((c >> 2) & 7) * 255 / 7, (c & 3) * 85);
        }
    }
    gfx_surface_dirty(s, 0, GFX_W);
    int dx = a->marked ? (a->pin.x - a->x) * z : 0, dy = a->marked ? (a->pin.y - a->y) * z : 0;
    if (a->marked && abs(dx) < 114 && abs(dy) < 50) {
        circle(s, 120 + dx, 56 + dy, 6, WHITE);
        circle(s, 120 + dx, 56 + dy, 4, 0xe34958);
    }
    ring(s, 120, 56, 9, 3, NIGHT);
    ring(s, 120, 56, 9, 1, WHITE);
    char coords[36];
    snprintf(coords, sizeof coords, "%dx  %d, %d", z, a->x, a->y);
    L(9, 128, coords, Mono, WHITE);
    R(231, 128,
      a->failed    ? T(SAVE)
      : !a->marked ? T(PIN)
      : dx || dy   ? T(JUMP)
                   : T(SAVED),
      CaptionB, ACCENT);
    return a->row < VIEW ? now : OS_NEVER;
}
const os_app_t app_map = {SUMIOS_API, sizeof(map_t), start, finish, key, draw};
