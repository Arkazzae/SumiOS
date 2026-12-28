#include "gb_internal.h"

/* Time is `now`, in pairs of dots. A CPU cycle takes two pairs, one at CGB double speed.
 * What happens by itself is an event at a known cycle, and the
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
        next = min(next, gb->now + gb->cycle);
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
    if (!(gb->tac & 4) || !elapsed || gb->speed_wait)
        return;
    uint32_t clocks = elapsed * (gb->cycle == 1 ? 4 : 2);
    uint32_t mask = timer_masks[gb->tac & 3];
    uint32_t before = (uint16_t)(divider(gb) - clocks) & mask;
    uint32_t tima = gb->tima + (before + clocks) / (mask + 1);
    gb->tima = (uint8_t)tima;
    gb->overflow |= tima > 0xff;
}

GB_HOT static void timer_schedule(gb_t *gb)
{
    if (gb->overflow) {
        gb->timer_next = gb->now + gb->cycle;
    } else if (gb->tac & 4) {
        uint32_t mask = timer_masks[gb->tac & 3];
        gb->timer_next =
            gb->now + ((mask + 1) * (256u - gb->tima) - (divider(gb) & mask)) / 4 * gb->cycle;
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

/* CGB fast serial uses 16 clocks per bit instead of 512. */
static uint32_t serial_period(const gb_t *gb)
{
    return gb->link.host.color && (gb->sc & 2) ? 16 : 512;
}

static void serial_schedule(gb_t *gb)
{
    uint32_t period = serial_period(gb);
    gb->serial_next = gb->serial_bits
        ? gb->now + (period - (divider(gb) & (period - 1))) / 4 * gb->cycle : NEVER;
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
    bool timer = timer_bit(gb), serial = divider(gb) & (serial_period(gb) / 2);
    gb_apu_divider_reset(gb);
    gb->div = (uint16_t)(0 - gb->now * (gb->cycle == 1 ? 4 : 2));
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
        return gb->link.video[addr & 0x1fff];
    if (addr < 0xc000)
        return gb_cart_read(gb, addr);
    return *work_byte(gb, addr);
}

/* Each burst transfers one aligned block through the currently selected banks.
 * A transfer never goes through CPU register reads or writes. */
static void vram_burst(gb_t *gb)
{
    uint16_t src = gb->hdma_source;
    uint8_t *dest = gb->link.video + gb->hdma_dest;
    for (int i = 0; i < 16; ++i)
        dest[i] = dma_read(gb, src + i);
    gb->hdma_source += 16;
    gb->hdma_dest = (gb->hdma_dest + 16) & 0x1fff;
    gb->hold += 16; /* 32 dots even when the CPU runs at double speed. */
    if (gb->hdma) {
        gb->hdma--;
    } else {
        gb->hdma = 0xff;
        gb->general_dma = false;
    }
}

void gb_hblank_dma(gb_t *gb)
{
    if (!(gb->hdma & 0x80) && !gb->general_dma && !gb->halted)
        vram_burst(gb);
}

void gb_speed_switch(gb_t *gb)
{
    reset_divider(gb);
    gb->prepare_speed = false;
    gb->speed_wait = 2050;
    gb->serial_next = gb->timer_next = NEVER;
    gb_schedule(gb);
}

/* Stop fetching during a clock change or DMA, but keep the LCD running. A
 * frame boundary may split a long transfer or the wait after STOP. */
void gb_cpu_wait(gb_t *gb)
{
    while (!gb->stop && (gb->hold || gb->speed_wait)) {
        tick(gb);
        if (gb->hold) {
            gb->hold -= gb->cycle;
            if (!gb->hold && gb->general_dma)
                vram_burst(gb);
        } else if (!--gb->speed_wait) {
            gb_apu_sync(gb);
            gb->apu.div = (uint16_t)(0 - gb->apu.at * 4);
            gb->cycle = 3 - gb->cycle;
            gb->div = (uint16_t)(0 - gb->now * (gb->cycle == 1 ? 4 : 2));
            gb->tima_at = gb->now;
            timer_schedule(gb);
            serial_schedule(gb);
            gb_schedule(gb);
        }
    }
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
        gb->limit_next = gb->now < 4 * GB_FRAME_CYCLES ? 4 * GB_FRAME_CYCLES : NEVER;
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

static uint8_t color_read(gb_t *gb, uint16_t addr)
{
    unsigned side = (addr >> 1) & 1;
    switch (addr & 0xff) {
    case 0x4d: return 0x7e | (gb->cycle == 1 ? 0x80 : 0) | gb->prepare_speed;
    case 0x4f: return 0xfe | gb->vbk;
    case 0x55: return gb->hdma;
    case 0x56: return 0x3e | gb->link.host.color->infrared;
    case 0x68:
    case 0x6a: return 0x40 | gb->palette_index[side];
    case 0x69:
    case 0x6b:
        if (gb->ppu.mode != 3)
            return gb->link.host.color->palette[64 * side + (gb->palette_index[side] & 63)];
        break;
    case 0x6c: return 0xfe | gb->opri;
    case 0x70: return 0xf8 | gb->svbk;
    case 0x72:
    case 0x73:
    case 0x74: return gb->link.host.color->scratch[addr - 0xff72];
    case 0x75: return 0x8f | gb->link.host.color->scratch[3];
    case 0x76:
    case 0x77: return gb_apu_read(gb, addr);
    }
    return 0xff;
}

static void color_write(gb_t *gb, uint16_t addr, uint8_t value)
{
    gb_color_t *c = gb->link.host.color;
    unsigned side = (addr >> 1) & 1;
    switch (addr & 0xff) {
    case 0x4d:
        gb->prepare_speed = value & 1;
        break;
    case 0x4f:
        gb->vbk = value & 1;
        gb->link.video = gb->vbk ? c->vram : gb->vram;
        break;
    case 0x51:
        gb->hdma_source = (value << 8) | (gb->hdma_source & 0xf0);
        break;
    case 0x52:
        gb->hdma_source = (gb->hdma_source & 0xff00) | (value & 0xf0);
        break;
    case 0x53:
        gb->hdma_dest = ((value & 0x1f) << 8) | (gb->hdma_dest & 0xf0);
        break;
    case 0x54:
        gb->hdma_dest = (gb->hdma_dest & 0x1f00) | (value & 0xf0);
        break;
    case 0x55:
        if (!(gb->hdma & 0x80) && !(value & 0x80)) {
            gb->hdma = value | 0x80; /* Cancelling also writes the count. */
            break;
        }
        gb->hdma = value & 0x7f;
        /* Starting in mode 0 (including LCD off) copies the first block now. */
        gb->general_dma = !(value & 0x80);
        if (gb->general_dma || gb->ppu.mode == 0)
            vram_burst(gb);
        break;
    case 0x56:
        c->infrared = value & 0xc1;
        break;
    case 0x68:
    case 0x6a:
        gb->palette_index[side] = value & 0xbf;
        break;
    case 0x69:
    case 0x6b: {
        uint8_t i = gb->palette_index[side];
        if (gb->ppu.mode != 3) {
            c->palette[64 * side + (i & 63)] = value;
            c->palette_dirty = true;
        }
        /* Auto-increment happens even on a write blocked by mode 3. */
        if (i & 0x80)
            gb->palette_index[side] = 0x80 | ((i + 1) & 63);
        break;
    }
    case 0x6c:
        gb->opri = value & 1;
        break;
    case 0x70:
        gb->svbk = (value & 7) ? value & 7 : 1;
        gb->link.work[1] = gb->svbk < 2 ? gb->wram + 0x1000 : c->wram[gb->svbk - 2];
        break;
    case 0x72:
    case 0x73:
    case 0x74:
        c->scratch[addr - 0xff72] = value;
        break;
    case 0x75:
        c->scratch[3] = value & 0x70;
        break;
    }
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
        return gb->sc | (gb->link.host.color ? 0x7c : 0x7e);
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
        return gb->link.host.color ? color_read(gb, addr) : 0xff;
    }
}

/* All but ROM and work RAM. */
GB_HOT uint8_t gb_read_slow(gb_t *gb, uint16_t addr)
{
    if (addr >= 0xff80 && addr != 0xffff)
        return gb->hram[addr - 0xff80];
    if (addr < 0xa000)
        return gb->ppu.blocked & VRAM_READ ? 0xff : gb->link.video[addr & 0x1fff];
    if (addr < 0xc000) {
        if (LIKELY(gb->mapper.ram_plain))
            return gb->link.ram[gb->mapper.ram_at + (addr & 0x1fff)];
        return gb_cart_read(gb, addr);
    }
    if (addr < 0xfe00)
        return *work_byte(gb, addr);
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
        } else {
            gb->serial_bits = 0;
            gb->serial_next = NEVER;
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
        if (gb->link.host.color)
            color_write(gb, addr, value);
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
            gb->link.video[addr & 0x1fff] = value;
    } else if (addr < 0xc000) {
        if (LIKELY(gb->mapper.ram_plain))
            gb->link.ram[gb->mapper.ram_at + (addr & 0x1fff)] = value;
        else
            gb_cart_write(gb, addr, value);
    } else if (addr < 0xfe00) {
        *work_byte(gb, addr) = value;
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
    if (!error && !host->color && gb->link.rom[0][0x143] == 0xc0)
        error = GB_COLOR_ONLY;
    if (!error && (rate < GB_RATE_MIN || rate > GB_RATE_MAX))
        error = GB_BAD_RATE;
    if (!error && !gb_mapper_init(gb, &cart, rom_size))
        error = GB_NO_BANK;
    gb->error = (uint8_t)error;
    if (error)
        return error;

    if (!cart.color)
        gb->link.host.color = NULL;
    if (gb->link.host.color) {
        memset(host->color, 0, sizeof *host->color);
        memset(host->color->palette, 0xff, 64);
        host->color->palette_dirty = true;
        gb->svbk = 1;
    }
    gb->link.work[0] = gb->wram;
    gb->link.work[1] = gb->wram + 0x1000;
    gb->link.video = gb->vram;
    gb->hdma = 0xff;
    gb->cycle = 2;
    gb->requested = INT_VBLANK;
    gb->div = gb->link.host.color ? 0x1ea0 : 0xabc8;
    gb->sc = gb->link.host.color ? 0x7c : 0x7e;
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
    /* Keep an unmatched half-cycle when a double-speed instruction straddles VBlank. */
    uint32_t now = gb->now & ~1u;
    uint32_t *times[] = {&gb->ppu.next, &gb->timer_next, &gb->serial_next};
    for (size_t i = 0; i < sizeof times / sizeof *times; i++)
        if (*times[i] != NEVER)
            *times[i] -= now;
    gb_clock_sync(gb);
    timer_sync(gb);
    gb->div = (uint16_t)(gb->div + now * (gb->cycle == 1 ? 4 : 2));
    gb->apu.div = (uint16_t)(gb->apu.div + gb->apu.at * 4);
    gb->ppu.line_at -= now; /* Below 0 inside a line, which the dots work out right from. */
    gb->mapper.at = gb->apu.at = 0;
    gb->now -= now;
    gb->tima_at = gb->now;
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
    gb->limit_next = 2 * GB_FRAME_CYCLES;
    gb->frame_done = false;
    gb_schedule(gb);
    attend(gb);
    for (;;) {
        gb->stop = 0;
        gb_cpu_run(gb);
        /* With the screen off a frame is over after its time, else at the vertical blank, unless
         * the game keeps switching the screen off and on. */
        if (gb->frame_done || gb->error || gb->now >= 4 * GB_FRAME_CYCLES ||
            (gb->now >= 2 * GB_FRAME_CYCLES && !(gb->ppu.lcdc & 0x80)))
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
        return *work_byte(gb, addr);
    if (addr >= 0xff80 && addr != 0xffff)
        return gb->hram[addr - 0xff80];
    return 0xff;
}
