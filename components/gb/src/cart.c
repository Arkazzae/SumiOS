#include "gb_internal.h"

/* Seconds, minutes, hours, days, and the control register: the days' ninth bit, halt (6) and the
 * days' overflow (7). */
enum { SECONDS, MINUTES, HOURS, DAYS, CONTROL };
enum { HALT = 0x40, OVERFLOW = 0x80 };

/* The bits that exist. */
static const uint8_t clock_masks[5] = {0x3f, 0x3f, 0x1f, 0xff, 0xc1};

gb_error_t gb_cart(const uint8_t *header, uint32_t rom_size, gb_cart_t *cart)
{
    static const uint8_t rams[6] = {0, 0, 1, 4, 16, 8}; /* Banks of 8 KiB. */
    memset(cart, 0, sizeof *cart);
    if (rom_size < 2 * GB_BANK || rom_size % GB_BANK)
        return GB_NOT_ROM;
    uint8_t type = header[0x147], ram = header[0x149];
    switch (type) {
    case 0x00:
    case 0x08:
    case 0x09:
        break;
    case 0x01:
    case 0x02:
    case 0x03:
        cart->mbc = 1;
        break;
    case 0x05:
    case 0x06:
        cart->mbc = 2;
        break;
    case 0x0f:
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
        cart->mbc = 3;
        break;
    case 0x19:
    case 0x1a:
    case 0x1b:
    case 0x1c:
    case 0x1d:
    case 0x1e:
        cart->mbc = 5;
        break;
    default:
        return GB_BAD_MAPPER;
    }
    cart->battery = type == 0x03 || type == 0x06 || type == 0x09 || type == 0x0f || type == 0x10 ||
                    type == 0x13 || type == 0x1b || type == 0x1e;
    cart->clock = type == 0x0f || type == 0x10;
    cart->motor = type >= 0x1c;
    /* An MBC2 has 512 half bytes inside. Type 0 is ROM alone, whatever the next byte says. */
    if (cart->mbc == 2)
        cart->ram = 512;
    else if (type && ram < sizeof rams)
        cart->ram = rams[ram] * 0x2000u;
    cart->color = (header[0x143] & 0x80) != 0;
    return GB_OK;
}

/* Asks for a bank when a slot changes to another. */
static bool page_rom(gb_t *gb, int slot, uint32_t bank)
{
    bank %= gb->mapper.banks;
    if (bank == gb->mapper.bank[slot])
        return true;
    const uint8_t *rom = gb->link.host.bank(gb->link.host.user, slot, bank);
    if (!rom) {
        gb->error = GB_NO_BANK;
        gb->stop = 1;
        return false;
    }
    gb->link.rom[slot] = rom;
    gb->mapper.bank[slot] = bank;
    return true;
}

/* Works the banks out from the registers. */
static bool page(gb_t *gb)
{
    gb_mapper_t *m = &gb->mapper;
    uint32_t low = 0, high = m->rom_reg, ram = 0;
    switch (m->mbc) {
    case 1:
        high = (uint32_t)m->high << 5 | (high ? high : 1);
        low = m->mode ? (uint32_t)m->high << 5 : 0;
        ram = m->mode ? m->high : 0;
        break;
    case 2:
    case 3:
        high = high ? high : 1;
        ram = m->ram_reg;
        break;
    case 5:
        ram = m->ram_reg;
        break;
    default:
        high = 1;
        break;
    }
    m->ram_plain = m->ram_on && m->mbc != 2 && m->ram_size &&
                   !(m->mbc == 3 && m->ram_reg >= 0x08 && m->ram_reg <= 0x0c);
    m->ram_at = m->ram_plain ? ram * 0x2000 % m->ram_size : 0;
    return page_rom(gb, 0, low) && page_rom(gb, 1, high);
}

bool gb_mapper_init(gb_t *gb, const gb_cart_t *cart, uint32_t rom_size)
{
    gb_mapper_t *m = &gb->mapper;
    m->banks = rom_size / GB_BANK;
    m->ram_size = cart->ram;
    m->mbc = cart->mbc;
    m->clock = cart->clock;
    m->motor = cart->motor;
    m->rom_reg = 1;
    m->ram_on = !m->mbc && m->ram_size; /* Without a controller nothing can switch it. */
    m->bank[1] = NEVER;
    return page(gb);
}

static bool enables(uint8_t value)
{
    return (value & 0x0f) == 0x0a;
}

void gb_mapper_write(gb_t *gb, uint16_t addr, uint8_t value)
{
    gb_mapper_t *m = &gb->mapper;
    int area = addr >> 13;
    switch (m->mbc) {
    case 0:
        return;
    case 1:
        if (area == 0)
            m->ram_on = enables(value);
        else if (area == 1)
            m->rom_reg = value & 0x1f;
        else if (area == 2)
            m->high = value & 3;
        else
            m->mode = value & 1;
        break;
    case 2:
        /* Bit 8 of the address picks the register. */
        if (area >= 2)
            return;
        if (addr & 0x100)
            m->rom_reg = value & 0x0f;
        else
            m->ram_on = enables(value);
        break;
    case 3:
        if (area == 0) {
            m->ram_on = enables(value);
        } else if (area == 1) {
            m->rom_reg = value;
        } else if (area == 2) {
            m->ram_reg = value;
        } else {
            /* 0 and then 1 copies the time to where the game reads it. */
            if (m->clock && !m->latch && value == 1) {
                gb_clock_sync(gb);
                memcpy(m->latched, m->regs, sizeof m->latched);
            }
            m->latch = value;
            return;
        }
        break;
    default:
        if (area == 0)
            m->ram_on = enables(value);
        else if (addr < 0x3000)
            m->rom_reg = (m->rom_reg & 0x100) | value;
        else if (area == 1)
            m->rom_reg = (uint16_t)((m->rom_reg & 0xff) | (value & 1) << 8);
        else if (area == 2)
            m->ram_reg = value & (m->motor ? 0x07 : 0x0f);
        else
            return;
        break;
    }
    page(gb);
}

static bool clock_selected(const gb_mapper_t *m)
{
    return m->mbc == 3 && m->ram_reg >= 0x08 && m->ram_reg <= 0x0c;
}

/* A000-BFFF whatever is there: RAM, the half bytes of an MBC2, the clock or nothing. */
uint8_t gb_cart_read(const gb_t *gb, uint16_t addr)
{
    const gb_mapper_t *m = &gb->mapper;
    if (m->ram_plain)
        return gb->link.ram[m->ram_at + (addr & 0x1fff)];
    if (!m->ram_on)
        return 0xff;
    if (clock_selected(m))
        return m->clock ? m->latched[m->ram_reg - 8] : 0xff;
    return m->mbc == 2 ? gb->link.ram[addr & 0x1ff] | 0xf0 : 0xff;
}

void gb_cart_write(gb_t *gb, uint16_t addr, uint8_t value)
{
    gb_mapper_t *m = &gb->mapper;
    if (m->ram_plain) {
        gb->link.ram[m->ram_at + (addr & 0x1fff)] = value;
    } else if (m->ram_on && m->mbc == 2) {
        gb->link.ram[addr & 0x1ff] = value & 0x0f;
    } else if (m->ram_on && m->clock && clock_selected(m)) {
        gb_clock_sync(gb);
        int i = m->ram_reg - 8;
        m->regs[i] = value & clock_masks[i];
        /* Writing the seconds starts the second over. */
        if (i == SECONDS)
            m->sub = 0;
    }
}

/* Past 511 days the counter wraps and the overflow stays until the game clears it. */
static void set_days(gb_mapper_t *m, uint32_t days)
{
    if (days > 511)
        m->regs[CONTROL] |= OVERFLOW;
    m->regs[DAYS] = (uint8_t)days;
    m->regs[CONTROL] = (uint8_t)((m->regs[CONTROL] & 0xfe) | (days >> 8 & 1));
}

static uint32_t get_days(const gb_mapper_t *m)
{
    return m->regs[DAYS] | (m->regs[CONTROL] & 1u) << 8;
}

/* A counter carries only from its last proper value. From past it, it runs to the top of its bits
 * and wraps without a carry. */
static void clock_tick(gb_mapper_t *m)
{
    static const uint8_t last[3] = {59, 59, 23};
    for (int i = SECONDS; i <= HOURS; i++) {
        if (m->regs[i] != last[i]) {
            m->regs[i] = (m->regs[i] + 1) & clock_masks[i];
            return;
        }
        m->regs[i] = 0;
    }
    set_days(m, get_days(m) + 1);
}

void gb_clock_pass(gb_t *gb, uint32_t seconds)
{
    gb_mapper_t *m = &gb->mapper;
    if (!m->clock || m->regs[CONTROL] & HALT)
        return;
    /* A game can write 28:63:60. That ticks one by one until it wraps, the rest is arithmetic. */
    for (; seconds && (m->regs[SECONDS] > 59 || m->regs[MINUTES] > 59 || m->regs[HOURS] > 23);
         seconds--)
        clock_tick(m);
    if (!seconds)
        return;
    uint32_t days = get_days(m) + seconds / 86400;
    uint32_t time = m->regs[HOURS] * 3600u + m->regs[MINUTES] * 60u + m->regs[SECONDS] +
                    seconds % 86400;
    if (time >= 86400) {
        time -= 86400;
        days++;
    }
    m->regs[HOURS] = (uint8_t)(time / 3600);
    m->regs[MINUTES] = (uint8_t)(time / 60 % 60);
    m->regs[SECONDS] = (uint8_t)(time % 60);
    set_days(m, days);
}

/* Brings the clock up to the CPU's cycle. */
void gb_clock_sync(gb_t *gb)
{
    gb_mapper_t *m = &gb->mapper;
    uint32_t elapsed = gb->now / 2 - m->at;
    m->at = gb->now / 2;
    if (!m->clock || m->regs[CONTROL] & HALT)
        return;
    m->sub += elapsed;
    if (m->sub >= CYCLE_HZ) {
        uint32_t seconds = m->sub / CYCLE_HZ;
        m->sub %= CYCLE_HZ;
        gb_clock_pass(gb, seconds);
    }
}

void gb_clock_save(gb_t *gb, uint64_t unix_time, uint8_t out[GB_CLOCK_SAVE])
{
    gb_clock_sync(gb);
    memset(out, 0, GB_CLOCK_SAVE);
    for (int i = 0; i < 5; i++) {
        out[i * 4] = gb->mapper.regs[i];
        out[20 + i * 4] = gb->mapper.latched[i];
    }
    for (int i = 0; i < 8; i++, unix_time >>= 8)
        out[40 + i] = (uint8_t)unix_time;
}

bool gb_clock_load(gb_t *gb, const uint8_t *data, size_t size, uint64_t unix_time)
{
    gb_mapper_t *m = &gb->mapper;
    if (!m->clock || (size != GB_CLOCK_SAVE && size != GB_CLOCK_SAVE - 4))
        return false;
    for (int i = 0; i < 5; i++) {
        m->regs[i] = data[i * 4] & clock_masks[i];
        m->latched[i] = data[20 + i * 4] & clock_masks[i];
    }
    uint64_t saved = 0;
    for (size_t i = size; i-- > 40;)
        saved = saved << 8 | data[i];
    uint64_t away = unix_time > saved ? unix_time - saved : 0;
    gb_clock_pass(gb, away > UINT32_MAX ? UINT32_MAX : (uint32_t)away);
    return true;
}
