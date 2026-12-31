/* Temporary UI harness. Receive display descriptors, never code, credentials or paths.
 * No filesystem, flash, radio, or installed app APIs are linked into this probe. */
#include "draw.h"
#include "gfx/color.h"
#include "keys.h"
#include "panel.h"
#include "quick.h"
#include "ui/boot.h"
#include "ui/track.h"
#include "usb.h"

static _Alignas(16) uint16_t rgb[GFX_W * GFX_H];
static uint8_t white[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];
static char strings[12][256];
#include "menu.h"

static unsigned ticks(void)
{
    unsigned v;
    __asm__ volatile("rsr.ccount %0" : "=a"(v));
    return v;
}

static int receive_byte(void)
{
    volatile uint32_t *status = (volatile uint32_t *)0x60038004;
    const unsigned start = ticks();
    while (!(*status & 4)) {
        s3_ram_progress();
        if (ticks() - start > 1000000 * s3_ticks_us)
            return -1;
    }
    return *(volatile uint32_t *)0x60038000 & 255;
}

static bool input(void)
{
    keymap_t map = {0};
    uint64_t cycles = 0;
    unsigned stamp = ticks();
    bool lit = false;
    for (;;) {
        int cmd = receive_byte();
        if (cmd < 0)
            continue;
        if (cmd == 'Q')
            return true;
        if (cmd == 'B') {
            int state = receive_byte(), code = receive_byte(), facts = receive_byte();
            char answer[] = "A\n";
            answer[0] += (char)quick_step(state, code, facts);
            usb_send(answer);
            continue;
        }
        if (cmd == 'K') {
            unsigned now = ticks();
            cycles += now - stamp;
            stamp = now;
            os_key_t k = {0};
            const char *answer = ".\n";
            for (int i = 0; i < S3_KEYS_MOST; ++i) {
                if (s3_key_event(&map, cycles / s3_ticks_us, &k) && k.kind == OS_PRESS) {
                    switch (k.code) {
                    case S3_KEY_ESC:
                        answer = "E\n";
                        break;
                    case S3_KEY_ENTER:
                        answer = "Y\n";
                        break;
                    case S3_KEY_UP:
                        answer = "U\n";
                        break;
                    case S3_KEY_DOWN:
                        answer = "D\n";
                        break;
                    case S3_KEY_LEFT:
                        answer = "L\n";
                        break;
                    case S3_KEY_RIGHT:
                        answer = "R\n";
                        break;
                    }
                    break;
                }
                if (!s3_keys_waiting())
                    break;
            }
            usb_send(answer);
            continue;
        }
        if (cmd != 'F')
            return false;
        int mode = receive_byte(), selected = receive_byte(), count = receive_byte();
        int wifi = receive_byte(), icon = receive_byte(), pct = receive_byte();
        if ((unsigned)mode > 3 || (unsigned)selected > 3 || (unsigned)count > 4 ||
            (unsigned)wifi > 1 || (unsigned)icon > 12 || (unsigned)pct > 100)
            return false;
        for (int i = 0; i < 12; i++) {
            int length = receive_byte();
            if (length < 0)
                return false;
            for (int j = 0; j < length; j++) {
                int b = receive_byte();
                if (b <= 0)
                    return false;
                strings[i][j] = (char)b;
            }
            strings[i][length] = 0;
        }
        gfx_surface_t s;
        gfx_surface_init(&s, white, GFX_W, GFX_H, GFX_WHITE4);
        gfx_clear(&s, 0);
        paint(&s, mode, selected, count, wifi, icon, pct);
        for (unsigned i = 0; i < GFX_W * GFX_H; i++)
            rgb[i] = gfx_white565(0, (white[i / 2] >> ((i & 1) * 4)) & 15);
        s3_ram_progress();
        if (!s3_panel_draw(rgb))
            return false;
        if (!lit) {
            s3_panel_light(55);
            lit = true;
        }
        /* Verify contrasting pixels on the physical LCD, including in the lower half. */
        for (int j = 0; j < 4; ++j) {
            unsigned start = GFX_W * GFX_H * j / 4;
            int stop = GFX_W * GFX_H * (j + 1) / 4;
            for (int level = 0; level < 2; level++) {
                int x = start;
                while (x < stop && rgb[x] != (level ? 65535 : 0))
                    x++;
                if (x == stop)
                    continue;
                uint32_t raw;
                if (!s3_panel_read(x % GFX_W, x / GFX_W, &raw) || raw != (level ? 0xfcfcfc : 0))
                    return false;
            }
        }
        usb_send("@ok\n");
    }
}

void probe(unsigned entry)
{
    (void)entry;
    if (s3_clock_start() != 40) {
        usb_send("!clock\n");
        return;
    }
    if (!s3_panel_init() || s3_panel_probe() != 0x8181b3 || s3_panel_madctl() != 0x6c) {
        usb_send("!panel\n");
        return;
    }
    if (!s3_keys_init()) {
        usb_send("!navigation\n");
        return;
    }
    usb_send("@catalog-ready\n");
    usb_send(input() ? "@done\n" : "!frame\n");
}
