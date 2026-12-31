/* Records the system screens for the picture of the device: home, the launcher, the games and back.
 * The shell is the one of the firmware, driven with keys as a person would press them.
 *
 *     shell APP_AT_MS APP_FOR_MS COVERS > frames
 *
 * writes a picture of 240 x 135 in RGB565 every 40 ms to stdout, and the keys to stderr, a line
 * with the time in ms and the code each. The app opens at the time of its Enter, and its pictures
 * come from snake.c: nothing is written for the time it is open. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx/color.h"
#include "gfx/stream.h"
#include "shell/cities.h"
#include "shell/shell.h"

#define MS      1000LL
#define NOW_UTC ((int64_t)(city_days(2026, 12, 17) * 1440 + 13 * 60 + 5) * 60000 * MS)

enum { FRAME = 40 };

static const struct {
    const char *id, *name;
    const uint8_t *path;
} icons[] = {
#include "launcher_icons.inc"
};

/* A device with some of the apps of the Store. */
static const struct {
    char id[LIVE_ID];
    const char *name;
    uint8_t group;
} apps[] = {
    {"calculator", "Calculator", 0}, {"clock", "Clock", 0},     {"files", "Files", 0},
    {"fishing", "Fishing", SHELL_GAMES}, {"snake", "Snake", SHELL_GAMES},
    {"map", "Map", 0},               {"music", "Music", 0},     {"notes", "Notes", 0},
    {"radio", "Radio", 0},           {"weather", "Weather", 0}, {"nes", "NES", SHELL_EMULATORS},
};
enum { APPS = sizeof apps / sizeof *apps };

static uint8_t covers[2][SHELL_COVER_BYTES];

static void app(int i, const char *language, shell_app_t *out)
{
    (void)language;
    const uint8_t *path = NULL;
    for (size_t k = 0; k < sizeof icons / sizeof *icons; k++)
        if (!strcmp(icons[k].id, apps[i].id))
            path = icons[k].path;
    *out = (shell_app_t){apps[i].name, apps[i].name, path, apps[i].group, apps[i].id};
}

static const uint8_t *cover(int i, uint8_t *room)
{
    (void)room;
    return !strcmp(apps[i].id, "fishing") ? covers[0] : !strcmp(apps[i].id, "snake") ? covers[1] : NULL;
}

static uint32_t played(int i)
{
    return strcmp(apps[i].id, "snake") ? 0 : 45 * 60;
}

static void picture(shell_t *sh, int64_t at)
{
    static uint8_t layer[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];
    static _Alignas(16) uint16_t columns[GFX_W * GFX_ROWS];
    static uint16_t rows[GFX_W * GFX_H], room[SHELL_COVER_BYTES];
    size_t want = shell_wants(sh);
    if (want != sh->lent_size)
        shell_lend(sh, want ? room : NULL, want);
    gfx_surface_t s;
    gfx_scene_t scene;
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    shell_draw(sh, &s, &scene, at);
    for (int x = 0; x < GFX_W; x += GFX_STREAM_COLUMNS)
        gfx_stream(&scene, x, GFX_STREAM_COLUMNS, columns + x * GFX_ROWS);
    for (int i = 0; i < GFX_W * GFX_H; i++)
        rows[i] = columns[i % GFX_W * GFX_ROWS + i / GFX_W];
    fwrite(rows, sizeof rows, 1, stdout);
}

int main(int argc, char **argv)
{
    if (argc != 4)
        return 2;
    int opens = atoi(argv[1]), closes = opens + atoi(argv[2]);
    FILE *f = fopen(argv[3], "rb");
    if (!f || fread(covers, sizeof covers, 1, f) != 1)
        return 1;
    fclose(f);

    static link_t link;
    static live_play_t playing;
    static shell_config_t config = {app, APPS, true, true, true, true, "", &link, &playing, cover, played, NULL, NULL};
    link.wifi.on = true;
    link.wifi.connected = link.bluetooth.connected = -1;
    shell_settings_t settings = {"en", 7, 5, 1, 0, true, true, true, true, false, 0, false, SHELL_ICONS_DARK};
    settings.city = (uint8_t)city_of_country("PL");
    static shell_t sh;
    shell_start(&sh, &config, &settings);
    shell_status(&sh, 78, 3);
    shell_time(&sh, NOW_UTC, 0);
    os_card_t pasta = {"Pasta", "Timer", NULL, gfx_rgb(255, 138, 0), -328 * 1000 * MS, 272 * 1000 * MS, "Time is up"};
    shell_card(&sh, apps[1].id, &pasta, 0);

    /* Four tiles to the right are the games. Snake is the second. */
    const struct {
        int at;
        uint16_t code;
    } keys[] = {
        {opens - 3920, OS_KEY_ENTER}, {opens - 3120, OS_KEY_RIGHT}, {opens - 2760, OS_KEY_RIGHT},
        {opens - 2440, OS_KEY_RIGHT}, {opens - 2160, OS_KEY_RIGHT}, {opens - 1520, OS_KEY_ENTER},
        {opens - 800, OS_KEY_RIGHT},  {opens, OS_KEY_ENTER},        {closes + 640, OS_KEY_ESC},
        {closes + 1240, OS_KEY_ESC},  {closes + 2600, 0},
    };
    size_t next = 0;
    for (int t = 0;; t += FRAME) {
        if (t == closes) {
            shell_over(&sh, -1);
            shell_redraw(&sh);
        }
        while (keys[next].at <= t) {
            if (!keys[next].code)
                return 0;
            shell_key(&sh, (os_key_t){keys[next].code, 0, OS_PRESS}, t * MS);
            shell_key(&sh, (os_key_t){keys[next].code, 0, OS_RELEASE}, (t + 90) * MS);
            fprintf(stderr, "%d %u\n", keys[next].at, keys[next].code);
            next++;
        }
        int open = shell_open(&sh);
        if (open >= 0) {
            if (t != opens || strcmp(apps[open].id, "snake")) {
                fprintf(stderr, "%s opened at %d\n", apps[open].id, t);
                return 1;
            }
            shell_over(&sh, open);
        }
        if (t < opens || t >= closes)
            picture(&sh, t * MS);
    }
}
