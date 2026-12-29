#pragma once

#include <string.h>

#include "gb/gb.h"

/* What runs for every instruction, line or sample. A build can put it in RAM:
 * -DGB_HOT='__attribute__((section(".iram1.gb")))' */
#ifndef GB_HOT
#define GB_HOT
#endif

#define LIKELY(x)   __builtin_expect(!!(x), 1)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)

#define NEVER    UINT32_MAX
#define CYCLE_HZ (1u << 20)

/* Interrupts, as bits of IF and IE. */
enum { INT_VBLANK = 1, INT_STAT = 2, INT_TIMER = 4, INT_SERIAL = 8, INT_JOYPAD = 16, INT_ALL = 31 };

/* What of VRAM and OAM is out of the CPU's reach. */
enum { OAM_READ = 1, OAM_WRITE = 2, VRAM_READ = 4, VRAM_WRITE = 8 };

/* gb.c */
void gb_events(gb_t *gb);
void gb_schedule(gb_t *gb);
uint8_t gb_read_slow(gb_t *gb, uint16_t addr);
void gb_write_slow(gb_t *gb, uint16_t addr, uint8_t value);
void gb_speed_switch(gb_t *gb);
void gb_hblank_dma(gb_t *gb);
void gb_cpu_wait(gb_t *gb);

/* cpu.c */
void gb_cpu_init(gb_t *gb);
void gb_cpu_run(gb_t *gb);

/* ppu.c */
void gb_ppu_init(gb_t *gb);
void gb_ppu_events(gb_t *gb);
uint8_t gb_ppu_read(const gb_t *gb, uint16_t addr);
void gb_ppu_write(gb_t *gb, uint16_t addr, uint8_t value);

/* apu.c */
void gb_apu_init(gb_t *gb, uint32_t rate);
void gb_apu_sync(gb_t *gb);
void gb_apu_divider_reset(gb_t *gb);
uint8_t gb_apu_read(gb_t *gb, uint16_t addr);
void gb_apu_write(gb_t *gb, uint16_t addr, uint8_t value);

/* cart.c */
bool gb_mapper_init(gb_t *gb, const gb_cart_t *cart, uint32_t rom_size);
void gb_mapper_write(gb_t *gb, uint16_t addr, uint8_t value);
uint8_t gb_cart_read(const gb_t *gb, uint16_t addr);
void gb_cart_write(gb_t *gb, uint16_t addr, uint8_t value);
void gb_clock_sync(gb_t *gb);

/* The 16-bit divider that the timer, the link port and the APU count by. */
static inline uint16_t divider(const gb_t *gb)
{
    return (uint16_t)(gb->div + gb->now * (gb->cycle == 1 ? 4 : 2));
}

/* The CPU looks at interrupts and its rare states only when this says so. */
static inline void attend(gb_t *gb)
{
    gb->attention = gb->halted || gb->halt_bug || gb->locked || gb->ime_next ||
                    (gb->ime && (gb->requested & gb->enabled & INT_ALL));
}

/* Bit 13 is ignored in the E000-FDFF echo. */
static inline uint8_t *work_byte(const gb_t *gb, uint16_t addr)
{
    return gb->link.work[addr >> 12 & 1] + (addr & 0xfff);
}

/* One machine cycle of everything but the CPU. */
static inline void tick(gb_t *gb)
{
    gb->now += gb->cycle;
    if (UNLIKELY(gb->now >= gb->next))
        gb_events(gb);
}

static inline uint8_t bus_read(gb_t *gb, uint16_t addr)
{
    if (addr < 0x8000)
        return gb->link.rom[addr >> 14][addr & 0x3fff];
    if ((addr & 0xe000) == 0xc000)
        return *work_byte(gb, addr);
    return gb_read_slow(gb, addr);
}

static inline void bus_write(gb_t *gb, uint16_t addr, uint8_t value)
{
    if ((addr & 0xe000) == 0xc000)
        *work_byte(gb, addr) = value;
    else
        gb_write_slow(gb, addr, value);
}
