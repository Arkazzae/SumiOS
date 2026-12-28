#include "gb_internal.h"

/* 154 lines of 456 dots, four in a machine cycle. A visible line searches OAM (mode 2, 80 dots),
 * draws (mode 3, 172 dots and more) and rests (mode 0). Its pixels are worked out as mode 3 starts,
 * from the registers as they are then. */

/* The points of a line where something changes. */
enum {
    LINE_START, /* Dot 0: mode 2, or the vertical blank. */
    VRAM_BLOCK, /* Dot 76: VRAM can no longer be read, OAM can be written for a cycle. */
    DRAW,       /* Dot 80: mode 3. */
    HBLANK,     /* Mode 0. */
    NEXT_LY,    /* Dot 452: LY shows the next line and is not compared until it starts. */
    LY_153,     /* Dot 4 of line 153: LY shows 0 from here. */
    LINE_END,   /* Dot 456. */
};

#define TILES 21 /* On a line that starts inside a tile. */

_Static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "pixels are packed for little endian");

/* A bit to the low bit of a byte, the leftmost pixel in the lowest byte. */
static const uint32_t spread[16] = {
    0x00000000, 0x01000000, 0x00010000, 0x01010000, 0x00000100, 0x01000100, 0x00010100, 0x01010100,
    0x00000001, 0x01000001, 0x00010001, 0x01010001, 0x00000101, 0x01000101, 0x00010101, 0x01010101,
};

void gb_ppu_init(gb_t *gb)
{
    gb_ppu_t *p = &gb->ppu;
    p->dma = 0xff;
    p->lcdc = 0x91;
    p->bgp = 0xfc;
    p->obp[0] = p->obp[1] = 0xff;
    p->event = VRAM_BLOCK;
    p->next = 76 / 2;
    p->hblank_dot = 252;
    p->mode = 2;
    p->coincidence = true;
    p->blocked = OAM_READ | OAM_WRITE;
}

/* The interrupt goes off when one of the conditions chosen starts to hold while none did.
 * `momentary` is mode 2 holding for an instant. */
GB_HOT static void update_stat(gb_t *gb, bool momentary)
{
    gb_ppu_t *p = &gb->ppu;
    bool line = (p->mode < 3 && p->stat & 0x08 << p->mode) || (p->coincidence && p->stat & 0x40);
    if ((line || momentary) && !p->stat_line)
        gb->requested |= INT_STAT;
    p->stat_line = line;
}

/* CGB pixels carry the palette in bits 2-4 and priority in bit 7 until the
 * sprites have been merged. The map in bank 0 still picks the tile. */
GB_HOT static void color_row(const gb_t *gb, uint32_t map, uint8_t x, uint8_t y, uint32_t *out)
{
    const uint8_t *bank = gb->link.host.color->vram;
    uint32_t flip = gb->ppu.lcdc & 0x10 ? 0 : 0x80, base = flip ? 0x800 : 0;
    unsigned row = map + y / 8 * 32;
    for (int i = 0; i < TILES; i++, out += 2) {
        unsigned index = row + ((x / 8 + i) & 31);
        unsigned attr = bank[index], tile = gb->vram[index] ^ flip;
        const uint8_t *data = (attr & 8 ? bank : gb->vram) + base + tile * 16;
        unsigned at = ((y & 7) ^ (attr & 0x40 ? 7 : 0)) * 2;
        uint32_t low = data[at], high = data[at + 1];
        uint32_t palette = ((attr & 7) * 4 + (attr & 0x80)) * 0x01010101u;
        uint32_t left = palette | spread[low >> 4] | spread[high >> 4] << 1;
        uint32_t right = palette | spread[low & 15] | spread[high & 15] << 1;
        out[0] = attr & 0x20 ? __builtin_bswap32(right) : left;
        out[1] = attr & 0x20 ? __builtin_bswap32(left) : right;
    }
}

/* Colours of a map, from the one with column x of row y on. */
GB_HOT static void map_row(const gb_t *gb, uint32_t map, uint8_t x, uint8_t y, uint32_t *out,
                           int tiles)
{
    if (gb->link.host.color) {
        color_row(gb, map, x, y, out);
        return;
    }
    const uint8_t *vram = gb->vram;
    const uint8_t *row = vram + map + y / 8 * 32;
    uint32_t line = (y & 7u) * 2;
    /* Tiles from 8000 counting up, or from 9000 counting both ways. */
    uint32_t flip = gb->ppu.lcdc & 0x10 ? 0 : 0x80, base = gb->ppu.lcdc & 0x10 ? 0 : 0x800;
    for (uint32_t column = x / 8; tiles--; column++, out += 2) {
        const uint8_t *tile = vram + base + (row[column & 31] ^ flip) * 16 + line;
        uint32_t low = tile[0], high = tile[1];
        out[0] = spread[low >> 4] | spread[high >> 4] << 1;
        out[1] = spread[low & 15] | spread[high & 15] << 1;
    }
}

/* Four pixels at once through a palette. A shade's bits are sums, without carry, of the colour's
 * bits and their product. */
GB_HOT static void apply_palette(const uint32_t *colors, uint32_t *shades, uint8_t palette)
{
    uint32_t p0 = palette & 3, p1 = palette >> 2 & 3, p2 = palette >> 4 & 3, p3 = palette >> 6;
    uint32_t none = p0 * 0x01010101, low = p0 ^ p1, high = p0 ^ p2, both = p0 ^ p1 ^ p2 ^ p3;
    for (int i = 0; i < TILES * 2; i++) {
        uint32_t a = colors[i] & 0x01010101, b = colors[i] >> 1 & 0x01010101;
        shades[i] = none ^ a * low ^ b * high ^ (a & b) * both;
    }
}

typedef struct {
    uint8_t x, index;
} found_t;

/* The first ten sprites on the line by OAM order, sorted by x and then by that order. */
GB_HOT static int find_sprites(const gb_t *gb, int height, found_t *found)
{
    int count = 0;
    for (int i = 0; i < 40 && count < 10; i++) {
        const uint8_t *sprite = gb->oam + i * 4;
        if ((unsigned)(gb->ppu.line + 16 - sprite[0]) >= (unsigned)height)
            continue;
        int at = count++;
        for (; at && found[at - 1].x > sprite[1]; at--)
            found[at] = found[at - 1];
        found[at] = (found_t){sprite[1], (uint8_t)i};
    }
    return count;
}

/* The dots that sprites hold the drawing up: 6 each, and the first one over a background tile also
 * until that tile's fetch is done. Mode 0 shows in STAT 3 dots sooner than that adds up to. */
GB_HOT static int sprite_dots(const found_t *found, int count, int fine)
{
    int last = -1, held = 0;
    for (int i = 0; i < count && found[i].x < 168; i++) {
        int pixel = found[i].x + fine;
        held += 6;
        if (pixel / 8 != last) {
            last = pixel / 8;
            if (pixel % 8 < 5)
                held += 5 - pixel % 8;
        }
    }
    return held > 3 ? held - 3 : 0;
}

/* From the last in priority to the first, so that the first with a colour in a pixel has it. If it
 * goes behind the background's colours 1-3, the background shows and not the sprites under it. */
GB_HOT static void draw_sprites(const gb_t *gb, const found_t *found, int count, int height,
                                const uint8_t *colors, uint8_t *shades)
{
    const gb_ppu_t *p = &gb->ppu;
    while (count--) {
        const uint8_t *sprite = gb->oam + found[count].index * 4;
        uint8_t attr = sprite[3], tile = sprite[2];
        int row = p->line + 16 - sprite[0], left = sprite[1] - 8;
        if (attr & 0x40)
            row = height - 1 - row;
        if (height == 16)
            tile &= 0xfe;
        const gb_color_t *cgb = gb->link.host.color;
        const uint8_t *bank = cgb && (attr & 8) ? cgb->vram : gb->vram;
        const uint8_t *data = bank + tile * 16 + row * 2;
        uint32_t low = data[0], high = data[1];
        uint8_t palette = p->obp[attr >> 4 & 1];
        for (int i = 0; i < 8; i++) {
            int x = left + i, bit = attr & 0x20 ? i : 7 - i;
            uint32_t color = (high >> bit & 1) << 1 | (low >> bit & 1);
            if (!color || x < 0 || x >= GB_WIDTH)
                continue;
            if (cgb) {
                bool behind = (p->lcdc & 1) && ((attr | colors[x]) & 0x80) && (colors[x] & 3);
                shades[x] = behind ? colors[x] & 31 : 32 + (attr & 7) * 4 + color;
            } else if (attr & 0x80 && colors[x])
                shades[x] = p->bgp >> colors[x] * 2 & 3;
            else
                shades[x] = palette >> color * 2 & 3;
        }
    }
}

/* Gives the line to the caller and sets the dot where drawing it ends. */
GB_HOT static void draw_line(gb_t *gb)
{
    gb_ppu_t *p = &gb->ppu;
    int fine = p->scx & 7, end = 252 + fine;
    int height = p->lcdc & 0x04 ? 16 : 8, count = 0;
    bool cgb = gb->link.host.color != NULL;
    bool background = cgb || (p->lcdc & 0x01);
    bool window = background && p->lcdc & 0x20 && p->window_hit && p->wx <= 166;
    uint8_t window_line = p->window_line;
    found_t found[10];
    if (window) {
        p->window_line++;
        end += 6;
    }
    if (p->lcdc & 0x02) {
        count = find_sprites(gb, height, found);
        end += sprite_dots(found, count, fine);
    }
    p->hblank_dot = (uint16_t)end;
    if (!gb->link.host.line)
        return;

    /* Both hold whole tiles. The line starts `fine` pixels in. */
    uint32_t colors[TILES * 2], shades[TILES * 2];
    uint8_t *line_colors = (uint8_t *)colors + fine, *line = (uint8_t *)shades + fine;
    /* The first picture after the screen is switched on is not shown. */
    if (p->blank_frame || !background)
        memset(shades, cgb ? 64 : 0, sizeof shades);
    if (!p->blank_frame) {
        if (background) {
            int left = window ? p->wx - 7 : GB_WIDTH, skip = 0;
            if (left < 0) {
                skip = -left;
                left = 0;
            }
            if (left)
                map_row(gb, p->lcdc & 0x08 ? 0x1c00 : 0x1800, p->scx, (uint8_t)(p->line + p->scy),
                        colors, TILES);
            else
                memset(colors, 0, sizeof colors);
            if (window) {
                map_row(gb, p->lcdc & 0x40 ? 0x1c00 : 0x1800, 0, window_line, shades, TILES);
                memcpy(line_colors + left, (uint8_t *)shades + skip, (size_t)(GB_WIDTH - left));
            }
            if (cgb) {
                for (int i = 0; i < TILES * 2; i++)
                    shades[i] = colors[i] & 0x1f1f1f1f;
                /* Timing above used X order. CGB priority normally uses OAM order. */
                if (!gb->opri) {
                    for (int i = 1; i < count; i++) {
                        found_t item = found[i];
                        int j = i;
                        while (j && found[j - 1].index > item.index) {
                            found[j] = found[j - 1];
                            --j;
                        }
                        found[j] = item;
                    }
                }
            } else
                apply_palette(colors, shades, p->bgp);
        } else {
            memset(colors, 0, sizeof colors);
        }
        draw_sprites(gb, found, count, height, line_colors, line);
    }
    gb->link.host.line(gb->link.host.user, p->line, line);
}

GB_HOT void gb_ppu_events(gb_t *gb)
{
    gb_ppu_t *p = &gb->ppu;
    while (p->next <= gb->now) {
        bool momentary = false;
        int dot;
        switch (p->event) {
        case LINE_START:
            p->coincidence = p->line == p->lyc;
            if (p->line < GB_HEIGHT) {
                p->mode = 2;
                p->blocked = OAM_READ | OAM_WRITE;
                p->window_hit |= p->line == p->wy;
                p->event = VRAM_BLOCK;
                dot = 76;
                break;
            }
            p->mode = 1;
            if (p->line == GB_HEIGHT) {
                gb->frame_done = true;
                gb->stop = 1;
                p->blank_frame = false;
                gb->requested |= INT_VBLANK;
                /* The interrupt of mode 2 goes off here too. */
                momentary = p->stat & 0x20;
            }
            p->event = p->line == 153 ? LY_153 : NEXT_LY;
            dot = p->line == 153 ? 4 : 452;
            break;
        case VRAM_BLOCK:
            p->blocked = OAM_READ | VRAM_READ;
            p->event = DRAW;
            dot = 80;
            break;
        case DRAW:
            p->mode = 3;
            p->blocked = OAM_READ | OAM_WRITE | VRAM_READ | VRAM_WRITE;
            draw_line(gb);
            p->event = HBLANK;
            dot = p->hblank_dot;
            break;
        case HBLANK:
            p->mode = 0;
            p->blocked = 0;
            if (!(gb->hdma & 0x80))
                gb_hblank_dma(gb);
            p->event = NEXT_LY;
            dot = 452;
            break;
        case LY_153:
            p->ly = 0;
            p->coincidence = !p->lyc;
            p->event = NEXT_LY;
            dot = 452;
            break;
        case NEXT_LY:
            if (p->line != 153) {
                p->ly = p->line + 1;
                p->coincidence = false;
            }
            if (p->line < 143 || p->line == 153)
                p->blocked = OAM_READ;
            p->event = LINE_END;
            dot = 456;
            break;
        default:
            p->line_at += 456 / 2;
            if (++p->line == 154) {
                p->line = 0;
                p->window_hit = false;
                p->window_line = 0;
            }
            p->event = LINE_START;
            dot = 0;
            break;
        }
        p->next = p->line_at + (uint32_t)(dot + 1) / 2;
        update_stat(gb, momentary);
    }
}

uint8_t gb_ppu_read(const gb_t *gb, uint16_t addr)
{
    const gb_ppu_t *p = &gb->ppu;
    switch (addr & 0xff) {
    case 0x40:
        return p->lcdc;
    case 0x41:
        return (uint8_t)(0x80 | p->stat | p->coincidence << 2 | (p->lcdc & 0x80 ? p->mode : 0));
    case 0x42:
        return p->scy;
    case 0x43:
        return p->scx;
    case 0x44:
        return p->ly;
    case 0x45:
        return p->lyc;
    case 0x46:
        return p->dma;
    case 0x47:
        return p->bgp;
    case 0x48:
    case 0x49:
        return p->obp[addr & 1];
    case 0x4a:
        return p->wy;
    default:
        return p->wx;
    }
}

/* It stops at line 0 in mode 0. LY=LYC stays as it was, and the picture is blank. */
static void screen_off(gb_t *gb)
{
    gb_ppu_t *p = &gb->ppu;
    p->next = NEVER;
    p->line = p->ly = p->mode = p->blocked = p->window_line = 0;
    p->window_hit = false;
    /* A frame that already had its time ends here. */
    if (gb->now >= 2 * GB_FRAME_CYCLES)
        gb->stop = 1;
    if (gb->link.host.line) {
        uint8_t blank[GB_WIDTH];
        memset(blank, gb->link.host.color ? 64 : 0, sizeof blank);
        for (int y = 0; y < GB_HEIGHT; y++)
            gb->link.host.line(gb->link.host.user, y, blank);
    }
}

/* The first line has no OAM search and goes from mode 0 to drawing. */
static void screen_on(gb_t *gb)
{
    gb_ppu_t *p = &gb->ppu;
    p->line_at = gb->now;
    p->event = DRAW;
    p->next = gb->now + 80 / 2;
    p->coincidence = !p->lyc;
    p->blank_frame = true;
}

void gb_ppu_write(gb_t *gb, uint16_t addr, uint8_t value)
{
    gb_ppu_t *p = &gb->ppu;
    bool was_on = p->lcdc & 0x80;
    switch (addr & 0xff) {
    case 0x40:
        p->lcdc = value;
        if (was_on && !(value & 0x80))
            screen_off(gb);
        else if (!was_on && value & 0x80)
            screen_on(gb);
        gb_schedule(gb);
        break;
    case 0x41:
        /* On DMG the write chooses every condition for a moment. */
        if (was_on && !gb->link.host.color) {
            p->stat = 0x78;
            update_stat(gb, false);
        }
        p->stat = value & 0x78;
        break;
    case 0x42:
        p->scy = value;
        break;
    case 0x43:
        p->scx = value;
        break;
    case 0x45:
        p->lyc = value;
        if (was_on && (p->event != LINE_END || p->line == 153))
            p->coincidence = p->ly == value;
        break;
    case 0x47:
        p->bgp = value;
        break;
    case 0x48:
    case 0x49:
        p->obp[addr & 1] = value;
        break;
    case 0x4a:
        p->wy = value;
        break;
    case 0x4b:
        p->wx = value;
        break;
    default:
        break;
    }
    if (p->lcdc & 0x80)
        update_stat(gb, false);
}
