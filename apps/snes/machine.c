#include "machine.h"
#include "../common/ui.h"
#include "sky.h"

_Static_assert((int)OS_BLOCK_MAX >= SNES_RAM + 8192, "room for the console and 8 KiB SRAM");

/* One immutable page at a time, including on an unaligned .smc image.
 * The CPU uses the current page directly until it crosses a boundary. */
static const uint8_t *page(void *user, unsigned offset)
{
    machine_t *m = user;
    if (!m->rom)
        return sky_rom + offset;
    unsigned bank = offset / SNES_PAGE;
    unsigned slot = 0;
    for (unsigned i = 0; i < m->slots; i++) {
        if (m->age[i] && m->bank[i] == bank) {
            slot = i;
            break;
        }
        if (m->age[i] < m->age[slot])
            slot = i;
    }
    uint8_t *data = slot < 2 ? m->first[slot] : m->cache + (slot - 2) * SNES_PAGE;
    if (!m->age[slot] || m->bank[slot] != bank) {
        if (++m->misses > MAX_MISSES || !os_seek(m->rom, offset + m->offset) ||
            os_read(m->rom, data, SNES_PAGE) != SNES_PAGE)
            return NULL;
        m->bank[slot] = bank;
    }
    m->age[slot] = ++m->clock;
    return data;
}

const char *snes_open(machine_t *m, const char *name)
{
    memset(m, 0, sizeof *m);
    size_t bytes;
    uint8_t *ram = os_memory(&bytes);
    unsigned size = sizeof sky_rom;
    if (strcmp(name, SNES_BUILTIN)) {
        char path[OS_PATH_MAX + 1];
        snprintf(path, sizeof path, "/snes/%s", name);
        os_entry_t e;
        if (!os_look(path, &e) || e.folder)
            return T(READ_FAILED);
        if (e.size > SNES_MAX + 512)
            return T(TOO_LARGE);
        m->offset = e.size & 32767;
        if (m->offset && m->offset != 512)
            return T(BAD_ROM);
        size = e.size - m->offset;
        m->rom = os_open(path, OS_READ);
        if (!m->rom)
            return T(READ_FAILED);
    }
    m->slots = 2;
    snes_t *s = &m->snes;
    switch (snes_init(s, ram, bytes, size, page, m)) {
    case SNES_CHIP:
        return T(UNSUPPORTED);
    case SNES_NO_RAM:
        return T(NO_RAM);
    case SNES_IO:
        return T(READ_FAILED);
    case SNES_OK:
        break;
    default:
        return T(BAD_ROM);
    }
    unsigned used = SNES_RAM + s->save_size;
    m->cache = ram + used;
    m->slots += (bytes - used) / SNES_PAGE;
    if (m->slots > CACHE_SLOTS)
        m->slots = CACHE_SLOTS;
    for (unsigned x = 0; x < LCD_W; x++) {
        unsigned pos = (x * 32 + 16) * SNES_WIDTH / LCD_W - 16;
        m->index[x] = pos >> 5;
        m->weight[x] = pos & 31;
    }
    if (!m->rom || !s->battery)
        return NULL;
    snprintf(m->save, sizeof m->save, "/snes/%.*s.srm", (int)strlen(name) - 4, name);
    os_entry_t e;
    if (!os_look(m->save, &e))
        return os_error() == OS_NOT_FOUND ? NULL : T(READ_FAILED);
    if (e.folder || e.size != s->save_size)
        return T(BAD_SAVE);
    os_file_t *file = os_open(m->save, OS_READ);
    if (!file)
        return T(BAD_SAVE);
    size_t n = os_read(file, s->sram, s->save_size);
    return os_close(file) && n == s->save_size ? NULL : T(BAD_SAVE);
}

bool snes_save(machine_t *m)
{
    if (!m->rom || !m->snes.dirty || !*m->save)
        return true;
    if (!os_seek(m->rom, 0))
        return false;
    os_file_t *file = os_open(m->save, OS_WRITE);
    if (!file)
        return false;
    bool ok = os_write(file, m->snes.sram, m->snes.save_size);
    if (!os_close(file) || !ok)
        return false;
    m->snes.dirty = false;
    return true;
}
void snes_close(machine_t *m)
{
    if (m->rom)
        os_close(m->rom);
    m->rom = NULL;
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
        m->next_y = (m->row * 32 + 16) * SNES_HEIGHT / 135 - 16;
    }
}

const char *snes_play(machine_t *m, gfx_surface_t *screen, uint16_t buttons)
{
    m->misses = 0;
    m->surface = screen;
    m->row = 0;
    m->next_y = 16 * SNES_HEIGHT / 135 - 16;
    snes_result_t result = snes_frame(&m->snes, buttons, screen ? scanline : NULL, m);
    m->surface = NULL;
    if (result == SNES_IO)
        return m->misses > MAX_MISSES ? T(CACHE) : T(READ_FAILED);
    if (result != SNES_OK)
        return T(STOPPED);
    if (screen)
        gfx_surface_dirty(screen, LCD_X, LCD_X + LCD_W);
    return NULL;
}
