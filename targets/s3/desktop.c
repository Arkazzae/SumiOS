#include "desktop.h"
#include "keys.h"
#include "app.h"
#include "gfx/assets.h"
#include "gfx/shape.h"

_Alignas(16) uint16_t pixels[GFX_W * GFX_H];
static gfx_surface_t screen;
#define SMALL (&gfx_font_inter_12_600)
#define BODY (&gfx_font_inter_15_600)
#define INK(c) ((gfx_ink_t){c, 255})
enum { WHITE = 0xffff, DIM = 0xbdf7, CARD = 0x2124 };

static void label(int x, int y, const char *s, const gfx_font_t *font, int align, int color)
{
    size_t n = 0;
    while (s[n])
        ++n;
    gfx_style_t style = {font, align, font == &gfx_font_clock_44 ? -23 : 0, INK(color)};
    gfx_text(&screen, x, y, s, n, &style);
}

static void tile(int x, const char *name, const gfx_icon_t *icon, bool selected)
{
    gfx_round_t box = {GFX_FX(x), GFX_FX(29), GFX_FX(72), GFX_FX(78), GFX_FX(15)};
    int fg = selected ? 0 : WHITE;
    gfx_round(&screen, &box, INK(selected ? WHITE : CARD));
    if (icon)
        gfx_icon(&screen, icon, GFX_FX(x + 36), GFX_FX(56), GFX_FX(34), INK(fg));
    else {
        static const uint8_t rows[] = {0x77, 0x55, 0x77, 0, 0x57, 0x15, 0x67};
        for (int j = 0; j < 7; ++j)
            for (int i = 0; i < 7; ++i)
                if (rows[j] & (1 << i))
                    gfx_rect(&screen, x + 22 + 4*i, 42 + 4*j, 4, 4, INK(fg));
    }
    label(x + 36, 95, name, SMALL, GFX_CENTER, fg);
}

static void pair(char *out, unsigned n)
{
    out[0] = '0' + n / 10 % 10;
    out[1] = '0' + n % 10;
}

static void row(int y, const char *name, const char *value)
{
    label(10, y, name, BODY, GFX_LEFT, DIM);
    label(230, y, value, BODY, GFX_RIGHT, WHITE);
}

void render(const desktop_t *d)
{
    gfx_surface_init(&screen, pixels, GFX_W, GFX_H, GFX_RGB565);
    if (d->view == QR) {
        s3_qr_draw(&screen);
        return;
    }
    gfx_clear(&screen, 0);
    const char *title = d->view == HOME ? "SumiOS" : d->view == SYSTEM ? "System" : "Stopwatch";
    label(10, 19, title, BODY, GFX_LEFT, WHITE);
    label(230, 18, d->view == HOME ? "RAM" : "Esc  Back", SMALL, GFX_RIGHT, DIM);
    if (d->view == HOME) {
        tile(6, "Stopwatch", &gfx_icon_timer, d->selection == STOPWATCH);
        tile(84, "QR", NULL, d->selection == QR);
        tile(162, "System", &gfx_icon_settings, d->selection == SYSTEM);
        label(10, 126, "Arrows  Select", SMALL, GFX_LEFT, DIM);
        label(230, 126, "Enter  Open", SMALL, GFX_RIGHT, WHITE);
    } else if (d->view == SYSTEM) {
        row(44, "ESP32-S3", "40 MHz");
        row(66, "Display", "240 x 135");
        row(88, "Panel readback", d->panel ? "OK" : "Unavailable");
        row(110, "Keyboard", d->keyboard ? "Ready" : "Offline");
    } else {
        char time[] = "00:00:0";
        pair(time, d->elapsed / 60000);
        pair(time + 3, d->elapsed / 1000 % 60);
        time[6] += d->elapsed / 100 % 10;
        label(120, 83, time, &gfx_font_clock_44, GFX_CENTER, d->running ? 0x67d5 : WHITE);
        label(10, 126, "R  Reset", SMALL, GFX_LEFT, DIM);
        label(230, 126, d->running ? "Enter  Pause" : "Enter  Start", SMALL, GFX_RIGHT, WHITE);
    }
}

bool dispatch(desktop_t *d, int key)
{
    if (!key)
        return false;
    if (d->view == QR && key != GO_HOME && s3_qr_key(key))
        return true;
    if (key == S3_KEY_ESC || key == GO_HOME) {
        if (d->view == QR)
            s3_qr_close();
        d->view = HOME;
    } else if (key == S3_KEY_ENTER && d->view == HOME) {
        if (d->selection == QR && !s3_qr_open())
            return false;
        d->view = d->selection;
    }
    else if (key == S3_KEY_ENTER && d->view == STOPWATCH)
        d->running = !d->running;
    else if ((key == 'r' || key == 'R') && d->view == STOPWATCH) {
        d->running = false;
        d->elapsed = 0;
    } else if (d->view == HOME && (key == S3_KEY_LEFT || key == S3_KEY_UP))
        d->selection = d->selection == STOPWATCH ? SYSTEM : d->selection - 1;
    else if (d->view == HOME && (key == S3_KEY_RIGHT || key == S3_KEY_DOWN))
        d->selection = d->selection == SYSTEM ? STOPWATCH : d->selection + 1;
    else
        return false;
    return true;
}

/* Same path as physical keys. The clock stays frozen during the test. */
bool exercise(desktop_t *d, unsigned step)
{
    switch (step) {
    case 0: return d->view == HOME && d->selection == STOPWATCH;
    case 1: return dispatch(d, S3_KEY_ENTER) && d->view == STOPWATCH;
    case 2: return dispatch(d, S3_KEY_ESC) && dispatch(d, S3_KEY_RIGHT) && d->selection == QR;
    case 3:
        if (!dispatch(d, S3_KEY_ENTER) || d->view != QR)
            return false;
        for (const char *p = "SUMIOS"; *p; ++p)
            if (!dispatch(d, *p))
                return false;
        return true;
    case 4: return dispatch(d, S3_KEY_ENTER) && dispatch(d, ' ');
    case 5:
        if (!dispatch(d, GO_HOME) || d->view != HOME)
            return false;
        s3_qr_reset();
        return dispatch(d, S3_KEY_RIGHT) && dispatch(d, S3_KEY_ENTER) && d->view == SYSTEM;
    case 6: return dispatch(d, S3_KEY_ESC) && dispatch(d, S3_KEY_RIGHT) && d->selection == STOPWATCH;
    default: return false;
    }
}

#ifdef HOST
#include <stdio.h>
int main(void)
{
    desktop_t d = {.selection = STOPWATCH, .keyboard = true, .panel = true};
    for (unsigned i = 0; i < FRAME_COUNT; ++i) {
        if (!exercise(&d, i))
            return 1;
        render(&d);
        if (fwrite(pixels, sizeof pixels, 1, stdout) != 1)
            return 1;
    }
    return !(dispatch(&d, S3_KEY_ENTER) && dispatch(&d, S3_KEY_ENTER) && d.running &&
             dispatch(&d, 'r') && !d.running);
}
#endif
