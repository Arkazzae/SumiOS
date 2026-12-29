#include "machine.h"
#include "../common/ui.h"
#include "builtin.h"

_Static_assert(sizeof(gba_t) + 48 * GBA_PAGE <= OS_BLOCK_MAX,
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
const char *gba_open(machine_t *m, const char *name)
{
    memset(m, 0, sizeof *m);
    size_t bytes;
    m->gba = os_memory(&bytes);
    unsigned size = sizeof sun_rom;
    if (strcmp(name, GBA_BUILTIN)) {
        char path[OS_PATH_MAX + 1];
        snprintf(path, sizeof path, "/gba/%s", name);
        os_entry_t e;
        if (!os_look(path, &e) || e.folder)
            return T(READ_FAILED);
        if (e.size > GBA_MAX)
            return T(TOO_LARGE);
        if (strlen(name) + 4 > OS_NAME_MAX)
            return T(BAD_SAVE);
        size = e.size;
        m->rom = os_open(path, OS_READ);
        if (!m->rom)
            return T(READ_FAILED);
    }
    const char *err = report(gba_init(m->gba, bytes, m, size, read_rom, spill));
    if (err)
        return err;
    for (unsigned x = 0; x < LCD_W; x++) {
        unsigned pos = (x * 32 + 16) * 240 / LCD_W - 16;
        m->index[x] = pos >> 5;
        m->weight[x] = pos & 31;
    }
    if (!m->rom)
        return NULL;
    snprintf(m->save, sizeof m->save, "/gba/%s.sav", name);
    os_entry_t e;
    if (!os_look(m->save, &e))
        return os_error() == OS_NOT_FOUND ? NULL : T(READ_FAILED);
    if (e.folder || e.size != GBA_SRAM)
        return T(BAD_SAVE);
    os_file_t *file = os_open(m->save, OS_READ);
    if (!file)
        return T(BAD_SAVE);
    bool ok = true;
    uint8_t page[GBA_PAGE];
    for (unsigned i = 0; ok && i < GBA_SRAM / GBA_PAGE; i++)
        ok =
            os_read(file, page, sizeof page) == sizeof page && gba_save_page(m->gba, i, page, true);
    return os_close(file) && ok ? NULL : T(BAD_SAVE);
}
bool gba_save(machine_t *m)
{
    if (!m->rom || !*m->save || !m->gba->dirty)
        return true;
    if (!os_seek(m->rom, 0))
        return false;
    /* Resolve any card-backed pages before opening the replacement file.
     * With at least 48 slots, the 32 just-touched SRAM pages stay resident. */
    gba_t *g = m->gba;
    g->reads = g->writes = 0;
    uint8_t page[GBA_PAGE];
    for (unsigned i = 0; i < GBA_SRAM / GBA_PAGE; i++)
        if (!gba_save_page(g, i, page, false))
            return false;
    os_file_t *file = os_open(m->save, OS_WRITE);
    if (!file)
        return false;
    bool ok = true;
    for (unsigned i = 0; ok && i < GBA_SRAM / GBA_PAGE; i++)
        ok = gba_save_page(g, i, page, false) && os_write(file, page, sizeof page);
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
static inline uint32_t expand(unsigned c)
{
    unsigned g = (c >> 5) & 31;
    return ((c & 31) << 11) | (c >> 10) | ((2 * g + (g >> 4)) << 21);
}
static inline uint32_t mix(uint32_t a, uint32_t b, unsigned w)
{
    return ((((a << 5) + (b - a) * w) >> 5) & 0x07e0f81fu);
}
static void scanline(void *user, unsigned y, const uint16_t *line)
{
    machine_t *m = user;
    if (y == m->next_y >> 5) {
        for (int x = 0; x < LCD_W; x++) {
            const uint16_t *pair = line + m->index[x];
            m->previous[x] = mix(expand(pair[0]), expand(pair[1]), m->weight[x]);
        }
    } else if (y == (m->next_y >> 5) + 1 && m->row < 135) {
        uint16_t *out = (uint16_t *)((uint8_t *)m->surface->pixels + m->row * m->surface->stride);
        for (int x = 0; x < LCD_W; x++) {
            const uint16_t *pair = line + m->index[x];
            unsigned bottom = mix(expand(pair[0]), expand(pair[1]), m->weight[x]);
            uint32_t c = mix(m->previous[x], bottom, m->next_y & 31);
            out[LCD_X + x] = c | (c >> 16);
            m->previous[x] = bottom;
        }
        m->row++;
        m->next_y = (m->row * 32 + 16) * 160 / 135 - 16;
    }
}

const char *gba_play(machine_t *m, gfx_surface_t *screen, uint16_t buttons)
{
    m->surface = screen;
    m->row = 0;
    m->next_y = 16 * 160 / 135 - 16;
    gba_result_t result = gba_frame(m->gba, buttons, screen ? scanline : NULL);
    m->surface = NULL;
    if (screen)
        gfx_surface_dirty(screen, LCD_X, LCD_X + LCD_W);
    return report(result);
}
