#include "gb_internal.h"

/* Time is `now`, in machine cycles. What happens by itself is an event at a known cycle, and the
 * CPU's clock only compares `now` with the first of them. TIMA and the APU are brought up to `now`
 * when somebody looks at them. */

/* The bit of the divider whose falls TIMA counts, as the mask of the bits up to it. */
static const uint16_t timer_masks[4] = {0x3ff, 0x0f, 0x3f, 0xff};

static uint32_t min(uint32_t a, uint32_t b)
{
    return a < b ? a : b;
}

GB_HOT void gb_schedule(gb_t *gb)
{
    uint32_t next = min(min(gb->ppu.next, gb->timer_next), min(gb->serial_next, gb->limit_next));
    /* A transfer to OAM has something to do in every cycle. */
    if (gb->dma_on || gb->dma_wait)
        next = min(next, gb->now + 1);
    gb->next = next;
}

static void increment_tima(gb_t *gb)
{
    if (!++gb->tima)
        gb->overflow = true;
}

static bool timer_bit(const gb_t *gb)
{
    uint32_t mask = timer_masks[gb->tac & 3];
    return gb->tac & 4 && divider(gb) & (mask ^ mask >> 1);
}

/* Counts the falls since TIMA was last looked at. There is an event at every overflow, so it wraps
 * at most once, and only just now. */
GB_HOT static void timer_sync(gb_t *gb)
{
    uint32_t elapsed = gb->now - gb->tima_at;
    gb->tima_at = gb->now;
    if (!(gb->tac & 4) || !elapsed)
        return;
    uint32_t mask = timer_masks[gb->tac & 3];
    uint32_t before = (uint16_t)(divider(gb) - elapsed * 4) & mask;
    uint32_t tima = gb->tima + (before + elapsed * 4) / (mask + 1);
    gb->tima = (uint8_t)tima;
    gb->overflow |= tima > 0xff;
}

GB_HOT static void timer_schedule(gb_t *gb)
{
    if (gb->overflow) {
        gb->timer_next = gb->now + 1;
    } else if (gb->tac & 4) {
        uint32_t mask = timer_masks[gb->tac & 3];
        gb->timer_next =
            gb->now + ((mask + 1) * (256u - gb->tima) - (divider(gb) & mask)) / 4;
    } else {
        gb->timer_next = NEVER;
    }
}

/* TIMA stays 0 for the cycle in which it wraps. TMA is loaded in the next one. */
GB_HOT static void timer_event(gb_t *gb)
{
    if (gb->overflow) {
        gb->overflow = false;
        gb->tima = gb->tma;
        gb->requested |= INT_TIMER;
        gb->reload_at = gb->now;
    }
    timer_sync(gb);
    timer_schedule(gb);
}

/* A bit goes out as the divider's 8192 Hz bit falls. */
static void serial_schedule(gb_t *gb)
{
    gb->serial_next = gb->serial_bits ? gb->now + (0x200 - (divider(gb) & 0x1ff)) / 4 : NEVER;
}

static void serial_shift(gb_t *gb)
{
    if (!gb->serial_bits)
        return;
    /* No other console answers: ones come in. */
    gb->sb = (uint8_t)(gb->sb << 1 | 1);
    if (!--gb->serial_bits) {
        gb->sc &= 0x7f;
        gb->requested |= INT_SERIAL;
    }
}

/* Clearing the divider can make the bits fall that TIMA, the link port and the APU count. */
static void reset_divider(gb_t *gb)
{
    timer_sync(gb);
    gb_apu_sync(gb);
    bool timer = timer_bit(gb), serial = divider(gb) & 0x100;
    gb_apu_divider_reset(gb);
    gb->div = (uint16_t)(0 - gb->now * 4);
    if (timer)
        increment_tima(gb);
    if (serial)
        serial_shift(gb);
    timer_schedule(gb);
    serial_schedule(gb);
}

static uint8_t dma_read(const gb_t *gb, uint16_t addr)
{
    if (addr < 0x8000)
        return gb->link.rom[addr >> 14][addr & 0x3fff];
    if (addr < 0xa000)
        return gb->vram[vram_index(addr)];
    if (addr < 0xc000)
        return gb_cart_read(gb, addr);
    return gb->wram[wram_index(addr)];
}

/* A transfer starts in the second cycle after the write, the one before it goes on until then, and
 * a byte is copied each cycle. */
static void dma_event(gb_t *gb)
{
    if (gb->dma_wait && !--gb->dma_wait) {
        gb->dma_on = true;
        gb->dma_page = gb->dma_start_page;
        gb->dma_index = 0;
    }
    if (!gb->dma_on)
        return;
    if (gb->dma_index == sizeof gb->oam) {
        gb->dma_on = false;
        return;
    }
    gb->oam[gb->dma_index] = dma_read(gb, (uint16_t)(gb->dma_page << 8 | gb->dma_index));
    gb->dma_index++;
}

GB_HOT void gb_events(gb_t *gb)
{
    if (gb->timer_next <= gb->now)
        timer_event(gb);
    if (gb->ppu.next <= gb->now)
        gb_ppu_events(gb);
    if (gb->serial_next <= gb->now) {
        serial_shift(gb);
        serial_schedule(gb);
    }
    if (gb->dma_on || gb->dma_wait)
        dma_event(gb);
    if (gb->limit_next <= gb->now) {
        gb->stop = 1;
        gb->limit_next = gb->now < 2 * GB_FRAME_CYCLES ? 2 * GB_FRAME_CYCLES : NEVER;
    }
    gb_schedule(gb);
    attend(gb);
}

/* The four lines P1 reads, set where a selected button is held. */
static uint8_t p1_lines(const gb_t *gb)
{
    uint8_t lines = 0;
    if (!(gb->p1 & 0x10))
        lines |= gb->buttons & 0x0f;
    if (!(gb->p1 & 0x20))
        lines |= gb->buttons >> 4;
    return lines;
}

static uint8_t read_register(gb_t *gb, uint16_t addr)
{
    if (addr >= 0xff10 && addr <= 0xff3f)
        return gb_apu_read(gb, addr);
    if (addr >= 0xff40 && addr <= 0xff4b)
        return gb_ppu_read(gb, addr);
    switch (addr & 0xff) {
    case 0x00:
        return (uint8_t)(0xc0 | gb->p1 | (~p1_lines(gb) & 0x0f));
    case 0x01:
        return gb->sb;
    case 0x02:
        return gb->sc | 0x7e;
    case 0x04:
        return (uint8_t)(divider(gb) >> 8);
    case 0x05:
        timer_sync(gb);
        return gb->tima;
    case 0x06:
        return gb->tma;
    case 0x07:
        return gb->tac | 0xf8;
    case 0x0f:
        return gb->requested | 0xe0;
    case 0xff:
        return gb->enabled;
    default:
        return 0xff;
    }
}

/* All but ROM and work RAM. */
GB_HOT uint8_t gb_read_slow(gb_t *gb, uint16_t addr)
{
    if (addr >= 0xff80 && addr != 0xffff)
        return gb->hram[addr - 0xff80];
    if (addr < 0xa000)
        return gb->ppu.blocked & VRAM_READ ? 0xff : gb->vram[vram_index(addr)];
    if (addr < 0xc000) {
        if (LIKELY(gb->mapper.ram_plain))
            return gb->link.ram[gb->mapper.ram_at + (addr & 0x1fff)];
        return gb_cart_read(gb, addr);
    }
    if (addr < 0xfe00)
        return gb->wram[wram_index(addr)];
    if (addr < 0xfea0)
        return gb->dma_on || gb->ppu.blocked & OAM_READ ? 0xff : gb->oam[addr & 0xff];
    if (addr < 0xff00)
        return 0;
    return read_register(gb, addr);
}

static void write_register(gb_t *gb, uint16_t addr, uint8_t value)
{
    if (addr >= 0xff10 && addr <= 0xff3f) {
        gb_apu_write(gb, addr, value);
        return;
    }
    if (addr == 0xff46) {
        gb->dma_start_page = value;
        gb->dma_wait = 2;
        gb->ppu.dma = value;
        gb_schedule(gb);
        return;
    }
    if (addr >= 0xff40 && addr <= 0xff4b) {
        gb_ppu_write(gb, addr, value);
        attend(gb);
        return;
    }
    switch (addr & 0xff) {
    case 0x00:
        gb->p1 = value & 0x30;
        break;
    case 0x01:
        gb->sb = value;
        break;
    case 0x02:
        gb->sc = value;
        /* Sending on its own clock. */
        if ((value & 0x81) == 0x81) {
            if (gb->link.host.serial)
                gb->link.host.serial(gb->link.host.user, gb->sb);
            gb->serial_bits = 8;
            serial_schedule(gb);
        }
        break;
    case 0x04:
        reset_divider(gb);
        break;
    case 0x05:
        /* Ignored in the cycle TMA is loaded. Cancels a load that is due. */
        if (gb->reload_at != gb->now) {
            timer_sync(gb);
            gb->tima = value;
            gb->overflow = false;
            timer_schedule(gb);
        }
        break;
    case 0x06:
        gb->tma = value;
        if (gb->reload_at == gb->now) {
            gb->tima = value;
            timer_schedule(gb);
        }
        break;
    case 0x07: {
        /* Choosing another bit or turning TIMA off can count a fall too. */
        timer_sync(gb);
        bool before = timer_bit(gb);
        gb->tac = value & 7;
        if (before && !timer_bit(gb))
            increment_tima(gb);
        timer_schedule(gb);
        break;
    }
    case 0x0f:
        gb->requested = value & INT_ALL;
        break;
    case 0xff:
        gb->enabled = value;
        break;
    default:
        return;
    }
    gb_schedule(gb);
    attend(gb);
}

GB_HOT void gb_write_slow(gb_t *gb, uint16_t addr, uint8_t value)
{
    if (addr >= 0xff80 && addr != 0xffff) {
        gb->hram[addr - 0xff80] = value;
    } else if (addr < 0x8000) {
        gb_mapper_write(gb, addr, value);
    } else if (addr < 0xa000) {
        if (!(gb->ppu.blocked & VRAM_WRITE))
            gb->vram[vram_index(addr)] = value;
    } else if (addr < 0xc000) {
        if (LIKELY(gb->mapper.ram_plain))
            gb->link.ram[gb->mapper.ram_at + (addr & 0x1fff)] = value;
        else
            gb_cart_write(gb, addr, value);
    } else if (addr < 0xfe00) {
        gb->wram[wram_index(addr)] = value;
    } else if (addr < 0xfea0) {
        if (!gb->dma_on && !(gb->ppu.blocked & OAM_WRITE))
            gb->oam[addr & 0xff] = value;
    } else if (addr >= 0xff00) {
        write_register(gb, addr, value);
    }
}

gb_error_t gb_init(gb_t *gb, const gb_host_t *host, uint32_t rom_size, uint8_t *ram,
                   uint32_t ram_size, uint32_t rate)
{
    memset(gb, 0, sizeof *gb);
    gb->link.host = *host;
    gb->link.ram = ram;
    gb_error_t error = GB_OK;
    gb_cart_t cart = {0};
    if (rom_size < 2 * GB_BANK || rom_size % GB_BANK)
        error = GB_NOT_ROM;
    else if (!(gb->link.rom[0] = host->bank(host->user, 0, 0)))
        error = GB_NO_BANK;
    else
        error = gb_cart(gb->link.rom[0], rom_size, &cart);
    if (!error && cart.ram && (!ram || ram_size < cart.ram))
        error = GB_BAD_RAM;
    if (!error && (rate < GB_RATE_MIN || rate > GB_RATE_MAX))
        error = GB_BAD_RATE;
    if (!error && !gb_mapper_init(gb, &cart, rom_size))
        error = GB_NO_BANK;
    gb->error = (uint8_t)error;
    if (error)
        return error;

    gb->requested = INT_VBLANK;
    gb->div = 0xabc8;
    gb->sc = 0x7e;
    gb->p1 = 0xcf;
    gb->timer_next = gb->serial_next = gb->limit_next = gb->reload_at = NEVER;
    gb_cpu_init(gb);
    gb_ppu_init(gb);
    gb_apu_init(gb, rate);
    gb_schedule(gb);
    return GB_OK;
}

/* Starts `now` over, so that it never wraps. */
static void rebase(gb_t *gb)
{
    uint32_t now = gb->now;
    uint32_t *times[] = {&gb->ppu.next, &gb->timer_next, &gb->serial_next};
    for (size_t i = 0; i < sizeof times / sizeof *times; i++)
        if (*times[i] != NEVER)
            *times[i] -= now;
    gb_clock_sync(gb);
    timer_sync(gb);
    gb->div = divider(gb);
    gb->ppu.line_at -= now; /* Below 0 inside a line, which the dots work out right from. */
    gb->mapper.at = gb->tima_at = gb->apu.at = gb->now = 0;
    gb->reload_at = NEVER;
}

uint32_t gb_run_frame(gb_t *gb, uint8_t buttons, int16_t *pcm, uint32_t room)
{
    if (gb->error)
        return 0;
    rebase(gb);
    uint8_t before = p1_lines(gb);
    gb->buttons = buttons;
    /* A selected line that goes low requests the interrupt. */
    if (p1_lines(gb) & ~before)
        gb->requested |= INT_JOYPAD;
    gb->link.pcm = pcm;
    gb->pcm_room = pcm ? room : 0;
    gb->pcm_count = 0;
    gb->limit_next = GB_FRAME_CYCLES;
    gb->frame_done = false;
    gb_schedule(gb);
    attend(gb);
    for (;;) {
        gb->stop = 0;
        gb_cpu_run(gb);
        /* With the screen off a frame is over after its time, else at the vertical blank, unless
         * the game keeps switching the screen off and on. */
        if (gb->frame_done || gb->error || gb->now >= 2 * GB_FRAME_CYCLES ||
            (gb->now >= GB_FRAME_CYCLES && !(gb->ppu.lcdc & 0x80)))
            break;
    }
    gb_apu_sync(gb);
    gb->link.pcm = NULL;
    return gb->pcm_count;
}

uint8_t gb_peek(const gb_t *gb, uint16_t addr)
{
    if (addr < 0x8000)
        return gb->link.rom[addr >> 14][addr & 0x3fff];
    if (addr >= 0xa000 && addr < 0xc000)
        return gb_cart_read(gb, addr);
    if (addr >= 0xc000 && addr < 0xfe00)
        return gb->wram[wram_index(addr)];
    if (addr >= 0xff80 && addr != 0xffff)
        return gb->hram[addr - 0xff80];
    return 0xff;
}
