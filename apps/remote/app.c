/* Address and command bytes are in protocol order (LSB first). */
#include "../common/scene_side.h"
enum { LIST, PAD, TEST, CHECK_CODE, NAME, REMOVE };
enum {
    BG = 0x191d29,
    DIM = 0xa7adc0,
    BLUE = 0x2061dc,
    YELLOW = 0xf5a520,
    RED = 0xc83230,
    GREEN = 0x107868
};
typedef struct {
    char name[32], brand[20];
    uint8_t address, command[6], samsung;
} device_t;
static const device_t tv[] = {{"LG TV", "LG", 4, {8, 2, 3, 0, 1, 9}, 0},
                              {"Samsung TV", "Samsung", 7, {2, 7, 11, 18, 16, 15}, 1}};
typedef struct {
    device_t presets[12], saved[10];
    int screen, total, count, row, candidate, button;
    int64_t flash;
    char name[32];
    const char *error;
} remote_t;

static void read_presets(remote_t *a)
{
    os_file_t *f = os_open("/remote.txt", OS_READ);
    if (!f)
        return;
    char data[1601];
    size_t n = os_read(f, data, sizeof data - 1);
    os_close(f);
    data[n] = 0;
    for (char *p = data, *next; p && *p && a->total < 12; p = next) {
        next = strchr(p, '\n');
        if (next)
            *next++ = 0;
        p[strcspn(p, "\r")] = 0;
        char *type = strchr(p, ';');
        if (!type || type == p || (size_t)(type - p) >= sizeof a->presets[0].brand ||
            !valid_utf8(p, type - p))
            continue;
        *type++ = 0;
        char *values = strchr(type, ';');
        if (!values)
            continue;
        *values++ = 0;
        device_t d = {.samsung = !strcmp(type, "Samsung32")};
        if (!d.samsung && strcmp(type, "NEC"))
            continue;
        strcpy(d.brand, p);
        int i = 0;
        for (; i < 7; i++) {
            if (strspn(values, "0123456789ABCDEFabcdef") != 2)
                break;
            uint8_t v = (uint8_t)strtoul(values, NULL, 16);
            if (!i)
                d.address = v;
            else
                d.command[i - 1] = v;
            if (values[2] != (i == 6 ? 0 : ';'))
                break;
            if (i < 6)
                values += 3;
        }
        if (i == 7)
            a->presets[a->total++] = d;
    }
}
static void open_app(void *app, int64_t now)
{
    (void)now;
    remote_t *a = app;
    memcpy(a->presets, tv, sizeof tv);
    a->total = 2;
    read_presets(a);
    size_t n = os_load("remotes", a->saved, sizeof a->saved);
    if (n && n <= sizeof a->saved && n % sizeof(device_t) == 0) {
        a->count = (int)(n / sizeof(device_t));
        for (int i = 0; i < a->count; i++) {
            a->saved[i].name[31] = a->saved[i].brand[19] = 0;
        }
    } else {
        memcpy(a->saved, tv, sizeof tv);
        a->count = 2;
    }
}
static void close_app(void *app)
{
    (void)app;
    os_typing(false);
}
static bool send(remote_t *a, const device_t *d, int button, int64_t now)
{
    if (!os_ir(d->address, d->command[button], d->samsung)) {
        a->error = T(ERROR);
        return false;
    }
    a->flash = now + 170000;
    return true;
}
static void store(remote_t *a)
{
    if (!os_save("remotes", a->saved, sizeof(device_t) * a->count))
        a->error = T(FULL);
    a->screen = LIST;
    os_typing(false);
}
static bool key(void *app, const os_key_t *k, int64_t now)
{
    remote_t *a = app;
    if (k->kind == OS_RELEASE)
        return true;
    int c = lower(k->code), d = arrow(c);
    if (k->kind == OS_REPEAT &&
        (!d && a->screen != NAME && !(a->screen == PAD && (c == '+' || c == '-' || c == '='))))
        return true;
    a->error = NULL;
    if (c == OS_KEY_ESC) {
        if (a->screen == LIST)
            return false;
        a->screen = LIST;
        os_typing(false);
        return true;
    }
    switch (a->screen) {
    case LIST:
        if (d)
            a->row = step(a->row, d, a->count + (a->count < 10));
        if (c == OS_KEY_ENTER) {
            a->button = 0;
            a->screen = a->row < a->count ? PAD : TEST;
        }
        if (c == OS_KEY_DELETE && a->row < a->count && a->count > 1)
            a->screen = REMOVE;
        break;
    case REMOVE:
        if (c == OS_KEY_ENTER) {
            a->count--;
            memmove(&a->saved[a->row], &a->saved[a->row + 1],
                    (a->count - a->row) * sizeof(device_t));
            store(a);
        }
        break;
    case PAD: {
        static const int move[6][4] = {{5, 1, 0, 0}, {0, 3, 2, 2}, {0, 4, 1, 1},
                                       {1, 5, 4, 4}, {2, 5, 3, 3}, {3, 0, 5, 5}};
        if (d)
            a->button = move[a->button][c == OS_KEY_LEFT    ? 0
                                        : c == OS_KEY_RIGHT ? 1
                                        : c == OS_KEY_UP    ? 2
                                                            : 3];
        int b = c == 'p'               ? 0
                : c == '+' || c == '=' ? 1
                : c == '-'             ? 2
                : c == ']'             ? 3
                : c == '['             ? 4
                : c == 'm'             ? 5
                : c == OS_KEY_ENTER    ? a->button
                                       : -1;
        if (b >= 0) {
            a->button = b;
            send(a, &a->saved[a->row], b, now);
        }
        break;
    }
    case TEST:
        if (d)
            a->candidate = step(a->candidate, d, a->total);
        if (c == OS_KEY_ENTER && send(a, a->presets + a->candidate, 0, now)) {
            a->screen = CHECK_CODE;
            a->button = 0;
        }
        break;
    case CHECK_CODE:
        if (d)
            a->button ^= 1;
        if (c == OS_KEY_ENTER) {
            if (a->button) {
                a->candidate = step(a->candidate, 1, a->total);
                a->screen = TEST;
            } else {
                a->screen = NAME;
                a->name[0] = 0;
                os_typing(true);
            }
        }
        break;
    case NAME:
        if (c == OS_KEY_ENTER && *a->name) {
            device_t *dev = a->saved + a->count++;
            *dev = a->presets[a->candidate];
            strcpy(dev->name, a->name);
            store(a);
        } else
            edit(a->name, sizeof a->name, k, false);
        break;
    }
    return true;
}
/* The remote control itself. When its light fails, the lamp is red and the waves are dark. */
static void failed(gfx_surface_t *s, bool light)
{
    static const unsigned keys[] = {RED, GREEN, BLUE, YELLOW, BLUE, YELLOW};
    clear(s, BG);
    L(12, 25, T(TITLE), Title, WHITE);
    box(s, 162, 50, 52, 110, 13, 0x3a4359);
    box(s, 178, 46, 20, 8, 3, light ? RED : 0x515b75);
    for (int i = 0; i < 6; i++)
        box(s, 169 + 21 * (i % 2), 61 + 25 * (i / 2), 17, i < 2 ? 17 : 20, 6, keys[i]);
    for (int i = 0; light && i < 3; i++)
        gfx_arc(s, FX(188), FX(48), FX(14 + 10 * i), FX(4), -9000, 18000,
                (gfx_ink_t){rgb(0x515b75), (uint8_t)(255 - 75 * i)});
    beside(s, 12, 62, 136, light ? T(ERROR) : T(FULL), light ? T(RETRY) : T(LOST), WHITE, DIM);
}
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    remote_t *a = app;
    clear(s, BG);
    if (a->screen == LIST) {
        L(12, 25, T(TITLE), Title, WHITE);
        int n = a->count + (a->count < 10), start = first_row(a->row, n, 4);
        for (int i = start; i < n && i < start + 4; i++) {
            int y = 34 + 25 * (i - start);
            bool on = a->row == i;
            if (on)
                box(s, 4, y, 232, 24, 8, WHITE);
            if (i < a->count) {
                static const unsigned cols[] = {BLUE, GREEN, YELLOW, RED};
                box(s, 12, y + 4, 16, 16, 5, cols[i % 4]);
                int w = label(s, 228, y + 17, a->saved[i].brand, Small, on ? 0x515b87 : DIM,
                              GFX_RIGHT, 86);
                fit(36, y + 17, a->saved[i].name, on ? RowB : Row, on ? BG : WHITE, 182 - w);
            } else {
                L(13, y + 18, "+", Title, on ? BG : DIM);
                L(36, y + 17, T(ADD), Row, on ? BG : DIM);
            }
        }
    } else if (a->screen == PAD) {
        fit(12, 26, a->saved[a->row].name, Title, WHITE, 190);
        C(219, 25, "(•)", SmallB, now < a->flash ? YELLOW : DIM);
        L(12, 47, T(POWER), Caption, 0xff9595);
        L(73, 47, T(LEVEL), Caption, 0x93bdff);
        L(134, 47, T(CHANNEL), Caption, 0xffcb70);
        L(187, 47, T(MUTE), Caption, 0x69e2d4);
        static const int dims[][4] = {{12, 53, 56, 66},  {73, 53, 56, 28},  {73, 91, 56, 28},
                                      {134, 53, 48, 28}, {134, 91, 48, 28}, {187, 53, 41, 66}};
        static const unsigned cols[] = {RED, BLUE, BLUE, YELLOW, YELLOW, GREEN};
        for (int i = 0; i < 6; i++) {
            int x = dims[i][0], y = dims[i][1], w = dims[i][2], h = dims[i][3];
            if (a->button == i) {
                box(s, x - 3, y - 3, w + 6, h + 9, 11, WHITE);
                box(s, x - 1, y - 1, w + 2, h + 5, 9, BG);
            }
            box(s, x, y + 3, w, h, 8, (cols[i] >> 1) & 0x7f7f7f);
            box(s, x, y, w, h, 8, cols[i]);
            int cx = x + w / 2, cy = y + h / 2;
            if (i == 3 || i == 4) {
                int sign = i == 3 ? 1 : -1;
                line(s, cx, cy - 5 * sign, cx, cy + 5 * sign, 2, BG);
                for (int d = -1; d <= 1; d += 2)
                    line(s, cx, cy - 5 * sign, cx + 5 * d, cy, 2, BG);
            } else
                C(cx, cy + 6, i == 0 ? "P" : i == 1 ? "+" : i == 2 ? "-" : "M", Medium, WHITE);
        }
    } else if (a->screen == NAME) {
        L(12, 30, T(NAME), Title, WHITE);
        field(s, 12, 74, a->name, 216, WHITE, true);
    } else if (a->screen == REMOVE)
        message(s, BG, WHITE, T(REMOVE), T(CONFIRM));
    else {
        L(12, 25, a->presets[a->candidate].brand, Row, DIM);
        char b[20];
        snprintf(b, sizeof b, "%d / %d", a->candidate + 1, a->total);
        R(228, 25, b, Small, DIM);
        L(12, 57, a->screen == TEST ? T(TEST) : T(WORKED), Title, WHITE);
        box(s, 12, 70, 216, 6, 3, 0x31384b);
        box(s, 12, 70, 216 * (a->candidate + 1) / a->total, 6, 3, 0x6399f9);
        if (a->screen == TEST)
            C(120, 111, T(SEND), RowB, WHITE);
        else
            for (int i = 0; i < 2; i++) {
                bool on = i == a->button;
                box(s, 12 + 112 * i, 90, 104, 32, 10, on ? WHITE : 0x293044);
                C(64 + 112 * i, 111, i ? T(NEXT) : T(YES), RowB, on ? BG : WHITE);
            }
    }
    if (a->error)
        failed(s, a->error == T(ERROR));
    return a->flash > now ? a->flash : OS_NEVER;
}
const os_app_t app_remote = {SUMIOS_API, sizeof(remote_t), open_app, close_app, key, draw};
