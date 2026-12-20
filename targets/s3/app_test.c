/* Host exercise for the statically linked QR application. */
#include <assert.h>
#include <string.h>
#include "app.h"
#include "keys.h"
#include "qr.h"
#include "sumios/system.h"

static _Alignas(16) uint16_t frame[GFX_W * GFX_H];
static gfx_surface_t screen;

static bool press(int key)
{
    bool handled = s3_app_key(key, 0);
    s3_app_draw(&screen, 0, NULL);
    return handled;
}

/* Independently read the first two column pairs of this version 1 symbol.
 * SUMIOS selects mask 0. The first 46 bits hold the mode, length and
 * three pairs of alphanumeric characters in base 45. */
static void check_payload(void)
{
    uint64_t bits = 0;
    for (int i = 0; i < 46; ++i) {
        int x = (i < 24 ? 20 : 18) - i % 2;
        int y = i < 24 ? 20 - i / 2 : 9 + (i - 24) / 2;
        bool dark = frame[(17 + y * 5) * GFX_W + 69 + x * 5] == 0;
        bits = (bits << 1) | (dark ^ ((x + y) % 2 == 0));
    }
    assert((bits >> 42) == 2 && ((bits >> 33) & 511) == 6);
    const char *expected = "SUMIOS";
    for (int shift = 22; shift >= 0; shift -= 11) {
        int pair = (bits >> shift) & 2047;
        assert(pair / 45 == expected[0] - 'A' + 10);
        assert(pair % 45 == expected[1] - 'A' + 10);
        expected += 2;
    }
}

static void check_full_screen(void)
{
    check_payload();
    qr_t qr;
    assert(qr_encode(&qr, "SUMIOS", 6, 1, QR_M, -1));
    int scale = GFX_H / (qr.size + 2);
    int left = (GFX_W - qr.size * scale) / 2;
    int top = (GFX_H - qr.size * scale) / 2;
    for (int y = 0; y < GFX_H; ++y)
        for (int x = 0; x < GFX_W; ++x) {
            bool dark = x >= left && y >= top && x < left + qr.size * scale &&
                        y < top + qr.size * scale &&
                        qr_dark(&qr, (x - left) / scale, (y - top) / scale);
            assert(frame[y * GFX_W + x] == (dark ? 0 : 0xffff));
        }
}

int main(void)
{
    gfx_surface_init(&screen, frame, GFX_W, GFX_H, GFX_RGB565);
    assert(s3_app_open(S3_APP_QR, 0) && s3_app_typing());
    s3_app_draw(&screen, 0, NULL);
    for (const char *p = "SUMIX"; *p; ++p)
        assert(press(*p));
    assert(press(S3_KEY_BACKSPACE));
    s3_app_close();
    assert(!s3_app_typing());
    assert(s3_app_open(S3_APP_QR, 0) && s3_app_typing());
    assert(press('O') && press('S'));
    assert(press(S3_KEY_ENTER) && !s3_app_typing());
    assert(press(' '));
    check_full_screen();
    assert(press(S3_KEY_ESC) && press(S3_KEY_ESC) && !press(S3_KEY_ESC));
    s3_app_close();
    assert(s3_app_open(S3_APP_QR, 0) && !s3_app_typing());
    assert(press(S3_KEY_ENTER) && press(' '));
    check_full_screen();
    assert(press(S3_KEY_ESC) && press(S3_KEY_ESC));
    assert(press(S3_KEY_BACKSPACE) && press(S3_KEY_RIGHT) && press(S3_KEY_ENTER));
    assert(s3_app_typing() && !os_load("ca", NULL, 0));
    s3_qr_reset();
    assert(!s3_app_typing() && !os_load("place", NULL, 0));
    assert(s3_app_open(S3_APP_QR, 0) && !press(S3_KEY_ESC));
    s3_app_close();
    return 0;
}
