#include "machine.h"
#include "../common/game_file.h"
#include "builtin.h"

_Static_assert(sizeof(gba_t) + 96 * GBA_PAGE <= OS_BLOCK_MAX,
               "core leaves room for cartridge and SRAM");
static bool read_rom(void *user, unsigned offset, void *data, unsigned bytes)
{
    machine_t *m = user;
    if (m->rom)
        return os_seek(m->rom, offset) && os_read(m->rom, data, bytes) == bytes;
    memcpy(data, sun_rom + offset, bytes);
    return true;
}
static bool spill(void *user, unsigned offset, void *data, bool write)
{
    machine_t *m = user;
    if (!m->scratch)
        m->scratch = os_open("", OS_TEMP);
    if (!m->scratch || !os_seek(m->scratch, offset))
        return false;
    return write ? os_write(m->scratch, data, GBA_PAGE)
                 : os_read(m->scratch, data, GBA_PAGE) == GBA_PAGE;
}
static const char *report(gba_result_t result)
{
    switch (result) {
    case GBA_OK:
        return NULL;
    case GBA_MEMORY:
        return T(NO_RAM);
    case GBA_IO:
        return T(READ_FAILED);
    case GBA_BAD:
        return T(BAD_ROM);
    case GBA_UNSUPPORTED:
        return T(UNSUPPORTED);
    case GBA_BUSY:
        return T(CACHE);
    default:
        return T(STOPPED);
    }
}
/* The save chips of the last games, so that only the first start searches the file.
 * An entry has 30 bits of the game's name and size and two for the chip. */
enum { KNOWN = 16, CHUNK = 32768, CHUNKS = 8, MARK = 16 };
static void remember(machine_t *m)
{
    uint32_t known[KNOWN] = {0};
    os_load("chips", known, sizeof known);
    memmove(known + 1, known, sizeof known - sizeof *known);
    known[0] = m->id | m->chip;
    os_save("chips", known, sizeof known);
}
static bool recall(machine_t *m)
{
    uint32_t known[KNOWN] = {0};
    os_load("chips", known, sizeof known);
    for (unsigned i = 0; i < KNOWN; i++)
        if (known[i] && (known[i] & ~3u) == m->id) {
            m->chip = known[i] & 3;
            return true;
        }
    return false;
}
/* Nintendo's save libraries leave their name and version in the cartridge, at
 * a multiple of four. One call reads 256 KiB, about 0.2 s, into the free block. */
static bool search(machine_t *m)
{
    static const struct {
        char name[11];
        uint8_t chip;
    } marks[] = {{"EEPROM_V", GBA_EEPROM},    {"SRAM_V", GBA_SRAM},
                 {"SRAM_F_V", GBA_SRAM},      {"FLASH_V", GBA_FLASH64},
                 {"FLASH512_V", GBA_FLASH64}, {"FLASH1M_V", GBA_FLASH128}};
    char *data = (char *)m->gba;
    if (!m->searched)
        memset(data, 0, MARK);
    for (unsigned n = 0; n < CHUNKS && m->searched < m->size; n++) {
        unsigned bytes = m->size - m->searched;
        if (bytes > CHUNK)
            bytes = CHUNK;
        if (!read_rom(m, m->searched, data + MARK, bytes))
            return false;
        m->searched += bytes;
        for (unsigned at = 0; at + MARK <= MARK + bytes; at += 4) {
            const char *p = data + at;
            if (*p != 'E' && *p != 'S' && *p != 'F')
                continue;
            for (unsigned i = 0; i < sizeof marks / sizeof *marks; i++) {
                unsigned length = strlen(marks[i].name);
                if (!memcmp(p, marks[i].name, length) && p[length] >= '0' && p[length] <= '9') {
                    m->chip = marks[i].chip;
                    m->found = true;
                    return true;
                }
            }
        }
        /* A name may lie across two chunks. */
        memcpy(data, data + bytes, MARK);
    }
    m->found = m->searched >= m->size;
    return true;
}
const char *gba_open(machine_t *m, const char *name)
{
    memset(m, 0, sizeof *m);
    size_t bytes;
    m->gba = os_memory(&bytes);
    m->size = sizeof sun_rom;
    m->found = !strcmp(name, GBA_BUILTIN);
    if (!m->found) {
        char path[OS_PATH_MAX + 1];
        game_path(path, "/gba", name);
        os_entry_t e;
        if (!os_look(path, &e) || e.folder)
            return T(READ_FAILED);
        if (e.size > GBA_MAX)
            return T(TOO_LARGE);
        if (!game_save_path(m->save, path, false, ".sav"))
            return T(BAD_SAVE);
        m->size = e.size;
        m->rom = os_open(path, OS_READ);
        if (!m->rom)
            return T(READ_FAILED);
        m->id = 2166136261u ^ m->size;
        /* A game in the list already has a cache key based on its file name. */
        const char *key = game_home(path, "/gba") ? game_leaf(path) : path;
        for (const char *c = key; *c; c++)
            m->id = (m->id ^ (uint8_t)*c) * 16777619u;
        m->id = (m->id & ~3u) | 4;
    }
    /* The header has to be right before the whole file is searched. */
    return report(gba_init(m->gba, bytes, m, m->size, read_rom, spill));
}
const char *gba_load(machine_t *m)
{
    if (!m->found) {
        bool known = !m->searched && recall(m);
        if (!known && !search(m))
            return T(READ_FAILED);
        if (!known && m->found)
            remember(m);
        m->found |= known;
        return NULL;
    }
    size_t bytes;
    os_memory(&bytes);
    const char *err = report(gba_init(m->gba, bytes, m, m->size, read_rom, spill));
    if (err)
        return err;
    gba_chip(m->gba, m->chip);
    for (unsigned x = 0; x < LCD_W; x++) {
        unsigned pos = (x * 32 + 16) * 240 / LCD_W - 16;
        m->index[x] = pos >> 5;
        m->weight[x] = pos & 31;
    }
    /* The low ten bits hold red and green. Leave space for the five
     * fractional bits of each channel during bilinear interpolation. */
    for (unsigned i = 0; i < 1024; i++) {
        unsigned green = i >> 5;
        m->colours[i] = ((i & 31) << 11) | ((2 * green + (green >> 4)) << 21);
    }
    m->ready = true;
    os_entry_t e;
    if (!m->rom)
        return NULL;
    if (!os_look(m->save, &e))
        return os_error() == OS_NOT_FOUND ? NULL : T(READ_FAILED);
    /* Version 0.1.0 wrote 32 KiB for every game and knew no flash commands, so for
     * Flash such a file holds nothing. It stays until the game saves. */
    bool is_flash = m->chip == GBA_FLASH64 || m->chip == GBA_FLASH128;
    if (!e.folder && is_flash && e.size == 32768)
        return NULL;
    /* A first save that failed leaves an empty file. */
    if (!e.folder && !e.size)
        return NULL;
    /* A small EEPROM has 512 bytes. */
    if (e.folder || (e.size != gba_chip_bytes(m->gba) && (m->chip != GBA_EEPROM || e.size != 512)))
        return T(BAD_SAVE);
    os_file_t *file = os_open(m->save, OS_READ);
    if (!file)
        return T(BAD_SAVE);
    bool ok = true;
    uint8_t page[GBA_PAGE];
    for (unsigned at = 0; ok && at < e.size; at += GBA_PAGE) {
        size_t n = e.size - at < GBA_PAGE ? e.size - at : GBA_PAGE;
        memset(page, 0xff, sizeof page);
        m->gba->reads = m->gba->writes = 0;
        ok = os_read(file, page, n) == n && gba_save_page(m->gba, at / GBA_PAGE, page, true);
    }
    return os_close(file) && ok ? NULL : T(BAD_SAVE);
}
bool gba_save(machine_t *m)
{
    if (!m->rom || !m->ready || !m->gba->dirty)
        return true;
    if (!os_seek(m->rom, 0))
        return false;
    gba_t *g = m->gba;
    /* A game that stopped on an error still has its save. */
    g->error = GBA_OK;
    /* Every page has to be readable before the replacement file is opened. */
    uint8_t pair[2][GBA_PAGE];
    os_file_t *file = NULL;
    unsigned pages = gba_chip_bytes(g) / GBA_PAGE;
    bool ok = true;
    for (unsigned pass = 0; pass < 2; pass++) {
        g->reads = g->writes = 0;
        for (unsigned i = 0; ok && i < pages; i += 2)
            ok = gba_save_page(g, i, pair[0], false) && gba_save_page(g, i + 1, pair[1], false) &&
                 (!pass || os_write(file, pair, sizeof pair));
        if (!pass && (!ok || !(file = os_open(m->save, OS_WRITE))))
            return false;
    }
    if (!os_close(file) || !ok)
        return false;
    g->dirty = false;
    return true;
}
void gba_close(machine_t *m)
{
    if (m->rom)
        os_close(m->rom);
    if (m->scratch)
        os_close(m->scratch);
    m->scratch = m->rom = NULL;
}

/* Five spare bits per component for bilinear scaling into the LCD surface.
 * Keep just the first horizontal pass for the next pair of lines. */
static inline uint32_t expand(const machine_t *m, unsigned c)
{
    return m->colours[c & 1023] | (c >> 10);
}
static inline uint32_t mix(uint32_t a, uint32_t b, unsigned w)
{
    return ((((a << 5) + (b - a) * w) >> 5) & 0x07e0f81fu);
}
/* One line in the width of the screen. Most dots of the line are the right one of a
 * pair and then the left one of the next: they are expanded once. With a row to
 * write, it comes from the line before, which makes room for this one. */
static void stretch(machine_t *m, const uint16_t *line, uint16_t *out, unsigned w)
{
    /* The same source row needs neither pass. The horizontal result
     * stays in previous even when the LCD did not need the row itself. */
    if (m->row && !memcmp(m->source, line, sizeof m->source)) {
        if (out)
            for (int x = 0; x < LCD_W; x++) {
                uint32_t c = m->previous[x];
                out[x] = c | (c >> 16);
            }
        return;
    }
    memcpy(m->source, line, sizeof m->source);
    const uint16_t *at = line;
    const uint8_t *index = m->index, *weight = m->weight;
    uint32_t right = expand(m, *at), *previous = m->previous, *end = previous + LCD_W;
    while (previous < end) {
        const uint16_t *pair = line + *index++;
        uint32_t left = pair == at ? right : expand(m, *pair);
        at = pair + 1;
        right = expand(m, *at);
        uint32_t bottom = mix(left, right, *weight++);
        if (out) {
            uint32_t c = mix(*previous, bottom, w);
            *out++ = c | (c >> 16);
        }
        *previous++ = bottom;
    }
}
static void scanline(void *user, unsigned y, const uint16_t *line)
{
    machine_t *m = user;
    if (!y || m->scaling) {
        m->scaling = os_frame_bgr555(y, line);
        if (m->scaling)
            return;
        if (y)
            return; /* A failed second CPU. Redraw in software next frame. */
    }
    if (y == m->next_y >> 5)
        stretch(m, line, NULL, 0);
    else if (y == (m->next_y >> 5) + 1 && m->row < 135) {
        /* Leave the preceding picture to the other CPU until we really
         * need the surface. The skipped frames and VBlank run in parallel. */
        if (!m->row)
            os_frame_acquire();
        uint16_t *out = (uint16_t *)((uint8_t *)m->surface->pixels + m->row * m->surface->stride);
        stretch(m, line, out + LCD_X, m->next_y & 31);
        m->row++;
        m->next_y = (m->row * 32 + 16) * 160 / 135 - 16;
    }
}

const char *gba_play(machine_t *m, gfx_surface_t *screen, uint16_t buttons)
{
    m->surface = screen;
    m->gba->rows = &m->rows;
    m->row = 0;
    m->next_y = 16 * 160 / 135 - 16;
    gba_result_t result = gba_frame(m->gba, buttons, screen ? scanline : NULL);
    if (m->scaling) {
        os_frame_acquire();
        m->scaling = false;
    }
    if (result == GBA_OK)
        m->frames++;
    m->surface = NULL;
    if (screen)
        gfx_surface_dirty(screen, LCD_X, LCD_X + LCD_W);
    return report(result);
}
