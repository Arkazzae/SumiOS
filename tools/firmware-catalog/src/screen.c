/* SumiOS firmware UI compiled for the browser. The browser only supplies
 * strings, selected row, progress and input bytes. No device I/O. */
#include "draw.h"
#include "gfx/stream.h"
#include "guest/file.h"
#include "system/catalog.h"
#include "ui/boot.h"
#include "ui/track.h"

#define API(fn) __attribute__((export_name(#fn)))
static _Alignas(16) uint8_t surface[GFX_STRIDE_WHITE4(GFX_W) * GFX_ROWS];
static _Alignas(16) uint16_t stripe[GFX_STREAM_COLUMNS * GFX_ROWS];
static uint8_t rgba[GFX_W * GFX_H * 4];
static char strings[12][256];

API(strings) char *js_strings(void)
{
    return strings[0];
}

#include "menu.h"

/* Host tests measure how much text fits on each actual screen. */
API(width) int width(int index, int font)
{
    if ((unsigned)index >= 12)
        return -1;
    return gfx_text_width(font == 1   ? UI_FONT_TITLE
                          : font == 2 ? UI_FONT_ROW_FOCUS
                          : font == 3 ? &gfx_font_inter_12_500
                          : font == 4 ? UI_FONT_VALUE_STRONG
                          : font == 5 ? UI_FONT_APP
                                      : UI_FONT_VALUE,
                          strings[index], strlen(strings[index]), 0);
}

API(wrapped) int wrapped(void)
{
    ui_wrap_t lines;
    ui_wrap(strings[1], 224, &lines);
    if (!lines.lines)
        return 0;
    int i = lines.lines - 1;
    return gfx_text_width(UI_FONT_VALUE, lines.line[i], lines.len[i], 0);
}

API(draw) uint8_t *draw(int mode, int selected, int count, int wifi, int icon, int pct)
{
    gfx_surface_t s;
    gfx_surface_init(&s, surface, GFX_W, GFX_H, GFX_WHITE4);
    gfx_clear(&s, 0);
    paint(&s, mode, selected, count, wifi, icon, pct);
    const gfx_scene_t scene = {.white = surface};
    for (int x = 0; x < GFX_W; x += GFX_STREAM_COLUMNS) {
        gfx_stream(&scene, x, GFX_STREAM_COLUMNS, stripe);
        for (int c = 0; c < GFX_STREAM_COLUMNS; c++)
            for (int y = 0; y < GFX_H; y++) {
                unsigned p = stripe[c * GFX_ROWS + y], r = p >> 11, g = (p >> 5) & 63, b = p & 31;
                uint8_t *o = &rgba[(y * GFX_W + x + c) * 4];
                o[0] = (uint8_t)(r << 3 | r >> 2);
                o[1] = (uint8_t)(g << 2 | g >> 4);
                o[2] = (uint8_t)(b << 3 | b >> 2);
                o[3] = 255;
            }
    }
    return rgba;
}

static _Alignas(16) uint8_t bytes[8 << 20];
static guest_file_t guest;
static unsigned room, pages;
API(bytes) uint8_t *buffer(void)
{
    return bytes;
}
API(room) unsigned flash_bytes(void)
{
    return room;
}
API(pages) unsigned flash_pages(void)
{
    return pages;
}
API(check_bin) int check_bin(unsigned length)
{
    room = pages = 0;
    if (length > sizeof bytes)
        return GUEST_TOO_LARGE;
    guest_file_begin(&guest, length);
    for (unsigned i = 0; i < length; i += 4096) {
        unsigned n = length - i < 4096 ? length - i : 4096;
        if (!guest_file_feed(&guest, bytes + i, n))
            break;
    }
    guest_error_t e = guest_file_end(&guest);
    if (e)
        return e;
    uint32_t end = guest_most(&guest);
    e = guest_place(&guest, end < GUEST_END ? end : GUEST_END);
    if (!e) {
        guest_record_t r = {.end = guest_end(&guest)};
        room = r.end - GUEST_AT;
        pages = guest_pages(&r);
    }
    return e;
}

API(check_app) int check_app(unsigned length)
{
    const os_package_t *p = (const os_package_t *)(const void *)bytes;
    const unsigned skip = offsetof(os_package_t, crc) + 4;
    if (length > sizeof bytes || length < CATALOG_HEADER_MIN || catalog_check(p, length, length))
        return 1;
    if (p->size != length || p->crc != catalog_crc(0, bytes + skip, length - skip))
        return 2;
    return 0;
}
API(app_id) const char *app_id(void)
{
    return ((const os_package_t *)(const void *)bytes)->id;
}
