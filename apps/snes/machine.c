#include "machine.h"
#include "../common/game_file.h"
#include "sky.h"

_Static_assert((int)OS_BLOCK_MAX >= SNES_RAM + 8192, "room for the console and 8 KiB SRAM");

/* The pages of the cartridge that are in memory, found through the low bits of their number.
 * A page that comes again and again collects uses and outlives those that pass by once: games go
 * round more pages than fit, and there the oldest page is the one that is needed next. */
static uint8_t *place(machine_t *m, unsigned slot)
{
    return slot < OWN_SLOTS ? m->own[slot] : m->cache + (slot - OWN_SLOTS) * SNES_PAGE;
}
static unsigned spare_slot(machine_t *m)
{
    unsigned slot, code = m->snes.code_page / SNES_PAGE, data = m->snes.data_page / SNES_PAGE;
    for (;;) {
        slot = m->hand;
        m->hand = slot + 1 < m->slots ? slot + 1 : 0;
        if (m->bank[slot] == code || m->bank[slot] == data)
            continue;
        if (!m->uses[slot])
            break;
        m->uses[slot]--;
    }
    uint8_t *link = &m->head[m->bank[slot] % HEADS];
    while (*link != NO_SLOT && *link != slot)
        link = &m->next[*link];
    if (*link == slot)
        *link = m->next[slot];
    return slot;
}
static const uint8_t *page(void *user, unsigned offset)
{
    machine_t *m = user;
    if (!m->rom)
        return sky_rom + offset;
    unsigned bank = offset / SNES_PAGE;
    for (unsigned slot = m->head[bank % HEADS]; slot != NO_SLOT; slot = m->next[slot])
        if (m->bank[slot] == bank) {
            if (m->uses[slot] < MOST_USES)
                m->uses[slot]++;
            return place(m, slot);
        }
    if (++m->misses > MAX_MISSES)
        return NULL;
    unsigned slot = m->used < m->slots ? m->used++ : spare_slot(m);
    uint8_t *data = place(m, slot);
    if (!os_seek(m->rom, offset + m->offset) || os_read(m->rom, data, SNES_PAGE) != SNES_PAGE)
        return NULL;
    m->uses[slot] = 0;
    m->bank[slot] = bank;
    m->next[slot] = m->head[bank % HEADS];
    m->head[bank % HEADS] = slot;
    return data;
}

const char *snes_open(machine_t *m, const char *name)
{
    memset(m, 0, sizeof *m);
    size_t bytes;
    uint8_t *ram = os_memory(&bytes);
    char path[OS_PATH_MAX + 1];
    unsigned size = sizeof sky_rom;
    if (strcmp(name, SNES_BUILTIN)) {
        game_path(path, "/snes", name);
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
    m->slots = OWN_SLOTS;
    memset(m->head, NO_SLOT, sizeof m->head);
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
    if (!m->rom || !s->battery)
        return NULL;
    if (!game_save_path(m->save, path, game_home(path, "/snes"), ".srm"))
        return T(BAD_SAVE);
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

/* Bilinear scaling into the LCD surface, w of 32 between two colours of a line. */
static inline uint32_t mix(uint32_t a, uint32_t b, unsigned w)
{
    return ((((a << 5) + (b - a) * w) >> 5) & 0x07e0f81fu);
}
/* 256 dots to 180. The places repeat after 45, so they are written out as constants: AT is the
 * place of dot i in 32 parts of a dot of the console. `to` may be `line` itself. */
#define AT(i) (((i) * 32 + 16) * SNES_WIDTH / LCD_W - 16)
#define ONE(i)                                                                                     \
    a = (i) && AT(i) >> 5 == (AT((i) - 1) >> 5) + 1 ? b : line[AT(i) >> 5];                        \
    b = line[(AT(i) >> 5) + 1];                                                                    \
    to[i] = mix(a, b, AT(i) & 31);
#define FIVE(i) ONE(i) ONE((i) + 1) ONE((i) + 2) ONE((i) + 3) ONE((i) + 4)
static void narrow(uint32_t *to, const uint32_t *line)
{
    for (const uint32_t *end = line + SNES_WIDTH; line < end; line += 64, to += 45) {
        uint32_t a, b = 0;
        FIVE(0) FIVE(5) FIVE(10) FIVE(15) FIVE(20) FIVE(25) FIVE(30) FIVE(35) FIVE(40)
    }
}
_Static_assert(AT(45) == AT(0) + 64 * 32 && LCD_W == 4 * 45, "the places repeat");

static void scanline(void *user, unsigned y, uint32_t *line)
{
    machine_t *m = user;
    if (m->row == LCD_H)
        return;
    if (y == m->next_y >> 5) {
        narrow(m->previous, line);
        return;
    }
    /* The second line of a row. It may be the first one of the next row too. */
    narrow(line, line);
    uint16_t *out = (uint16_t *)((uint8_t *)m->surface->pixels + m->row * m->surface->stride);
    out += LCD_X;
    const uint32_t *above = m->previous;
    unsigned w = m->next_y & 31;
    for (unsigned x = 0; x < LCD_W; x++) {
        uint32_t c = mix(above[x], line[x], w);
        out[x] = c | (c >> 16);
    }
    m->row++;
    m->next_y = (m->row * 32 + 16) * SNES_HEIGHT / LCD_H - 16;
    if (y == m->next_y >> 5)
        memcpy(m->previous, line, sizeof m->previous);
}

const char *snes_play(machine_t *m, gfx_surface_t *screen, uint16_t buttons)
{
    m->misses = 0;
    m->surface = screen;
    m->row = 0;
    m->next_y = 16 * SNES_HEIGHT / LCD_H - 16;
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
