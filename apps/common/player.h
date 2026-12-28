/* The card and Subsonic players share the same album, dial and playback views. */
#pragma once
#include "art.h"
#include "backdrop.h"
#include "scene.h"

enum { LIBRARY, SONGS, PLAYER, SOURCES, INFO, LYRICS };
typedef struct {
    uint16_t cover[96 * 96];
    union {
        uint16_t thumb[76 * 76];
        char buffer[76 * 76 * 2];
    };
    os_track_t tracks[OS_TRACKS_MAX];
    uint32_t length[OS_TRACKS_MAX];
    char names[OS_TRACKS_TEXT];
    int screen, selected, album, count, albums, used;
    bool started;
    char title[100], artist[96], detail[122];
} player_t;

/* A fallback illustration is selected per album. No audio is bundled. */
static inline void illustration(uint16_t *out, int size, int which)
{
    const uint8_t *p = art_runs + art_offsets[which % 5];
    int end = 0;
    uint16_t value = 0;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            int source = (2 * y + 1) * 48 / size * 96 + (2 * x + 1) * 48 / size;
            while (end <= source) {
                end += *p++;
                value = art_colours[*p++];
            }
            *out++ = value;
        }
}
static inline void cover_at(player_t *m, gfx_surface_t *s, int x, int y, int z, int r, int other)
{
    uint16_t *image = m->cover;
    if (z < 96) {
        image = m->thumb;
        if (other >= 0)
            illustration(image, z, (int[]){0, 2, 4, 3, 1}[other % 5]);
        else
            for (int j = 0; j < z; j++)
                for (int i = 0; i < z; i++)
                    image[j * z + i] = m->cover[(2 * j + 1) * 48 / z * 96 + (2 * i + 1) * 48 / z];
    }
    gfx_image(s, &(gfx_image_t){image, z, z, z}, x, y, FX(r));
}
static inline void ground(player_t *m, gfx_surface_t *s, unsigned bright)
{
    backdrop_t mesh = {0};
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 5; i++) {
            unsigned total[3] = {0};
            for (int y = j * 32; y < (j + 1) * 32; y++)
                for (int x = 19 * i; x < 19 * (i + 1); x++) {
                    uint16_t v = m->cover[y * 96 + x];
                    total[0] += (v >> 11) * 255 / 31;
                    total[1] += ((v >> 5) & 63) * 255 / 63;
                    total[2] += (v & 31) * 255 / 31;
                }
            for (int k = 0; k < 3; k++)
                mesh.rgb[j][i][k] = total[k] * (bright + (i == 0 ? 17 : 0)) / (19 * 32 * 100);
        }
    backdrop(s, &mesh, 64, 0, 135);
}
static inline void album_title(player_t *m, const char *title, const char *artist, const char *year)
{
    copy_text(m->title, sizeof m->title, title);
    copy_text(m->artist, sizeof m->artist, artist);
    snprintf(m->detail, sizeof m->detail, "%s%s%.12s", m->artist, *year ? ", " : "", year);
    m->selected = m->used = m->count = 0;
    m->started = false;
}
static inline bool song(player_t *m, const char *title, const char *source, unsigned duration)
{
    size_t n = strlen(title) + 1, k = strlen(source) + 1;
    if (!*title || !*source || m->count == OS_TRACKS_MAX || k > OS_SOURCE_MAX + 1 ||
        m->used + n + k + strlen(m->artist) + 1 > sizeof m->names)
        return false;
    char *text = m->names + m->used;
    memcpy(text, title, n);
    memcpy(text + n, source, k);
    m->length[m->count] = duration;
    m->tracks[m->count++] = (os_track_t){text + n, text, m->artist, NULL, rgb(0xb72d43)};
    m->used += (int)(n + k + strlen(m->artist) + 1);
    return true;
}
static inline void library(player_t *m, gfx_surface_t *s)
{
    ground(m, s, 57);
    if (m->albums >= 4)
        cover_at(m, s, -26, 30, 40, 6, step(m->album, -2, m->albums));
    if (m->albums >= 5)
        cover_at(m, s, 226, 30, 40, 6, step(m->album, 2, m->albums));
    if (m->albums >= 3)
        cover_at(m, s, 19, 23, 54, 8, step(m->album, -1, m->albums));
    if (m->albums >= 2)
        cover_at(m, s, 167, 23, 54, 8, step(m->album, 1, m->albums));
    cover_at(m, s, 82, 12, 76, 11, -1);
    C(120, 108, m->title, Medium, WHITE);
    C(120, 125, m->artist, Small, 0xffdcdc);
}
/* The library before it has an album: a sleeve in the place of the first cover, its record halfway
 * out, or `card` in its place. */
static inline void bare_library(gfx_surface_t *s, const backdrop_t *mesh, unsigned accent,
                                unsigned soft, bool card, const char *title, const char *hint)
{
    enum { Vinyl = 0x17121a, Groove = 0x3a3140 };
    backdrop(s, mesh, 64, 0, 135);
    faint(s, 19, 23, 54, 54, 8, WHITE, 20);
    faint(s, 167, 23, 54, 54, 8, WHITE, 20);
    faint(s, -26, 30, 40, 40, 6, WHITE, 12);
    faint(s, 226, 30, 40, 40, 6, WHITE, 12);
    if (card) {
        faint(s, 82, 12, 76, 76, 11, WHITE, 36);
        sd_card(s, 101, 24, 52, WHITE, accent);
    } else {
        circle(s, 160, 50, 35, Vinyl);
        for (int r = 18; r <= 30; r += 4)
            ring(s, 160, 50, r, 1, Groove);
        circle(s, 160, 50, 12, soft);
        circle(s, 160, 50, 2, Vinyl);
        box(s, 82, 12, 76, 76, 11, accent);
        /* Two notes joined by their beam. */
        line(s, 112, 38, 112, 62, 3.5, WHITE);
        line(s, 132, 33, 132, 57, 3.5, WHITE);
        line(s, 112, 38, 132, 33, 7, WHITE);
        circle(s, 107.5, 62, 6, WHITE);
        circle(s, 127.5, 57, 6, WHITE);
    }
    C(120, 108, title, Medium, WHITE);
    C(120, 125, hint, Small, soft);
}
static inline void duration_text(char *out, unsigned seconds, bool negative)
{
    snprintf(out, 16, "%s%u:%02u", negative ? "-" : "", seconds / 60, seconds % 60);
}
static inline void album_view(player_t *m, gfx_surface_t *s)
{
    ground(m, s, 51);
    cover_at(m, s, 12, 9, 32, 6, -1);
    L(54, 23, m->title, Medium, WHITE);
    L(54, 38, m->detail, Caption, 0xffdcdc);
    int start = first_row(m->selected, m->count, 3);
    for (int i = 0; i < 3 && start + i < m->count; i++) {
        int y = 48 + i * 29, n = start + i;
        bool active = n == m->selected;
        unsigned col = active ? 0x821b38 : WHITE;
        if (active)
            box(s, 4, y, 232, 27, 9, WHITE);
        else
            gfx_round(s, &(gfx_round_t){FX(8), FX(y), FX(224), FX(27), FX(9)},
                      (gfx_ink_t){rgb(WHITE), 30});
        char value[16];
        snprintf(value, sizeof value, "%d", n + 1);
        L(n >= 9 ? 14 : 19, y + 19, value, SmallB, active ? col : 0xffdcdc);
        int right = 0;
        if (m->length[n]) {
            duration_text(value, m->length[n], false);
            right = R(222, y + 19, value, Small, active ? col : 0xffdcdc);
        }
        fit(38, y + 19, m->tracks[n].title, active ? RowB : Row, col, 178 - right);
    }
}
static inline void player_icon(gfx_surface_t *s, const uint8_t *data, int x, int size)
{
    gfx_icon(s, &(gfx_icon_t){data}, FX(x), FX(88), FX(size), ink(WHITE));
}
static inline bool play_song(player_t *m)
{
    if (!m->count || !os_play_compact(m->tracks, m->count, m->selected))
        return false;
    m->screen = PLAYER;
    m->started = true;
    return true;
}
static inline bool player_key(player_t *m, int c, const os_key_t *k)
{
    os_playing_t state;
    bool own = m->started && os_playing(&state) && state.state != OS_SILENT;
    if (c == OS_KEY_ESC)
        m->screen = SONGS;
    else if (c == 'x') {
        os_stop();
        m->started = false;
        m->screen = SONGS;
    } else if (c == OS_KEY_ENTER || c == ' ') {
        if (!own || state.state == OS_BROKEN)
            return play_song(m);
        os_pause(state.state != OS_PAUSED);
    } else if (arrow(c) && own) {
        if ((k->held & OS_SHIFT) && !state.live)
            os_play_seek(arrow(c) > 0         ? state.seconds + 10
                         : state.seconds > 10 ? state.seconds - 10
                                              : 0);
        else
            os_step(arrow(c));
    }
    return true;
}
static inline int64_t playing(player_t *m, gfx_surface_t *s, int64_t now)
{
    os_playing_t st = {0};
    if (m->started && os_playing(&st) && st.track < m->count)
        m->selected = st.track;
    ground(m, s, 65);
    cover_at(m, s, 12, 10, 96, 13, -1);
    const char *name = m->tracks[m->selected].title;
    if (width(name, Title) > 107) {
        size_t n = line_bytes(name, Medium, 107);
        gfx_text(s, 121, 26, name, n, &(gfx_style_t){os_font(Medium), GFX_LEFT, 0, ink(WHITE)});
        L(121, 45, line_next(name, n), Medium, WHITE);
    } else
        L(121, 35, name, Title, WHITE);
    L(121, width(name, Title) > 107 ? 62 : 53, m->artist, Small, 0xffdcdc);
    player_icon(s, art_previous, 130, 18);
    player_icon(s, st.state == OS_PLAYING ? art_pause : art_play, 163, 25);
    player_icon(s, art_next, 196, 18);
    unsigned total = m->length[m->selected] ? m->length[m->selected] : st.length;
    unsigned elapsed = st.seconds;
    if (total && elapsed > total)
        elapsed = total;
    gfx_round(s, &(gfx_round_t){FX(12), FX(113), FX(216), FX(4), FX(1.5)},
              (gfx_ink_t){rgb(WHITE), 80});
    if (total && elapsed) {
        int w = (int)((uint64_t)elapsed * 216 / total);
        box(s, 12, 113, w < 4 ? 4 : w, 4, 1.5, WHITE);
    }
    char text[16];
    duration_text(text, elapsed, false);
    L(12, 130, text, CaptionB, 0xffdcdc);
    if (st.state == OS_BROKEN || st.state == OS_WAITING || st.state == OS_STARTING) {
        R(228, 130, st.state == OS_BROKEN ? T(PLAY_FAIL) : T(LOADING), CaptionB, WHITE);
    } else if (total) {
        duration_text(text, total - elapsed, true);
        R(228, 130, text, CaptionB, 0xffdcdc);
    }
    return now + 250000;
}
