#include "machine.h"
#include "orbit.h"
#include "../common/game_file.h"

_Static_assert(sizeof(console_t) <= OS_BLOCK_MAX, "cache and console must fit together");
_Static_assert(CACHE_SLOTS <= UINT8_MAX, "one byte per mapping, including the empty slot");
_Static_assert((int)OS_VOICE_RATE == NES_RATE && NES_FRAME_SAMPLES <= 512,
               "one speaker call per frame");

/* A four-step palette. Two copies of each RGB565 colour allow all three
 * components to be interpolated at once, with five spare bits between them. */
#define COLOUR(v) (((v) & 0xf81fU) | (((v) & 0x07e0U) << 16))
static const uint32_t colours[64] = {
    COLOUR(0x630c), COLOUR(0x010f), COLOUR(0x18b3), COLOUR(0x4011),
    COLOUR(0x580d), COLOUR(0x6805), COLOUR(0x6080), COLOUR(0x50e0),
    COLOUR(0x39a0), COLOUR(0x1240), COLOUR(0x0260), COLOUR(0x0244),
    COLOUR(0x01ca), COLOUR(0x0000), COLOUR(0x0000), COLOUR(0x0000),
    COLOUR(0xad75), COLOUR(0x0ade), COLOUR(0x499f), COLOUR(0x80dc),
    COLOUR(0xb059), COLOUR(0xc86d), COLOUR(0xd986), COLOUR(0xb280),
    COLOUR(0x8380), COLOUR(0x4420), COLOUR(0x04a0), COLOUR(0x04a8),
    COLOUR(0x0432), COLOUR(0x0000), COLOUR(0x0000), COLOUR(0x0000),
    COLOUR(0xffdf), COLOUR(0x55df), COLOUR(0x8cdf), COLOUR(0xbbff),
    COLOUR(0xe35f), COLOUR(0xfaf8), COLOUR(0xfbcf), COLOUR(0xfcea),
    COLOUR(0xe5e4), COLOUR(0x9ec3), COLOUR(0x5f06), COLOUR(0x270f),
    COLOUR(0x16b9), COLOUR(0x52aa), COLOUR(0x0000), COLOUR(0x0000),
    COLOUR(0xffff), COLOUR(0xb6df), COLOUR(0xc65f), COLOUR(0xddff),
    COLOUR(0xf5df), COLOUR(0xfd9c), COLOUR(0xfdf8), COLOUR(0xfe55),
    COLOUR(0xf6d3), COLOUR(0xdef2), COLOUR(0xbf14), COLOUR(0xa735),
    COLOUR(0xa6fb), COLOUR(0xbdf7), COLOUR(0x0000), COLOUR(0x0000)
};

static inline uint32_t mix(uint32_t a, uint32_t b, unsigned weight)
{
    return ((((a << 5) + (b - a) * weight) >> 5) & 0x07e0f81fu);
}

/* Two dots of one colour need no mixing, and most dots of a game do. */
static inline uint32_t across(const machine_t *m, const uint8_t *line, int x)
{
    const uint8_t *p = line + m->index[x];
    unsigned left = p[0], right = p[1];
    uint32_t c = colours[left];
    return left == right ? c : mix(c, colours[right], m->weight[x]);
}

typedef uint32_t __attribute__((may_alias)) word_t;

/* Scale 256 x 240 to 180 x 135 (4:3) around pixel centres. Keep one
 * filtered line, then interpolate with the next as it comes from the PPU.
 * Tiles repeat from line to line, so the line goes in blocks of 16 dots. A
 * block with the same dots as in the line before is already filtered. */
static void scanline(void *user, int y, const uint8_t *line)
{
    machine_t *m = user;
    unsigned shift = (uintptr_t)line & 3;
    const word_t *in = (const word_t *)(line - shift);
    uint32_t *kept = m->kept, moved = m->shift != shift;
    uint32_t next = in[0] ^ kept[0];
    m->shift = (uint8_t)shift;
    bool upper = (unsigned)y == (m->next_y >> 5);
    uint16_t *out = (uint16_t *)((uint8_t *)m->surface->pixels + m->row * m->surface->stride) +
                    LCD_X;
    unsigned w = m->next_y & 31;
    for (int b = 0; b < BLOCKS; b++, in += 4, kept += 4) {
        int x = m->first[b], end = m->first[b + 1];
        uint32_t a0 = in[0], a1 = in[1], a2 = in[2], a3 = in[3];
        /* The last dot is mixed with the first one of the next block. */
        uint32_t changed = moved | next | (a1 ^ kept[1]) | (a2 ^ kept[2]) | (a3 ^ kept[3]);
        next = in[4] ^ kept[4];
        if (!(changed | next)) {
            for (; !upper && x < end; x++) {
                uint32_t c = m->previous[x];
                out[x] = (uint16_t)(c | (c >> 16));
            }
            continue;
        }
        kept[0] = a0;
        kept[1] = a1;
        kept[2] = a2;
        kept[3] = a3;
        if (upper) {
            for (; x < end; x++)
                m->previous[x] = across(m, line, x);
            continue;
        }
        for (; x < end; x++) {
            uint32_t c = across(m, line, x), top = m->previous[x];
            if (top != c) {
                m->previous[x] = c;
                c = mix(top, c, w);
            }
            out[x] = (uint16_t)(c | (c >> 16));
        }
    }
    kept[0] = in[0];
    if (!upper) {
        m->row++;
        m->next_y = ((m->row * 32 + 16) * NES_HEIGHT) / 135 - 16;
    }
}

const char *nes_machine_open(machine_t *m, const char *name)
{
    memset(m, 0, sizeof *m);
    m->console = os_memory(NULL);
    for (unsigned x = 0; x < LCD_W; x++) {
        unsigned u = (x * 32 + 16) * NES_WIDTH / LCD_W - 16;
        m->index[x] = (uint8_t)(u >> 5);
        m->weight[x] = u & 31;
        m->first[(u >> 9) + 1] = (uint8_t)(x + 1);
    }
    m->shift = 4; /* no line kept yet */
    if (!strcmp(name, NES_BUILTIN)) {
        nes_result_t result = nes_init(&m->console->nes, orbit_rom, sizeof orbit_rom);
        return result == NES_OK ? NULL : T(BAD_ROM);
    }
    char path[OS_PATH_MAX + 1];
    game_path(path, "/nes", name);
    os_entry_t e;
    if (!os_look(path, &e) || e.folder)
        return T(READ_FAILED);
    if (e.size < 16)
        return T(BAD_ROM);
    if (e.size > IMAGE_MAX)
        return T(TOO_LARGE);
    m->rom = os_open(path, OS_READ);
    if (!m->rom)
        return T(READ_FAILED);
    m->reading = true;
    m->size = e.size;
    if (!game_save_path(m->save, path, game_home(path, "/nes"), ".sav"))
        return T(BAD_SAVE);
    return NULL;
}

void nes_machine_sound(machine_t *m, bool on)
{
    if (m->sound == on)
        return;
    if (on)
        m->sound = os_voice(OS_SPEAKER);
    else {
        os_voice(OS_VOICE_OFF);
        m->sound = false;
    }
}

void nes_machine_close(machine_t *m)
{
    nes_machine_sound(m, false);
    if (m->file)
        os_close(m->file);
    if (m->rom)
        os_close(m->rom);
    m->file = m->rom = NULL;
}

bool nes_machine_frame(machine_t *m, gfx_surface_t *s, uint8_t buttons)
{
    m->misses = 0;
    m->surface = s;
    m->row = 0;
    m->next_y = 16 * NES_HEIGHT / 135 - 16;
    size_t count = nes_frame(&m->console->nes, buttons, s ? scanline : NULL, m,
                             m->sound ? m->pcm : NULL);
    m->surface = NULL;
    if (!count) {
        if (m->console->nes.page_error)
            m->error = T(READ_FAILED);
        return false;
    }
    if (m->sound && !os_replay(m->pcm, count))
        m->sound = os_voice(OS_SPEAKER);
    if (s)
        gfx_surface_dirty(s, LCD_X, LCD_X + LCD_W);
    return true;
}

/* The open cartridge handle checks the original card is still present. */
bool nes_machine_save(machine_t *m)
{
    if (!*m->save)
        return true;
    if (!os_seek(m->rom, 0))
        return false;
    m->writing = true;
    m->file = os_open(m->save, OS_WRITE);
    return m->file != NULL;
}

/* Keep program and graphics in separate LRU pools. Loading a whole 8 KiB
 * page for each 1 KiB animation bank can evict code used every frame.
 * Give the program three quarters of the cache. Either pool can use
 * space left over when the other has fewer banks than its share. */
static const uint8_t *page(void *user, unsigned slot, unsigned offset)
{
    machine_t *m = user;
    const nes_t *n = &m->console->nes;
    unsigned programs = (CACHE_PAGES * 3 + 3) / 4;
    if (programs > n->programs * 2)
        programs = n->programs * 2;
    if (programs + n->pages / 2 < CACHE_PAGES)
        programs = CACHE_PAGES - n->pages / 2;
    unsigned first = 0, end = programs, bytes = NES_PAGE;
    if (slot >= 4) {
        first = programs;
        end += (CACHE_PAGES - programs) * (NES_PAGE / NES_PATTERN);
        bytes = NES_PATTERN;
    }
    unsigned old = m->slot[slot], pick = CACHE_SLOTS, bank = offset / NES_PATTERN;
    if (old < CACHE_SLOTS && m->bank[old] == bank)
        pick = old;
    else {
        for (unsigned i = first; i < end; i++) {
            if (m->age[i] && m->bank[i] == bank) {
                pick = i;
                break;
            }
            if (!m->pins[i] && (pick == CACHE_SLOTS || m->age[i] < m->age[pick]))
                pick = i;
        }
    }
    if (pick == CACHE_SLOTS)
        return NULL;
    uint8_t *data = m->console->image + first * NES_PAGE + (pick - first) * bytes;
    if (!m->age[pick] || m->bank[pick] != bank) {
        if (++m->misses > MAX_MISSES || !os_seek(m->rom, m->offset + offset) ||
            os_read(m->rom, data, bytes) != bytes)
            return NULL;
        m->bank[pick] = (uint16_t)bank;
    }
    if (old < CACHE_SLOTS)
        m->pins[old]--;
    m->pins[pick]++;
    m->slot[slot] = (uint8_t)pick;
    m->age[pick] = ++m->tick;
    return data;
}

static transfer_t cartridge(machine_t *m)
{
    console_t *c = m->console;
    nes_result_t result;
    if (m->size > sizeof c->image) {
        /* Keep the header and trainer beyond the cache during initial mapping. */
        uint8_t *header = c->image + CACHE_PAGES * NES_PAGE;
        if (os_read(m->rom, header, 528) != 528) {
            m->error = T(READ_FAILED);
            return IO_FAILED;
        }
        m->offset = header[6] & 4 ? 528 : 16;
        memset(m->slot, CACHE_SLOTS, sizeof m->slot);
        result = nes_init_paged(&c->nes, header, m->size, page, m);
    } else {
        unsigned left = m->size - m->offset;
        unsigned amount = left < NES_PAGE ? left : NES_PAGE;
        if (os_read(m->rom, c->image + m->offset, amount) != amount) {
            m->error = T(READ_FAILED);
            return IO_FAILED;
        }
        m->offset += amount;
        if (m->offset < m->size)
            return IO_MORE;
        result = nes_init(&c->nes, c->image, m->size);
    }
    m->reading = false;
    if (result != NES_OK) {
        m->error = result == NES_NO_PAGE ? T(READ_FAILED)
                   : result == NES_BAD_FILE ? T(BAD_ROM) : T(UNSUPPORTED);
        return IO_FAILED;
    }
    if (!m->console->nes.battery) {
        m->save[0] = 0;
        return IO_DONE;
    }
    os_entry_t e;
    if (!os_look(m->save, &e))
        return os_error() == OS_NOT_FOUND ? IO_DONE : IO_FAILED;
    if (e.folder)
        return IO_FAILED;
    if (!e.size)
        return IO_DONE;
    if (e.size != NES_SRAM || !(m->file = os_open(m->save, OS_READ)))
        return IO_FAILED;
    return IO_MORE;
}

transfer_t nes_machine_transfer(machine_t *m)
{
    if (m->reading)
        return cartridge(m);
    if (!m->file)
        return IO_DONE;
    uint8_t *ram = m->console->nes.sram;
    bool ok = m->writing ? os_write(m->file, ram, NES_SRAM)
                         : os_read(m->file, ram, NES_SRAM) == NES_SRAM;
    ok = os_close(m->file) && ok;
    m->file = NULL;
    return ok ? IO_DONE : IO_FAILED;
}
