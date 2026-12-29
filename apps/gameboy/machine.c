#include "machine.h"
#include "flux.h"
#include "../common/game_file.h"

enum { CHUNK = 8192, MAX_MISSES = 8 };
_Static_assert(sizeof(console_t) + 131072 + GB_CLOCK_SAVE + 3 * GB_BANK <= OS_BLOCK_MAX,
               "two live pages and at least one for the next bank");
_Static_assert(sizeof(console_t) + sizeof(gb_color_t) + 65536 + GB_CLOCK_SAVE + 3 * GB_BANK <=
                   OS_BLOCK_MAX,
               "a 64 KiB Color save fits even in the smallest arena");
_Static_assert(GB_FRAME_SAMPLES(OS_VOICE_RATE) <= 512, "one speaker call per frame");
_Static_assert(sizeof flux_rom == 2 * GB_BANK, "the built-in game occupies both ROM slots");

/* Count days from March so the leap day comes last, as in Weather. */
static uint64_t utc(void)
{
    os_time_t t;
    if (!os_time(&t))
        return 0;
    int year = t.year - (t.month < 3);
    int month = t.month + (t.month < 3 ? 9 : -3);
    int days = year * 365 + year / 4 - year / 100 + year / 400 + (153 * month + 2) / 5 + t.day -
               719469;
    int64_t seconds = ((int64_t)days * 1440 + t.hour * 60 + t.minute - t.zone) * 60 + t.second;
    return seconds > 0 ? (uint64_t)seconds : 0;
}

/* The two mapped banks must remain readable even if a replacement read fails. Keep
 * other recent banks too. A loop alternating banks cannot hold the device indefinitely. */
static const uint8_t *page(void *user, int slot, uint32_t bank)
{
    machine_t *m = user;
    if (!m->rom)
        return m->console->bytes + bank * GB_BANK;
    int pick = -1;
    for (int i = 0; i < m->pages; i++) {
        if (m->age[i] && m->bank[i] == bank) {
            pick = i;
            break;
        }
        if (i != m->slot[0] && i != m->slot[1] && (pick < 0 || m->age[i] < m->age[pick]))
            pick = i;
    }
    if (pick < 0)
        return NULL;
    uint8_t *data = m->console->bytes + m->ram_end + pick * GB_BANK;
    if (!m->age[pick] || m->bank[pick] != bank) {
        if (++m->misses > MAX_MISSES || !os_seek(m->rom, bank * GB_BANK) ||
            os_read(m->rom, data, GB_BANK) != GB_BANK)
            return NULL;
        m->bank[pick] = bank;
    }
    m->age[pick] = ++m->tick;
    m->slot[slot] = pick;
    return data;
}

/* Each group of 16 source pixels fills 15 panel pixels. Weight both neighbours
 * by their overlap, once along a line and once between two lines. No lost rows. */
static void scanline(void *user, int y, const uint8_t *shades)
{
    machine_t *m = user;
    int v = y % 16;
    int row = y - y / 16 - 1;
    uint16_t *out = v ? (uint16_t *)((uint8_t *)m->surface->pixels + row * m->surface->stride) +
                            LCD_X
                      : NULL;
    for (int x = 0; x < LCD_W; x += 15, shades += 16) {
        for (int i = 0; i < 15; i++) {
            int value = (15 - i) * shades[i] + (i + 1) * shades[i + 1];
            if (v)
                out[x + i] = m->colour[(16 - v) * m->previous[x + i] + v * value];
            m->previous[x + i] = (uint8_t)value;
        }
    }
}

/* Keep red and blue in place, green in the high half, so one multiply blends all
 * three channels. Mix colours rather than indices: games can change palettes per line. */
static inline uint32_t mix(uint32_t a, uint32_t b, unsigned weight)
{
    return (((a << 4) + (b - a) * weight + 0x01004008u) >> 4) & 0x07e0f81fu;
}

static void color_scanline(void *user, int y, const uint8_t *indices)
{
    machine_t *m = user;
    gb_color_t *c = m->console->gb.link.host.color;
    if (c->palette_dirty) {
        for (int i = 0; i < 64; i++) {
            unsigned rgb = c->palette[2 * i] | c->palette[2 * i + 1] << 8;
            unsigned green = (rgb >> 5) & 31;
            m->palette[i] = ((rgb & 31) << 11) | ((rgb >> 10) & 31) |
                            ((green * 2 + (green >> 4)) << 21);
        }
        m->palette[64] = 0x07e0f81fu;
        c->palette_dirty = false;
    }
    int v = y % 16;
    int row = y - y / 16 - 1;
    uint16_t *out = v ? (uint16_t *)((uint8_t *)m->surface->pixels + row * m->surface->stride) +
                            LCD_X
                      : NULL;
    for (int x = 0; x < LCD_W; x += 15, indices += 16) {
        for (int i = 0; i < 15; i++) {
            uint32_t pixel = mix(m->palette[indices[i]], m->palette[indices[i + 1]], i + 1);
            if (v) {
                uint32_t c565 = mix(m->previous_rgb[x + i], pixel, v);
                out[x + i] = (uint16_t)(c565 | c565 >> 16);
            }
            m->previous_rgb[x + i] = pixel;
        }
    }
}

static void colours(machine_t *m)
{
    static const unsigned tint[4] = {0xe3f6b6, 0x94c577, 0x477b61, 0x132e32};
    for (int i = 0; i <= 3 * 256; i++) {
        int base = i / 256, t = i % 256;
        unsigned a = tint[base], b = t ? tint[base + 1] : a, mixed = 0;
        for (int j = 0; j < 24; j += 8)
            mixed |= (((a >> j & 255) * (256 - t) + (b >> j & 255) * t + 128) >> 8) << j;
        m->colour[i] = rgb(mixed);
    }
}

static const char *load_save(machine_t *m, const char *name, bool paired)
{
    if (!m->cart.battery || !m->ram_end)
        return NULL;
    os_entry_t e;
    bool home = game_home(name, "/gb");
    /* A pair keeps the old .gb save. Files bypasses the list, so look for
     * the sibling on the card. A separate Color save outlives its sibling. */
    if (home && lower(name[strlen(name) - 1]) == 'c') {
        if (!paired) {
            if (!game_save_path(m->save, name, true, ".gb"))
                return T(BAD_SAVE);
            paired = os_look(m->save, &e);
            if (!paired && os_error() != OS_NOT_FOUND)
                return T(BAD_SAVE);
            *m->save = 0;
        }
        if (game_save_path(m->save, name, true, ".gbc.sav")) {
            if (!paired && !os_look(m->save, &e)) {
                if (os_error() != OS_NOT_FOUND)
                    return T(BAD_SAVE);
                *m->save = 0;
            }
        } else if (paired)
            return T(BAD_SAVE);
    }
    if (!*m->save && !game_save_path(m->save, name, home, ".sav"))
        return T(BAD_SAVE);
    if (!os_look(m->save, &e))
        return os_error() == OS_NOT_FOUND ? NULL : T(BAD_SAVE);
    if (e.folder)
        return T(BAD_SAVE);
    /* A first write that failed may have left an empty file. Other sizes must
     * match the RAM, alone or with a 44- or 48-byte MBC3 clock. */
    if (!e.size)
        return NULL;
    if (e.size != m->cart.ram && e.size != m->ram_end &&
        !(m->cart.clock && e.size == m->ram_end - 4))
        return T(BAD_SAVE);
    m->length = e.size;
    m->file = os_open(m->save, OS_READ);
    return m->file ? NULL : T(BAD_SAVE);
}

const char *machine_open(machine_t *m, const char *name, bool paired)
{
    memset(m, 0, sizeof *m);
    size_t room;
    m->console = os_memory(&room);
    gb_host_t host = {.user = m, .bank = page, .line = scanline};
    if (!strcmp(name, GB_BUILTIN)) {
        colours(m);
        /* Both banks stay in the large block. The core never reads flash directly. */
        memcpy(m->console->bytes, flux_rom, sizeof flux_rom);
        gb_error_t result = gb_init(&m->console->gb, &host, sizeof flux_rom, NULL, 0, OS_VOICE_RATE);
        return result == GB_OK ? NULL : T(BAD_ROM);
    }
    char path[OS_PATH_MAX + 1];
    game_path(path, "/gb", name);
    os_entry_t e;
    uint8_t header[GB_HEADER];
    if (!os_look(path, &e) || e.folder || !(m->rom = os_open(path, OS_READ)))
        return T(READ_FAILED);
    m->size = e.size;
    if (e.size < sizeof header || os_read(m->rom, header, sizeof header) != sizeof header)
        return T(BAD_ROM);
    gb_error_t error = gb_cart(header, e.size, &m->cart);
    if (error || e.size > 512u * GB_BANK)
        return error == GB_BAD_MAPPER ? T(UNSUPPORTED) : T(BAD_ROM);
    m->ram_end = m->cart.ram + (m->cart.clock ? GB_CLOCK_SAVE : 0);
    size_t extra = m->cart.color ? sizeof(gb_color_t) : 0;
    if (room < sizeof(console_t) + extra + m->ram_end + 3 * GB_BANK)
        return T(NO_ROOM);
    m->pages = (int)((room - sizeof(console_t) - extra - m->ram_end) / GB_BANK);
    if (m->pages > GB_PAGES)
        m->pages = GB_PAGES;
    if (m->cart.color) {
        host.color = (gb_color_t *)(m->console->bytes + m->ram_end + m->pages * GB_BANK);
        host.line = color_scanline;
    } else {
        colours(m);
    }
    memset(m->console->bytes, 0, m->ram_end);
    m->slot[0] = m->slot[1] = -1;
    error = gb_init(&m->console->gb, &host, m->size, m->console->bytes, m->cart.ram, OS_VOICE_RATE);
    if (error)
        return error == GB_NO_BANK ? T(READ_FAILED) : T(BAD_ROM);
    return load_save(m, path, paired);
}

void machine_sound(machine_t *m, bool on)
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

void machine_close(machine_t *m)
{
    machine_sound(m, false);
    if (m->file)
        os_close(m->file);
    if (m->rom)
        os_close(m->rom);
    m->file = m->rom = NULL;
}

bool machine_frame(machine_t *m, gfx_surface_t *s, uint8_t buttons)
{
    m->surface = s;
    m->misses = 0;
    gb_t *gb = &m->console->gb;
    size_t n = gb_run_frame(gb, buttons, m->sound ? m->pcm : NULL, GB_FRAME_SAMPLES(OS_VOICE_RATE));
    m->surface = NULL;
    if (gb->error)
        return false;
    /* A full queue is temporary. Muting the device can release the speaker. */
    if (m->sound && n && !os_replay(m->pcm, n))
        m->sound = os_voice(OS_SPEAKER);
    gfx_surface_dirty(s, LCD_X, LCD_X + LCD_W);
    return true;
}

/* OS_WRITE replaces an existing file only on a successful os_close. Keeping
 * the ROM open lets us check the original card is still in place first. */
bool machine_save(machine_t *m)
{
    if (!*m->save)
        return true;
    if (!os_seek(m->rom, 0))
        return false;
    if (m->cart.clock)
        gb_clock_save(&m->console->gb, utc(), m->console->bytes + m->cart.ram);
    m->length = m->ram_end;
    m->offset = 0;
    m->writing = true;
    m->file = os_open(m->save, OS_WRITE);
    return m->file != NULL;
}

transfer_t machine_transfer(machine_t *m)
{
    if (!m->file)
        return IO_DONE;
    size_t n = m->length - m->offset;
    if (n > CHUNK)
        n = CHUNK;
    uint8_t *p = m->console->bytes + m->offset;
    bool ok = m->writing ? os_write(m->file, p, n) : os_read(m->file, p, n) == n;
    m->offset += n;
    if (ok && m->offset < m->length)
        return IO_MORE;
    ok = os_close(m->file) && ok;
    m->file = NULL;
    if (ok && !m->writing && m->length > m->cart.ram) {
        uint8_t *clock = m->console->bytes + m->cart.ram;
        size_t size = m->length - m->cart.ram;
        bool stamped = false;
        for (size_t i = 40; i < size; i++)
            stamped |= clock[i] != 0;
        ok = gb_clock_load(&m->console->gb, clock, size, stamped ? utc() : 0);
    }
    return ok ? IO_DONE : IO_FAILED;
}
