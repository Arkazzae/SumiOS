#include "../common/list.h"
#include "toolkit.h"

enum { BG = Paper, TILE = Card, MUTED = Dim, ORANGE = 0xff983d, GRID = 0x363b43, RED = 0xff7667 };

static const char *title(tool_t tool)
{
    switch (tool) {
    case CONNECTION:
        return T(CONNECTION);
    case BANDS:
        return T(BANDS);
    case MONITOR:
        return T(MONITOR);
    case PING:
        return "Ping";
    case DNS:
        return T(LOOKUP);
    default:
        return "Wake-on-LAN";
    }
}

static void symbol(gfx_surface_t *s, int x, int y, tool_t tool, unsigned color, unsigned bg)
{
    switch (tool) {
    case CONNECTION:
        for (int i = 0; i < 4; i++)
            box(s, x - 9 + i * 5, y + 3 - 4 * i, 3, 5 + 4 * i, 1, color);
        break;
    case BANDS:
        for (int i = 0; i < 5; i++) {
            int h = (int[]){3, 6, 9, 4, 7}[i];
            line(s, x - 8 + 4 * i, y - h, x - 8 + 4 * i, y + h, 2, color);
        }
        break;
    case MONITOR: {
        const gfx_point_t points[] = {{FX(x - 10), FX(y)},    {FX(x - 5), FX(y)},
                                      {FX(x - 2), FX(y - 8)}, {FX(x + 2), FX(y + 8)},
                                      {FX(x + 5), FX(y)},     {FX(x + 10), FX(y)}};
        gfx_polyline(s, points, 6, FX(2), ink(color));
        break;
    }
    case PING:
        ring(s, x, y, 8, 2, color);
        circle(s, x, y, 3, color);
        break;
    case DNS:
        ring(s, x - 2, y - 2, 6, 2, color);
        line(s, x + 3, y + 3, x + 8, y + 8, 2.5, color);
        break;
    default:
        ring(s, x, y + 1, 8, 2, color);
        fill(s, x - 4, y - 9, 8, 6, bg);
        line(s, x, y - 9, x, y, 2.5, color);
    }
}

static void menu(const toolkit_t *a, gfx_surface_t *s)
{
    bool network = a->tool >= PING;
    L(12, 22, "Toolkit", Title, WHITE);
    int tw = width(T(NETWORK), SmallB), ww = width("Wi-Fi", SmallB);
    R(228, 21, T(NETWORK), SmallB, network ? ORANGE : MUTED);
    R(214 - tw, 21, "Wi-Fi", SmallB, network ? MUTED : ORANGE);
    fill(s, network ? 228 - tw : 214 - tw - ww, 25, network ? tw : ww, 2, ORANGE);
    for (int i = 0; i < 3; i++) {
        tool_t tool = (network ? PING : CONNECTION) + i;
        bool active = a->tool == tool;
        unsigned bg = active ? WHITE : TILE;
        int y = 49 + 33 * i;
        list_card(s, y - 15, 30, active);
        symbol(s, 26, y, tool, active ? BG : ORANGE, bg);
        L(46, y + 5, title(tool), active ? RowB : Row, active ? BG : WHITE);
        if (active) {
            line(s, 213, y - 4, 217, y, 2.5, BG);
            line(s, 217, y, 213, y + 4, 2.5, BG);
        }
    }
}

static void header(gfx_surface_t *s, tool_t tool)
{
    symbol(s, 22, 16, tool, ORANGE, BG);
    L(41, 22, title(tool), Medium, WHITE);
}

static void details(const connection_t *w, gfx_surface_t *s)
{
    char buf[40];
    symbol(s, 22, 16, CONNECTION, ORANGE, BG);
    fit(41, 22, *w->name ? w->name : "Wi-Fi", Medium, WHITE, 187);
    snprintf(buf, sizeof buf, "%d dBm", w->rssi);
    L(12, 43, buf, SmallB, ORANGE);
    snprintf(buf, sizeof buf, "%s %d", T(CHANNEL), w->channel);
    C(120, 43, buf, SmallB, MUTED);
    R(228, 43, w->security, SmallB, WHITE);
    const char *keys[] = {"IPv4", T(MASK), T(GATEWAY), "DNS"};
    const char *values[] = {w->address, w->mask, w->gateway, w->dns};
    for (int i = 0; i < 4; i++) {
        int y = 62 + i * 16;
        L(12, y, keys[i], CaptionB, MUTED);
        R(228, y, values[i], Mono, WHITE);
    }
    C(120, 129, T(AGAIN), CaptionB, MUTED);
}

static int height(int dbm, int scale)
{
    if (dbm <= -100)
        return 2;
    return dbm >= -30 ? scale : 2 + (dbm + 100) * (scale - 2) / 70;
}

static void channels(const toolkit_t *a, gfx_surface_t *s)
{
    char buf[32];
    snprintf(buf, sizeof buf, "%s %d", T(CHANNEL), a->channel + 1);
    L(12, 43, buf, SmallB, MUTED);
    int dbm = a->levels[a->channel];
    snprintf(buf, sizeof buf, "%d dBm", dbm);
    R(228, 43, dbm == GAP ? T(EMPTY) : buf, SmallB, ORANGE);
    for (int i = 0; i < CHANNELS; i++) {
        int x = 16 + i * 16, level = a->levels[i];
        bool active = i == a->channel;
        int h = level == GAP ? 2 : height(level, 44);
        box(s, x - 5, 50, 10, 44, 2, TILE);
        fill(s, x - 5, 94 - h, 10, h, active ? ORANGE : level == GAP ? GRID : MUTED);
        snprintf(buf, sizeof buf, "%d", i + 1);
        if (active || i % 2 == 0)
            C(x, 109, buf, CaptionB, active ? ORANGE : MUTED);
    }
    L(12, 129, T(PICK), Caption, MUTED);
    R(228, 129, T(AGAIN), Caption, MUTED);
}

static void monitor(const toolkit_t *a, gfx_surface_t *s)
{
    const monitor_t *m = &a->monitor;
    char buf[48];
    snprintf(buf, sizeof buf, "%d dBm", a->wifi.rssi);
    L(12, 49, m->offline ? T(OFFLINE) : buf, m->offline ? SmallB : Title,
      m->offline ? RED : ORANGE);
    if (!m->offline)
        label(s, 228, 48, a->wifi.name, CaptionB, MUTED, GFX_RIGHT, 116);
    for (int i = 0; i < 3; i++)
        fill(s, 12, 59 + 23 * i, 216, 1, GRID);
    /* Never join the line across a disconnect. */
    gfx_point_t trace[HISTORY + 2];
    int n = 0;
    for (int i = 0; i < m->count; i++) {
        int x = 14 + 4 * (HISTORY - m->count + i);
        int level = m->samples[i];
        if (level == GAP) {
            fill(s, x - 2, 60, 4, 45, 0x4a1f19);
            fill(s, x - 2, 103, 4, 3, RED);
            continue;
        }
        int y = 107 - height(level, 48);
        trace[n++] = (gfx_point_t){FX(x), FX(y)};
        if (i + 1 < m->count && m->samples[i + 1] != GAP)
            continue;
        if (n > 1) {
            trace[n] = (gfx_point_t){FX(x), FX(106)};
            trace[n + 1] = (gfx_point_t){trace[0].x, FX(106)};
            gfx_polygon(s, trace, n + 2, (gfx_ink_t){rgb(ORANGE), 55});
            gfx_polyline(s, trace, n, FX(2), ink(ORANGE));
        }
        if (i + 1 == m->count || n == 1)
            circle(s, x, y, 3, ORANGE);
        n = 0;
    }
    snprintf(buf, sizeof buf, "%s %u", T(DROPS), m->drops);
    L(12, 128, buf, CaptionB, m->drops ? RED : MUTED);
    R(228, 128, T(RESET), Caption, MUTED);
}

static void input(const toolkit_t *a, gfx_surface_t *s)
{
    bool wake = a->tool == WAKE;
    if (a->screen == CONFIRM) {
        C(120, 55, T(WAKE), RowB, WHITE);
        C(120, 84, a->mac, Medium, ORANGE);
        C(120, 126, T(CONFIRM), CaptionB, MUTED);
        return;
    }
    L(12, 47, wake ? T(MAC) : T(HOST), CaptionB, MUTED);
    box(s, 9, 54, 222, 31, 7, WHITE);
    field(s, 16, 75, wake ? a->mac : a->host, 207, BG, true);
    const char *hint = wake ? T(MAC_HINT) : a->tool == PING ? T(PING_HINT) : "example.org";
    if (a->invalid)
        hint = wake ? T(BAD_MAC) : T(BAD_NAME);
    L(12, 103, hint, Caption, a->invalid ? RED : MUTED);
    C(120, 128, wake ? T(REVIEW) : T(RUN), CaptionB, ORANGE);
}

static void ping(const toolkit_t *a, gfx_surface_t *s)
{
    const ping_t *p = &a->ping;
    char buf[32];
    R(228, 21, p->address, Mono, MUTED);
    for (int i = 0; i < ECHOES; i++) {
        int x = 12 + i * 55;
        box(s, x, 35, 51, 30, 6, TILE);
        int ms = p->latency[i];
        snprintf(buf, sizeof buf, ms < 1000 ? "%d ms" : "%d", ms);
        C(x + 25, 55,
          i >= p->count ? "·"
          : ms < 0      ? "—"
                        : buf,
          ms >= 100 ? CaptionB : SmallB,
          i >= p->count ? MUTED
          : ms < 0      ? RED
                        : WHITE);
    }
    L(12, 83, T(AVERAGE), CaptionB, MUTED);
    R(228, 83, T(LOSS), CaptionB, MUTED);
    if (p->received)
        snprintf(buf, sizeof buf, "%d ms", (p->sum + p->received / 2) / p->received);
    L(12, 105, p->received ? buf : "—", Title, ORANGE);
    snprintf(buf, sizeof buf, "%d%%", (p->count - p->received) * 100 / p->count);
    R(228, 105, buf, Title, p->received == p->count ? WHITE : RED);
    C(120, 128, p->count == ECHOES ? T(EDIT) : T(CANCEL), CaptionB, MUTED);
}

/* The subject of the tool, large and dim, in the lower right corner. While the tool waits it works
 * there: `beat` counts on. Otherwise `beat` is -1 and it stands still, darker without Wi-Fi. */
enum { DIM = 0x6b3d17, LIT = 0xe0812f, OUT = 0x452810, FEEBLE = 0x33200f };

static void scene_wifi(gfx_surface_t *s, int beat, unsigned base)
{
    for (int i = 0; i < 4; i++)
        box(s, 151 + 22 * i, 116 - 18 * i, 17, 19 + 18 * i, 3, i < beat % 6 ? LIT : base);
}

static void scene_channels(gfx_surface_t *s, int beat, unsigned base)
{
    static const uint8_t levels[] = {22, 40, 30, 61, 45, 18, 34};
    for (int i = 0; i < 7; i++) {
        bool on = beat >= 0 && i == beat % 7;
        box(s, 150 + 13 * i, 60, 10, 75, 2, FEEBLE);
        if (beat >= 0)
            fill(s, 150 + 13 * i, 135 - levels[i], 10, levels[i], on ? LIT : base);
    }
}

static void scene_pulse(gfx_surface_t *s, int beat, unsigned base)
{
    static const uint8_t at[][2] = {{148, 98}, {166, 98}, {177, 66}, {193, 130},
                                    {204, 88}, {210, 98}, {244, 98}};
    enum { POINTS = sizeof at / sizeof *at };
    gfx_point_t p[POINTS];
    for (int i = 0; i < POINTS; i++)
        p[i] = (gfx_point_t){FX(at[i][0]), FX(at[i][1])};
    gfx_polyline(s, p, POINTS, FX(5), ink(base));
    if (beat >= 0)
        gfx_polyline(s, p + beat % (POINTS - 1), 2, FX(5), ink(LIT));
}

static void scene_ping(gfx_surface_t *s, int beat, unsigned base)
{
    int on = beat < 0 ? -1 : beat % 5;
    circle(s, 206, 100, 7, on == 0 ? LIT : base);
    ring(s, 206, 100, 17, 5, on == 1 ? LIT : base);
    ring(s, 206, 100, 30, 5, on == 2 ? LIT : base);
    ring(s, 206, 100, 43, 5, on == 3 ? LIT : FEEBLE);
}

/* A lens over a list of names. */
static void scene_names(gfx_surface_t *s, int beat, unsigned base)
{
    static const uint8_t wide[] = {74, 52, 66, 80};
    int row = beat < 0 ? 1 : (int[]){0, 1, 2, 1}[beat / 3 % 4], y = 74 + 18 * row;
    for (int i = 0; i < 4; i++)
        box(s, 152, 70 + 18 * i, wide[i], 8, 2.5, FEEBLE);
    line(s, 214, y + 16, 228, y + 30, 8, base);
    circle(s, 200, y, 20, BG);
    box(s, 187, y - 5, 26, 10, 2.5, beat < 0 ? base : LIT);
    ring(s, 200, y, 20, 5, base);
}

static void scene_power(gfx_surface_t *s, int beat, unsigned base)
{
    enum { TURN = 65536, GAP_SIDE = 7600 };
    int32_t sweep = TURN - 2 * GAP_SIDE;
    gfx_arc(s, FX(198), FX(100), FX(30), FX(8), GAP_SIDE, sweep, ink(base));
    if (beat >= 0)
        gfx_arc(s, FX(198), FX(100), FX(30), FX(8), GAP_SIDE, sweep * (beat % 8 + 1) / 8, ink(LIT));
    line(s, 198, 66, 198, 94, 8, beat >= 0 ? LIT : base);
}

static void subject(gfx_surface_t *s, tool_t tool, int beat, unsigned base)
{
    static void (*const scenes[TOOLS])(gfx_surface_t *, int, unsigned) = {
        scene_wifi, scene_channels, scene_pulse, scene_ping, scene_names, scene_power};
    scenes[tool](s, beat, base);
}

/* What went wrong and what to do about it. */
static void failure(const toolkit_t *a, const char **title, const char **hint)
{
    *title = reason(a->status);
    *hint = NULL;
    if (a->status == OS_OFFLINE)
        *hint = T(OFFLINE_HINT);
    else if (a->status == OS_IN_USE)
        *hint = T(BUSY_HINT);
    else if (a->tool == DNS && a->status == OS_FAILED_REQUEST) {
        *title = T(DNS_ERROR);
        *hint = T(DNS_HINT);
    } else if (a->tool == DNS && a->status == OS_DENIED) {
        *title = T(DNS_DENIED);
        *hint = T(DNS_DENIED_HINT);
    }
}

static void no_answer(const toolkit_t *a, gfx_surface_t *s, bool waiting, int64_t now)
{
    enum { ROOM = 132 };
    const char *title = T(LOADING), *hint = NULL;
    subject(s, a->tool, waiting ? (int)((now - a->asked) / 150000) : -1,
            a->status == OS_OFFLINE ? OUT : DIM);
    if (waiting && now - a->asked < UNSAID)
        return;
    if (!waiting)
        failure(a, &title, &hint);
    L(12, 50, title, Medium, WHITE);
    if (hint)
        wrapped(s, 12, 71, hint, Small, MUTED, ROOM, 2, 17);
    fit(12, 126, waiting ? T(CANCEL) : a->tool >= PING ? T(EDIT) : T(AGAIN), CaptionB, WHITE, ROOM);
}

void toolkit_view(const toolkit_t *a, gfx_surface_t *s, int64_t now)
{
    clear(s, BG);
    if (a->screen == MENU) {
        menu(a, s);
        return;
    }
    if (a->screen == REPORT && a->tool == CONNECTION && !a->status) {
        details(&a->wifi, s);
        return;
    }
    header(s, a->tool);
    if (a->screen != REPORT) {
        input(a, s);
        return;
    }
    bool waiting = a->status == OS_PENDING;
    if (a->tool == MONITOR && a->monitor.count &&
        (waiting || !a->status || a->status == OS_OFFLINE)) {
        monitor(a, s);
    } else if (a->tool == PING && a->ping.count && (waiting || !a->status)) {
        ping(a, s);
    } else if (a->status || (a->tool == PING && !a->ping.count)) {
        waiting |= !a->status;
        no_answer(a, s, waiting, now);
    } else if (a->tool == BANDS) {
        channels(a, s);
    } else {
        C(120, 57, a->tool == DNS ? a->host : a->mac, Small, MUTED);
        C(120, 86, a->tool == DNS ? a->reply : T(SENT), a->tool == DNS ? Title : SmallB, ORANGE);
        C(120, 127, T(EDIT), CaptionB, MUTED);
    }
}
