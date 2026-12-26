#include "machine.h"
#include "../common/ui.h"

_Static_assert(sizeof(p8_t) <= OS_BLOCK_MAX, "the compiler and VM share one app block");
_Static_assert((int)OS_VOICE_RATE == P8_RATE && P8_SAMPLES <= 512, "one speaker call per frame");
static const uint8_t glow[] = {
#include "glow.p8.inc"
};

static bool failed(machine_t *m, const char *reason)
{
    m->error = reason;
    return false;
}

static bool result(machine_t *m, p8_result_t r)
{
    switch (r) {
    case P8_OK:
        return true;
    case P8_BAD_CART:
        return failed(m, T(BAD_ROM));
    case P8_SYNTAX:
        snprintf(m->why, sizeof m->why, "%s %u", T(LINE), m->p->line);
        return failed(m, m->why);
    case P8_FULL:
        return failed(m, T(FULL));
    case P8_BUDGET:
        return failed(m, T(BUDGET));
    default:
        return failed(m, T(RUNTIME));
    }
}

bool p8_open(machine_t *m, const char *name)
{
    memset(m, 0, sizeof *m);
    m->p = os_memory(NULL);
    for (unsigned i = 0; i < 32; i++)
        m->colours[i] = rgb(p8_colours[i]);
    if (!strcmp(name, P8_BUILTIN))
        return result(m, p8_load(m->p, glow, sizeof glow, NULL));
    char path[OS_PATH_MAX + 1];
    snprintf(path, sizeof path, "/p8/%s", name);
    os_entry_t e;
    if (!os_look(path, &e) || e.folder)
        return failed(m, T(READ_FAILED));
    if (e.size > P8_CART_MAX)
        return failed(m, T(TOO_LARGE));
    if (!e.size)
        return failed(m, T(BAD_ROM));
    m->size = e.size;
    m->rom = os_open(path, OS_READ);
    if (!m->rom)
        return failed(m, T(READ_FAILED));
    /* Strip just the last extension. A .p8 and .p8.png with the same title
     * have independent saves, and both are short enough for a FAT name. */
    int base = (int)(strrchr(name, '.') - name);
    if (base + 4 > OS_NAME_MAX)
        return failed(m, T(BAD_SAVE));
    snprintf(m->save, sizeof m->save, "/p8/%.*s.sav", base, name);
    return true;
}

bool p8_read(machine_t *m)
{
    if (!m->rom)
        return true;
    unsigned n = m->size - m->offset;
    if (n > 8192)
        n = 8192;
    if (os_read(m->rom, m->p->cart + m->offset, n) != n)
        return failed(m, T(READ_FAILED));
    m->offset += n;
    if (m->offset < m->size)
        return true;
    os_entry_t e;
    uint8_t saved[P8_SAVE];
    bool exists = os_look(m->save, &e);
    if (exists) {
        if (e.folder || e.size != sizeof saved)
            return failed(m, T(BAD_SAVE));
        os_file_t *f = os_open(m->save, OS_READ);
        if (!f)
            return failed(m, T(BAD_SAVE));
        size_t got = os_read(f, saved, sizeof saved);
        if (!os_close(f) || got != sizeof saved)
            return failed(m, T(BAD_SAVE));
    } else if (os_error() != OS_NOT_FOUND)
        return failed(m, T(READ_FAILED));
    return result(m, p8_load(m->p, m->p->cart, m->size, exists ? saved : NULL));
}

bool p8_save(machine_t *m)
{
    if (!m->rom || !m->p->dirty)
        return true;
    /* Refuse to write the previous card's progress onto a different card. */
    if (!os_seek(m->rom, 0))
        return false;
    os_file_t *f = os_open(m->save, OS_WRITE);
    if (!f)
        return false;
    bool ok = os_write(f, m->p->ram + P8_DATA, P8_SAVE);
    if (!os_close(f) || !ok)
        return false;
    m->p->dirty = false;
    return true;
}

void p8_sound(machine_t *m, bool on)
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

void p8_close(machine_t *m)
{
    p8_sound(m, false);
    if (m->rom)
        os_close(m->rom);
    m->rom = NULL;
    m->p = NULL;
}

bool p8_tick(machine_t *m, uint8_t buttons)
{
    size_t n;
    if (!result(m, p8_frame(m->p, buttons, m->sound ? m->pcm : NULL, &n)))
        return false;
    if (m->sound && n && !os_replay(m->pcm, n))
        m->sound = os_voice(OS_SPEAKER);
    return true;
}

void p8_present(machine_t *m, gfx_surface_t *s)
{
    const p8_t *p = m->p;
    uint16_t palette[16];
    for (int i = 0; i < 16; i++)
        palette[i] = m->colours[p->display[i]];
    const uint8_t *src = p->ram + P8_SCREEN;
    for (int y = 0; y < 128; y++) {
        uint16_t *dest = (uint16_t *)((uint8_t *)s->pixels + (y + LCD_Y) * s->stride) + LCD_X;
        for (int x = 0; x < 128; x += 2) {
            uint8_t pair = *src++;
            dest[x] = palette[pair & 15];
            dest[x + 1] = palette[pair >> 4];
        }
    }
    gfx_surface_dirty(s, LCD_X, LCD_X + 128);
}
