/* Drawing for app.c. All positions are in the panel's native 240 x 135 pixels. */
#pragma once
#include "app.h"

enum {
    INK = 0x060d21,
    DEEP = 0x111f39,
    DIM = 0x92aac9,
    AQUA = 0x77eddb,
    AMBER = 0xffce81,
    ICE = 0xdcecff,
    HIDDEN = -32000
};
static const int lens[] = {150, 236, 415};
static const unsigned planet_color[] = {0xffefca, 0xffffda, 0xffcf97, 0xff805a,
                                        0xffdf9a, 0xd6c6bf, 0x68e4ed, 0x76a6ff};

static void glow(gfx_surface_t *s, float x, float y, float r, unsigned c, int alpha)
{
    gfx_circle(s, FX(x), FX(y), FX(r), (gfx_ink_t){rgb(c), (uint8_t)alpha});
}

static void sparkle(gfx_surface_t *s, int x, int y, int r, unsigned c)
{
    glow(s, x + .5f, y + .5f, r + 2, c, 25);
    for (int k = 1; k <= r; k++) {
        gfx_ink_t pen = {rgb(c), (uint8_t)(210 - k * 160 / r)};
        gfx_rect(s, x - k, y, 1, 1, pen);
        gfx_rect(s, x + k, y, 1, 1, pen);
        gfx_rect(s, x, y - k, 1, 1, pen);
        gfx_rect(s, x, y + k, 1, 1, pen);
    }
    fill(s, x, y, 1, 1, WHITE);
}

static frame_t camera(const night_t *a)
{
    /* Transform the camera to J2000 once, leaving three dot products per star. */
    frame_t h = a->sky.horizon, v = a->view;
    return (frame_t){expand(h, v.x), expand(h, v.y), expand(h, v.z)};
}

static void backdrop(gfx_surface_t *s, const night_t *a, frame_t cam)
{
    /* The horizon and the galactic equator are straight lines under central
     * projection. Walk the two signed distances in fixed point across a row. */
    int f = lens[a->prefs.zoom];
    ray_t zenith = scale(project(a->view, (ray_t){0, 0, 1}), 16384);
    ray_t pole = scale(project(cam, (ray_t){-.867666f, -.198076f, .455984f}), 16384);
    uint16_t colors[33][9];
    for (int h = 0; h < 33; h++) {
        int glow_h = (32 - h) * (32 - h);
        for (int k = 0; k < 9; k++)
            colors[h][k] = gfx_rgb(5 + glow_h * 43 / 1024 + k * 2, 11 + glow_h * 28 / 1024 + k,
                                   30 + glow_h * 56 / 1024 + k * 3);
    }
    for (int y = 0; y < GFX_H; y++) {
        uint16_t *p = (uint16_t *)((uint8_t *)s->pixels + y * s->stride);
        int h = (int)(zenith.y * f + zenith.z * (67 - y) - zenith.x * 120);
        int lat = (int)(pole.y * f + pole.z * (67 - y) - pole.x * 120);
        int scale_h = 32 * 8192 / f, scale_g = 8 * 8192 / f;
        for (int x = 0; x < GFX_W; x++, h += (int)zenith.x, lat += (int)pole.x) {
            if (h < 0) {
                p[x] = h > -16384 ? rgb(0x926a92) : rgb(0x080c1a);
                continue;
            }
            int level = ((h >> 8) * scale_h) >> 17;
            int k = 8 - (((abs(lat) >> 8) * scale_g) >> 16);
            p[x] = colors[level > 32 ? 32 : level][k < 0 ? 0 : k];
        }
    }
    gfx_surface_dirty(s, 0, GFX_W);
}

static bool screen_point(ray_t p, int f, float *x, float *y)
{
    if (p.y <= .2f)
        return false;
    float zoom = f / p.y;
    *x = 120 + p.x * zoom;
    *y = 67 - p.z * zoom;
    return *x >= -12 && *x < 252 && *y >= -12 && *y < 147;
}

static void constellations(gfx_surface_t *s, night_t *a, frame_t cam)
{
    int f = lens[a->prefs.zoom];
    for (int i = 0; i < VERTICES; i++) {
        ray_t v = direction(a->xyz[i]);
        float forward = dot(v, cam.y);
        int16_t *p = a->vertices[i];
        p[0] = HIDDEN;
        if (forward < .23f * 32767 || dot(v, a->sky.horizon.z) < 0)
            continue;
        float z = f / forward;
        p[0] = (int16_t)(120 + dot(v, cam.x) * z);
        p[1] = (int16_t)(67 - dot(v, cam.z) * z);
    }
    int from = 0, to = 0;
    if (a->chosen >= FIRST_FIGURE) {
        int index = a->chosen - FIRST_FIGURE;
        from = figures[index].start;
        to = index + 1 < ITEMS(figures) ? figures[index + 1].start : ITEMS(strokes);
    }
    int prev = 0;
    for (int i = 0; i < ITEMS(strokes); i++) {
        if (a->prefs.hidden && (i < from || i >= to))
            continue;
        int j = strokes[i];
        if (j >= 0) {
            int16_t *p = a->vertices[prev], *q = a->vertices[j];
            if (p[0] != HIDDEN && q[0] != HIDDEN &&
                !((p[0] < 0 && q[0] < 0) || (p[0] >= 240 && q[0] >= 240) ||
                  (p[1] < 0 && q[1] < 0) || (p[1] >= 135 && q[1] >= 135)))
                line(s, p[0] + .5, p[1] + .5, q[0] + .5, q[1] + .5, .85,
                     i >= from && i < to ? 0x60b6ce : 0x355684);
        }
        prev = j < 0 ? -1 - j : j;
    }
}

static void starfield(gfx_surface_t *s, const night_t *a, frame_t cam)
{
    static const unsigned tint[] = {0x8dbbff, 0xaed1ff, 0xd4e7ff, 0xf5f8ff,
                                    0xffedc4, 0xffdca5, 0xffb584, 0xff936f};
    int f = lens[a->prefs.zoom];
    float cutoff = 32767 * f / sqrtf(f * f + 20736.f);
    for (int i = ITEMS(stars) - 1; i >= 0; i--) {
        ray_t v = direction(a->xyz[i]);
        float z = dot(v, cam.y);
        if (z < cutoff || dot(v, a->sky.horizon.z) < 0)
            continue;
        float x = 120 + dot(v, cam.x) * (f / z), y = 67 - dot(v, cam.z) * (f / z);
        if (x < 0 || x >= 240 || y < 0 || y >= 135)
            continue;
        bool vertex = false;
        for (int k = 0; k < ITEMS(unlit); k++)
            vertex |= i == unlit[k];
        if (vertex)
            continue;
        unsigned col = tint[stars[i] & 7];
        int b = (stars[i] >> 3 & 31) + a->prefs.zoom;
        int ix = (int)x, iy = (int)y;
        if (b < 10)
            gfx_rect(s, ix, iy, 1, 1, (gfx_ink_t){rgb(col), (uint8_t)(65 + 16 * b)});
        else {
            if (b >= 16) {
                glow(s, x, y, 3.8f, col, 34);
                glow(s, x, y, 2.4f, col, 66);
            }
            glow(s, x, y, .75f + (b - 10) * .055f, col, 255);
            if (b >= 21)
                sparkle(s, ix, iy, 3, col);
        }
    }
}

/* The bright limb faces the projection of the Sun onto the Moon's tangent
 * plane, also with the board rolled over or below the equator. */
static void moon(gfx_surface_t *s, int x, int y, int r, float phase, float angle)
{
    glow(s, x + .5f, y + .5f, r + 5, AMBER, 23);
    glow(s, x + .5f, y + .5f, r + 2, AMBER, 45);
    circle(s, x + .5, y + .5, r + .5, 0x343d58);
    float dx = cosf(angle), dy = sinf(angle), light = 2 * phase - 1;
    float side = sqrtf(bound(1 - light * light, 0, 1));
    for (int j = -r; j <= r; j++)
        for (int i = -r; i <= r; i++) {
            int z = r * r - i * i - j * j;
            if (z >= 0 && side * (i * dx + j * dy) + light * sqrtf(z) > 0)
                fill(s, x + i, y + j, 1, 1, z < r * 3 ? 0xffdda2 : 0xfff1cc);
        }
}

static void planet(gfx_surface_t *s, const night_t *a, int i, int x, int y)
{
    ray_t m = a->sky.body[MOON], sun = a->sky.sun;
    if (i == MOON) {
        ray_t lit = project(a->view, add(sun, scale(m, -dot(m, sun))));
        moon(s, x, y, 6 + a->prefs.zoom, a->sky.light, atan2f(-lit.z, lit.x));
        return;
    }
    unsigned c = planet_color[i];
    int radius = i <= JUPITER ? 3 : i >= URANUS ? 1 : 2;
    glow(s, x, y, radius + 4, c, 24);
    glow(s, x, y, radius + 2, c, 50);
    circle(s, x, y, radius, c);
    if (i == SATURN)
        line(s, x - 5, y + 2, x + 5, y - 2, 1.3, AMBER);
    else if (i == JUPITER)
        line(s, x - 2, y, x + 2, y, 1, 0xc38963);
    else if (i == VENUS)
        circle(s, x, y, 1.6, WHITE);
}

typedef struct {
    int count;
    gfx_rect_t boxes[13];
} layout_t;

static bool room(layout_t *l, int x, int y, int w)
{
    if (l->count == ITEMS(l->boxes) || x < 2 || x + w > 238 || y < 31 || y > 111)
        return false;
    for (int i = 0; i < l->count; i++) {
        gfx_rect_t b = l->boxes[i];
        if (x < b.x + b.w && x + w > b.x && y > b.y && y - 13 < b.y + b.h)
            return false;
    }
    l->boxes[l->count++] = (gfx_rect_t){x - 3, y - 13, w + 6, 16};
    return true;
}

static void name_at(gfx_surface_t *s, layout_t *l, int id, int x, int y, unsigned color)
{
    const char *name = object_name(id, os_language());
    os_font_t font = id < BODIES ? CaptionB : Caption;
    int w = width(name, font);
    bool group = id >= FIRST_FIGURE;
    int pad = id == MOON ? 12 : abs(x - 120) < 10 && abs(y - 67) < 10 ? 11 : 5;
    int left = group ? x - w / 2 : x + pad, base = group ? y + 4 : y - 3;
    if (!room(l, left, base, w)) {
        left = group ? x - w / 2 : x - w - pad;
        base = group ? y + 19 : y + 12;
        if (!room(l, left, base, w))
            return;
    }
    fit(left + 1, base + 1, name, font, INK, w);
    fit(left, base, name, font, color, w);
}

static void objects(gfx_surface_t *s, const night_t *a)
{
    int f = lens[a->prefs.zoom];
    layout_t labels = {.count = 1, .boxes = {{111, 58, 18, 18}}};
    if (a->mode == TIME)
        labels.boxes[labels.count++] = (gfx_rect_t){51, 19, 138, 23};
    for (int i = 0; i < (a->prefs.hidden ? FIRST_FIGURE : OBJECTS); i++) {
        ray_t v = i < FIRST_FIGURE
                      ? object(a, i)
                      : project(a->sky.horizon, unit(direction(figures[i - FIRST_FIGURE].label)));
        float x, y;
        if (v.z < 0 || !screen_point(project(a->view, v), f, &x, &y))
            continue;
        if (i < BODIES)
            planet(s, a, i, (int)x, (int)y);
        if (!a->plain && i != a->chosen &&
            (i < BODIES || i >= FIRST_FIGURE || i < BODIES + 23 || a->prefs.zoom))
            name_at(s, &labels, i, (int)x, (int)y,
                    i < BODIES          ? planet_color[i]
                    : i >= FIRST_FIGURE ? 0x84b0e8
                                        : ICE);
    }
}

static void guide(gfx_surface_t *s, const night_t *a)
{
    ray_t v = object(a, a->chosen), p = project(a->view, v);
    int f = lens[a->prefs.zoom], angle = (int)lroundf(acosf(bound(p.y, -1, 1)) / RAD);
    float x, y;
    if (v.z >= 0 && screen_point(p, f, &x, &y) && x > 10 && x < 230 && y > 27 && y < 108) {
        if (a->chosen < FIRST_FIGURE || !a->centered)
            ring(s, x, y, 10, 1.3, AQUA);
    } else {
        /* Behind the observer the projection still gives the initial
         * great-circle bearing. At the antipode either way works. */
        float dx = p.x, dy = -p.z;
        if (dx * dx + dy * dy < 1e-8f)
            dx = 1;
        float k = 1 / sqrtf(dx * dx + dy * dy);
        dx *= k;
        dy *= k;
        float along =
            1 / (fabsf(dx) * .0096f > fabsf(dy) * .026f ? fabsf(dx) * .0096f : fabsf(dy) * .026f);
        x = 120 + dx * along;
        y = 67 + dy * along;
        tri(s, x + 7 * dx, y + 7 * dy, x - 5 * dx + 5 * dy, y - 5 * dy - 5 * dx,
            x - 5 * dx - 5 * dy, y - 5 * dy + 5 * dx, AQUA);
    }
    char info[48];
    if (v.z < 0)
        snprintf(info, sizeof info, "%s", T(BELOW));
    else if (a->chosen == MOON)
        snprintf(info, sizeof info, "%d%%   %d°", (int)lroundf(a->sky.light * 100), angle);
    else
        snprintf(info, sizeof info, "%d°", angle);
    int w = width(info, CaptionB);
    fit(8, 129, object_name(a->chosen, os_language()), SmallB, AQUA, 214 - w);
    R(232, 129, info, CaptionB, v.z < 0 ? AMBER : ICE);
}

static void map(gfx_surface_t *s, night_t *a)
{
    frame_t cam = camera(a);
    backdrop(s, a, cam);
    if (!a->prefs.hidden || a->chosen >= FIRST_FIGURE)
        constellations(s, a, cam);
    starfield(s, a, cam);
    objects(s, a);
    if (a->plain && a->mode != TIME)
        return;
    gfx_rect(s, 0, 0, 240, 18, (gfx_ink_t){rgb(INK), 220});
    gfx_rect(s, 0, 115, 240, 20, (gfx_ink_t){rgb(INK), 231});
    char buf[64];
    int az = (int)lroundf(azimuth(a->view.y)) % 360;
    static const char *const cardinal[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    snprintf(buf, sizeof buf, "%s %d°   %d°", cardinal[(az + 22) / 45 % 8], az,
             (int)lroundf(altitude(a->view.y)));
    if (a->tracker.tracking)
        circle(s, 7, 9, 3, AQUA);
    int left = a->tracker.tracking ? 15 : 7;
    int start = left + L(left, 13, buf, CaptionB, AQUA) + 9;
    if (a->day)
        snprintf(buf, sizeof buf, "%s%dd   %02d:%02d", a->day > 0 ? "+" : "", a->day,
                 a->minutes / 60, a->minutes % 60);
    else
        snprintf(buf, sizeof buf, "%02d:%02d", a->minutes / 60, a->minutes % 60);
    int end = 232 - R(232, 13, buf, CaptionB, a->offset ? AMBER : ICE);
    fit(start, 13, a->place.name, Caption, DIM, end - start - 5);
    if (a->mode == TIME) {
        box(s, 53, 21, 134, 19, 6, DEEP);
        snprintf(buf, sizeof buf, "%s%d:%02d    0 %s", a->offset < 0 ? "-" : "+",
                 abs(a->offset) / 60, abs(a->offset) % 60, T(NOW));
        C(120, 35, buf, CaptionB, AMBER);
        C(120, 129, T(CHANGE), Caption, ICE);
    } else if (a->chosen >= 0)
        guide(s, a);
    else if (a->unsaved)
        C(120, 129, T(SAVE), CaptionB, AMBER);
    else {
        snprintf(buf, sizeof buf, "C %s    F %s    Tab %s", T(CAL), T(FIND), T(MENU));
        C(120, 129, buf, CaptionB, ICE);
    }
    if (a->chosen < 0 || !a->centered) {
        for (int d = -1; d <= 1; d += 2) {
            fill(s, 120 + (d < 0 ? -7 : 4), 67, 4, 1, AQUA);
            fill(s, 120, 67 + (d < 0 ? -7 : 4), 1, 4, AQUA);
        }
    }
}

static void list(gfx_surface_t *s, const night_t *a)
{
    char buf[64];
    bool options = a->mode == MENU, places = a->mode == PLACE;
    clear(s, INK);
    if (options) {
        L(10, 20, T(MENU), Medium, AQUA);
        R(230, 19, T(BACK), Caption, DIM);
    } else {
        ring(s, 14, 13, 6, 1.8, AQUA);
        line(s, 18, 17, 23, 22, 2, AQUA);
        if (*a->query)
            field(s, 31, 20, a->query, 193, WHITE, true);
        else
            L(31, 20, places ? T(PLACE) : T(FIND), RowB, AQUA);
    }
    int total = options ? ITEMS(menu) : a->count;
    if (!total)
        C(120, 81, T(EMPTY), Small, DIM);
    int top = first_row(a->cursor, total, 5);
    for (int k = 0; k < 5 && top + k < total; k++) {
        int i = top + k, y = 42 + k * 21;
        bool current = i == a->cursor;
        if (current)
            box(s, 5, y - 15, 225, 21, 6, 0x203b5e);
        const char *title;
        buf[0] = 0;
        bool pale = false;
        if (options) {
            title = text_in(os_language(), menu[i].title);
            if (menu[i].key == ' ')
                copy_text(buf, sizeof buf, T(SPACE));
            else
                snprintf(buf, sizeof buf, "%c", menu[i].key - 32);
        } else if (places) {
            int id = a->results[i];
            title = id == WEATHER ? a->weather.name : id == CUSTOM ? T(COORDS) : os_city_name(id);
            if (id == WEATHER)
                copy_text(buf, sizeof buf, T(WEATHER));
            else if (id == CUSTOM)
                copy_text(buf, sizeof buf, "±°");
            else
                snprintf(buf, sizeof buf, "%d°   %d°", (int)lroundf(cities[id].lat * .001f),
                         (int)lroundf(cities[id].lon * .001f));
        } else {
            int id = a->results[i];
            title = object_name(id, os_language());
            ray_t v = object(a, id);
            pale = v.z < 0;
            if (id == MOON)
                snprintf(buf, sizeof buf, "%d%%    %d°", (int)lroundf(a->sky.light * 100),
                         (int)lroundf(altitude(v)));
            else
                snprintf(buf, sizeof buf, "%d°   %d°", (int)lroundf(azimuth(v)) % 360,
                         (int)lroundf(altitude(v)));
            if (id < BODIES)
                planet(s, a, id, 18, y - 5);
            else if (id < FIRST_FIGURE)
                sparkle(s, 18, y - 5, 3, ICE);
            else {
                line(s, 13, y - 3, 18, y - 9, 1.5, DIM);
                line(s, 18, y - 9, 23, y - 5, 1.5, DIM);
                circle(s, 18, y - 9, 1.8, ICE);
            }
        }
        int w = width(buf, CaptionB);
        int x = options || places ? 13 : 32;
        fit(x, y, title, current ? SmallB : Small, current ? WHITE : pale ? DIM : ICE, 213 - x - w);
        R(221, y, buf, CaptionB, pale ? 0xad88a3 : current ? AQUA : DIM);
    }
    if (total > 5) {
        int h = 500 / total;
        if (h < 6)
            h = 6;
        fill(s, 234, 28, 2, 100, DEEP);
        fill(s, 234, 28 + (100 - h) * top / (total - 5), 2, h, AQUA);
    }
}

static void align_screen(gfx_surface_t *s, const night_t *a, int64_t now)
{
    const tracker_t *t = &a->tracker;
    clear(s, INK);
    if (a->mode == ZERO) {
        float progress = t->samples ? bound((float)(now - t->still) / SETTLE_US, 0, 1) : 0;
        C(120, 21, T(BIAS), SmallB, DIM);
        ring(s, 120, 63, 26, 3, DEEP);
        if (progress > 0)
            gfx_arc(s, FX(120), FX(63), FX(26), FX(3), -16384, (int)(65536 * progress), ink(AQUA));
        C(120, 69, progress < .5f ? "2" : "1", Title, WHITE);
        C(120, 116, T(ZERO), RowB, AQUA);
        return;
    }
    if (a->anchor < 0) {
        message(s, INK, ICE, T(EMPTY), T(BACK));
        return;
    }
    int i = a->anchor;
    ray_t target = object(a, i);
    float h = altitude(target), measured = asinf(bound(t->gravity.y, -1, 1)) / RAD;
    float diff = measured - h;
    bool ok = a->answered && sky_aimable(t, target);
    C(120, 16, T(AIM), Small, DIM);
    if (i == MOON)
        moon(s, 25, 39, 10, a->sky.light, 0);
    else if (i < BODIES)
        planet(s, a, i, 25, 39);
    else
        sparkle(s, 25, 39, 6, ICE);
    fit(45, 46, object_name(i, os_language()), Title, WHITE, 116);
    char buf[32];
    snprintf(buf, sizeof buf, "%d°", (int)lroundf(measured));
    R(191, 45, buf, SmallB, AQUA);
    snprintf(buf, sizeof buf, "%d°", (int)lroundf(h));
    R(225, 45, buf, Medium, AMBER);
    for (int j = -9; j <= 9; j++) {
        int size = j % 3 ? 4 : 9;
        fill(s, 120 + j * 11, 68 - size / 2, 1, size, DIM);
    }
    fill(s, 119, 60, 3, 17, AMBER);
    float x = 120 + bound(diff * 3.3f, -99, 99);
    tri(s, x - 5, 56, x + 5, 56, x, 62, AQUA);
    C(120, 97,
      ok                           ? T(CONFIRM)
      : !a->answered || !t->steady ? T(STEADY)
      : diff < 0                   ? T(RAISE)
                                   : T(LOWER),
      RowB, ok ? AQUA : ICE);
    C(120, 124, T(OTHER), Caption, DIM);
}

static void show(night_t *a, gfx_surface_t *s, int64_t now)
{
    if (a->mode == COORDS) {
        clear(s, INK);
        L(12, 24, T(COORDS), Medium, AQUA);
        L(12, 47, T(FORMAT), Small, ICE);
        box(s, 9, 55, 222, 31, 6, DEEP);
        field(s, 15, 76, a->query, 208, WHITE, true);
        L(12, 109, a->invalid ? T(INVALID) : "52.230 21.012", Small, a->invalid ? AMBER : DIM);
    } else if (a->mode == FIND || a->mode == PLACE || a->mode == MENU)
        list(s, a);
    else if (!a->clock)
        message(s, INK, ICE, T(CLOCK), T(BACK));
    else if (a->mode == ZERO || a->mode == AIM)
        align_screen(s, a, now);
    else if (a->mode == LOST)
        message(s, INK, ICE, a->answered ? T(LOST) : T(SENSOR), T(RETRY));
    else
        map(s, a);
    if (a->prefs.red) {
        for (int y = 0; y < GFX_H; y++) {
            uint16_t *p = (uint16_t *)((uint8_t *)s->pixels + y * s->stride);
            for (int x = 0; x < GFX_W; x++) {
                int c = p[x];
                p[x] = (uint16_t)((((c >> 11) + ((c >> 5) & 63) + (c & 31)) >> 2) << 11);
            }
        }
    }
}
