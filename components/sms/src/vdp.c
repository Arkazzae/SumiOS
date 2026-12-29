/* Mode 4 scanline compositor. Bit 5 marks opaque priority background,
 * bit 6 records a sprite even when the background hides it. */
#include "internal.h"
static unsigned pixel(const uint8_t *p, unsigned b)
{
    return ((p[0] >> b) & 1) | (((p[1] >> b) & 1) << 1) | (((p[2] >> b) & 1) << 2) |
           (((p[3] >> b) & 1) << 3);
}
void sms_render(sms_t *s, sms_line_t out)
{
    unsigned h = height(s), y = s->line, back = 16 + (s->vr[7] & 15), r = s->vr[0];
    uint8_t buf[264];
    bool show = out && (!s->gg || (y >= 24 && y < 168));
    memset(buf, back, sizeof(buf));
    if ((r & 4) && (s->vr[1] & 64)) {
        if (show) {
            unsigned base = h == 192 ? (s->vr[2] & 14) << 10 : ((s->vr[2] & 12) << 10) | 0x700;
            unsigned scroll = y < 16 && (r & 64) ? 0 : s->scroll;
            for (unsigned c = 0; c < 32; c++) {
                unsigned row = y + ((r & 128) && c >= 24 ? 0 : s->vr[9]);
                row %= h == 192 ? 224 : 256;
                unsigned a = base + (row >> 3) * 64 + ((c - (scroll >> 3)) & 31) * 2;
                unsigned e = s->vram[a] | (s->vram[a + 1] << 8);
                const uint8_t *p = s->vram + (e & 511) * 32 + ((row & 7) ^ (e & 1024 ? 7 : 0)) * 4;
                for (unsigned j = 0; j < 8; j++) {
                    unsigned n = pixel(p, e & 512 ? j : 7 - j);
                    buf[c * 8 + (scroll & 7) + j] =
                        n | (e & 2048 ? 16 : 0) | ((e & 4096) && n ? 32 : 0);
                }
            }
        }
        unsigned sat = (s->vr[5] & 126) << 7, zoom = s->vr[1] & 1, tall = s->vr[1] & 2, count = 0;
        for (unsigned i = 0; i < 64; i++) {
            int top = s->vram[sat + i] + 1;
            if (top == 209 && h == 192)
                break;
            if (top > 240)
                top -= 256;
            unsigned row = (y - top) >> zoom;
            if (row >= (tall ? 16u : 8u))
                continue;
            if (++count > 8) {
                s->status |= 64;
                break;
            }
            unsigned at = sat + 128 + 2 * i;
            unsigned tile = s->vram[at + 1] | ((s->vr[6] & 4) << 6);
            if (tall)
                tile = (tile & ~1u) + (row >> 3);
            const uint8_t *p = s->vram + tile * 32 + (row & 7) * 4;
            for (unsigned j = 0; j < (8u << zoom); j++) {
                unsigned x = s->vram[at] + j - (r & 8);
                unsigned n = pixel(p, 7 - (j >> zoom));
                if (!n || x >= 256)
                    continue;
                if (buf[x] & 64)
                    s->status |= 32;
                if (!(buf[x] & 96))
                    buf[x] = 16 + n;
                buf[x] |= 64;
            }
        }
        if (r & 32)
            memset(buf, back, 8);
    }
    if (show) {
        uint16_t rgb[256];
        unsigned w = s->gg ? 160 : 256;
        for (unsigned i = 0; i < w; i++)
            rgb[i] = s->palette[buf[i + (s->gg ? 48 : 0)] & 31];
        out(s->user, s->gg ? y - 24 : y, w, s->gg ? 144 : h, rgb);
    }
}
