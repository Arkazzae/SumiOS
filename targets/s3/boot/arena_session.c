/* QEMU only. s3_arena_take and s3_arena_give (arena.h) in the packaged board,
 * with the real owners of what the arena lies over. The keyboard hook runs on
 * the scheduler's stack, so the takes are made here: one call a poll while the
 * answer is WAIT, so that the product's loop gives the tasks their turns. From
 * READY to the give the hook does not return, as the home screen draws through
 * memory under the arena; a small loop here stands for the runtime's.
 *
 * At the end a large app (tests/device/large_app) is opened and closed with
 * keys alone, so the product's own loop does all of it. Then it stays open and
 * goes on as its other table and back, with os_become. Both put data into
 * vacant pages of flash, with and without the arena. */
#include <stdlib.h>
#include <string.h>
#include "app.h"
#include "arena.h"
#include "bus.h"
#include "card/apps.h"
#include "desktop.h"
#include "guard.h"
#include "gfx/color.h"
#include "i2s.h"
#include "keys.h"
#include "pcm.h"
#include "playback.h"
#include "player/machine.h"
#include "ram_plan.h"
#include "show.h"
#include "speaker.h"
#include "voice.h"
#include "preferences.h"
#include "svc/net.h"
#include "svc/room.h"
#include "svc/system.h"
#include "svc/tasks.h"
#include "update/official.h"
#include "large_pin.h"
#include "../../../tests/device/large_app/pattern.h"
#include "wifi/system.h"
#include "vpn/vpn.h"
#include "freertos/task.h"
#include "sumios/app.h"
#include "sumios/system.h"
#include "uart.h"

extern unsigned s3_ticks_us;
unsigned s3_test_blocks(void);
unsigned s3_test_audible(void);
extern const uint8_t arena_music[], arena_music_end[];

enum {
    ROUNDS = 48,       /* a multiple of KINDS */
    MARK_EVERY = 12,   /* rounds between the marks the runner waits for */
    KINDS = 6,
    TURN_MS = 4,       /* the runtime's own period */
    TAKEN_TURNS = 50,
    MUSIC_BLOCKS = 3,  /* blocks of the player compared between rounds */
    PAGE_LENT = 32768, /* of the app page, for a second task and its leases */
    LEASE_BYTES = 4096,
    SLOW_STEPS = 3,    /* turns one holder takes to let go */
    SLOW_CHANGE = 150, /* and in a change, where a key has to come meanwhile */
    STUBBORN_MS = 1200,
    PAGE_HELD = 5,     /* calls of a take that find the page not back */
    GAP_BYTES = 4096,
    GUARD_WORDS = 16,
    SETUP_MS = 2000,
    MUSIC_MS = 3000,
    NEWS_MS = 8000,
    STILL_POLLS = 25,  /* without a new frame: the slide has ended */
    REFUSE_SLACK_MS = 100,
    LARGE_ROUNDS = 20,
    LARGE_SELECT_MS = 10000,
    CHANGE_ROUNDS = 24, /* There and back. */
};

/* ---- A card with three tracks, four packages and seven test programs -------- */

enum { FAT_SECTORS = 64, ROOT_LBA = 1 + 2 * FAT_SECTORS, DATA_LBA = ROOT_LBA + 32 };
extern const uint8_t arena_gb[], arena_gb_end[], arena_snes[], arena_snes_end[];
extern const uint8_t arena_sms[], arena_sms_end[], arena_pce[], arena_pce_end[];
/* Directory cluster 233. Each app has up to four 64 KiB pages. */
enum { APPS_DIR = 233, SMS_DIR, PCE_DIR, GB_FIRST = 256, APP_SECTORS = 512,
       GG_FIRST = GB_FIRST + 4 * APP_SECTORS, PCE_FIRST = GG_FIRST + 16 };

static void put(uint8_t *p, uint32_t v, unsigned bytes)
{
    while (bytes--) {
        *p++ = (uint8_t)v;
        v >>= 8;
    }
}

static void entry(uint8_t *p, const char *name, unsigned attribute, unsigned cluster)
{
    memcpy(p, name, 11);
    p[11] = (uint8_t)attribute;
    put(p + 26, cluster, 2);
}

/* The packages start at FAT sector boundaries. */
static void package_chain(uint8_t *out, unsigned first, unsigned size)
{
    unsigned offset = (first - GB_FIRST) % APP_SECTORS;
    unsigned end = (size + 511) / 512;
    for (unsigned i = 0; i < 256 && offset + i < end; ++i)
        put(out + i * 2, offset + i + 1 == end ? 0xffff : first + i + 1, 2);
}

/* FAT16 without a partition table. */
bool __wrap_model_sector(uint32_t lba, uint8_t out[512]);
bool __wrap_model_sector(uint32_t lba, uint8_t out[512])
{
    static const char cart[] = "pico-8 cartridge // http://www.pico-8.com\nversion 42\n"
                               "__lua__\nfunction _draw() cls(12) end\n";
    static const char *const names[] = {"GAMEBOY APP", "SNES    APP", "SMS     APP", "PCE     APP"};
    static const uint8_t *const packages[] = {arena_gb, arena_snes, arena_sms, arena_pce};
    const unsigned size[] = {arena_gb_end - arena_gb, arena_snes_end - arena_snes,
                             arena_sms_end - arena_sms, arena_pce_end - arena_pce};
    memset(out, 0, 512);
    if (!lba) {
        out[0] = 0xeb;
        put(out + 11, 512, 2);
        out[13] = 1;
        put(out + 14, 1, 2);
        out[16] = 2;
        put(out + 17, 512, 2);
        put(out + 19, 16384, 2);
        put(out + 22, FAT_SECTORS, 2);
        put(out + 510, 0xaa55, 2);
    } else if (lba == 1 || lba == 1 + FAT_SECTORS) {
        put(out, 0xfffffff8, 4);
        put(out + 4, 0xffffffff, 4);
        for (int i = 4; i < 68; ++i)
            put(out + i * 2, i == 67 ? 0xffff : i + 1, 2);
        put(out + 68 * 2, 0xffff, 2);
        for (int i = 69; i <= 101; ++i)
            put(out + i * 2, i == 101 ? 0xffff : i + 1, 2);
        put(out + 102 * 2, 0xffffffff, 4);
        put(out + 104 * 2, 0xffff, 2);
        for (int i = 105; i <= 232; ++i)
            put(out + 2 * i, i == 168 || i == 232 ? 0xffff : i + 1, 2);
        for (int i = APPS_DIR; i <= PCE_DIR; ++i)
            put(out + 2 * i, 0xffff, 2);
    } else if (lba < ROOT_LBA) {
        unsigned first = ((lba - 1) % FAT_SECTORS) * 256;
        if (first < GG_FIRST)
            package_chain(out, first, size[(first - GB_FIRST) / APP_SECTORS]);
        else if (first == GG_FIRST)
            for (int i = 0; i < 32; ++i)
                put(out + i * 2, i % 16 == 15 ? 0xffff : first + i + 1, 2);
    } else if (lba == ROOT_LBA) {
        entry(out, "MUSIC      ", 16, 2);
        entry(out + 32, "GB         ", 16, 3);
        entry(out + 64, "NES        ", 16, 68);
        entry(out + 96, "P8         ", 16, 102);
        entry(out + 128, "SNES       ", 16, 104);
        entry(out + 160, "APPS       ", 16, APPS_DIR);
        entry(out + 192, "SMS        ", 16, SMS_DIR);
        entry(out + 224, "PCE        ", 16, PCE_DIR);
    } else if (lba == DATA_LBA) {
        entry(out, ".          ", 16, 2);
        entry(out + 32, "..         ", 16, 0);
        entry(out + 64, "ONE     MP3", 32, 0);
        entry(out + 96, "TWO     MP3", 32, 0);
        entry(out + 128, "SIX     MP3", 32, 0);
    } else if (lba == DATA_LBA + 1) {
        entry(out, ".          ", 16, 3);
        entry(out + 32, "..         ", 16, 0);
        entry(out + 64, "PANEL   GB ", 32, 4);
        put(out + 64 + 28, 32768, 4);
        entry(out + 96, "SUN     GBC", 32, 169);
        put(out + 96 + 28, 32768, 4);
    } else if (lba == DATA_LBA + 2) {
        put(out + 0x100, 0x4000c3, 3); /* JP 4000, into the other bank. */
    } else if (lba == DATA_LBA + 34) {
        /* Set every background shade to the darkest one and loop. */
        static const uint8_t test[] = {0x3e, 0xff, 0xe0, 0x47, 0x18, 0xfe};
        memcpy(out, test, sizeof test);
    } else if (lba == DATA_LBA + 66) {
        entry(out, ".          ", 16, 68);
        entry(out + 32, "..         ", 16, 0);
        entry(out + 64, "PANEL   NES", 32, 69);
        put(out + 64 + 28, 16 + 16384, 4);
    } else if (lba == DATA_LBA + 67) {
        /* iNES, one PRG bank, CHR RAM. Set the backdrop at $3f00 to red,
         * enable the background and jump in place at $8014. */
        static const uint8_t test[] = {
            'N', 'E', 'S', 0x1a, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            0xa9, 0x3f, 0x8d, 0x06, 0x20, 0xa9, 0x00, 0x8d, 0x06, 0x20,
            0xa9, 0x16, 0x8d, 0x07, 0x20, 0xa9, 0x08, 0x8d, 0x01, 0x20,
            0x4c, 0x14, 0x80,
        };
        memcpy(out, test, sizeof test);
    } else if (lba == DATA_LBA + 100) {
        entry(out, ".          ", 16, 102);
        entry(out + 32, "..         ", 16, 0);
        entry(out + 64, "PANEL   P8 ", 32, 103);
        put(out + 64 + 28, sizeof cart - 1, 4);
    } else if (lba == DATA_LBA + 101) {
        memcpy(out, cart, sizeof cart - 1);
    } else if (lba == DATA_LBA + 102) {
        entry(out, ".          ", 16, 104);
        entry(out + 32, "..         ", 16, 0);
        entry(out + 64, "PANEL   SFC", 32, 105);
        put(out + 64 + 28, 32768, 4);
    } else if (lba == DATA_LBA + 103) {
        /* Write red to CGRAM colour zero, enable the screen and wait. */
        static const uint8_t test[] = {0x9c, 0x21, 0x21, 0xa9, 0x1f, 0x8d, 0x22, 0x21, 0x9c,
                                       0x22, 0x21, 0xa9, 0x0f, 0x8d, 0x00, 0x21, 0xcb};
        memcpy(out, test, sizeof test);
    } else if (lba == DATA_LBA + 166) {
        out[0x1d5] = 0x20; /* LoROM, 32 KiB, reset at $8000. */
        out[0x1d7] = 5;
        out[0x1fd] = 0x80;
    } else if (lba == DATA_LBA + 167) {
        /* A Color-only cartridge. Set background colour zero to red. */
        static const uint8_t test[] = {0xf3, 0xaf, 0xe0, 0x40, 0x3e, 0x80, 0xe0, 0x68,
                                       0x3e, 0x1f, 0xe0, 0x69, 0xaf, 0xe0, 0x69, 0x3e,
                                       0x91, 0xe0, 0x40, 0x18, 0xfe};
        memcpy(out + 0x100, test, sizeof test);
        out[0x143] = 0xc0;
    } else if (lba == DATA_LBA + 99) {
        put(out + 12, 0x8000, 2); /* Reset vector in the last sixteen bytes. */
    } else if (lba == DATA_LBA + APPS_DIR - 2) {
        entry(out, ".          ", 16, APPS_DIR);
        entry(out + 32, "..         ", 16, 0);
        for (unsigned i = 0; i < 4; ++i) {
            uint8_t *e = out + 64 + 32 * i;
            entry(e, names[i], 32, GB_FIRST + i * APP_SECTORS);
            put(e + 28, size[i], 4);
        }
    } else if (lba == DATA_LBA + SMS_DIR - 2 || lba == DATA_LBA + PCE_DIR - 2) {
        bool sms = lba == DATA_LBA + SMS_DIR - 2;
        entry(out, ".          ", 16, sms ? SMS_DIR : PCE_DIR);
        entry(out + 32, "..         ", 16, 0);
        entry(out + 64, sms ? "RED     GG " : "RED     PCE", 32, sms ? GG_FIRST : PCE_FIRST);
        put(out + 64 + 28, 8192, 4);
    } else if (lba == DATA_LBA + GG_FIRST - 2) {
        /* Game Gear backdrop 16, CRAM colour $00f. */
        static const uint8_t gg[] = {0x3e, 32, 0xd3, 0xbf, 0x3e, 192, 0xd3, 0xbf,
                                     0x3e, 15, 0xd3, 0xbe, 0xaf, 0xd3, 0xbe, 0x76};
        memcpy(out, gg, sizeof gg);
    } else if (lba == DATA_LBA + PCE_FIRST - 2) {
        /* VCE backdrop 256, colour $038. */
        static const uint8_t pce[] = {0xd4, 0xa9, 1, 0x8d, 3, 4, 0xa9, 56, 0x8d, 4, 4, 0x80, 0xfe};
        memcpy(out, pce, sizeof pce);
    } else if (lba == DATA_LBA + PCE_FIRST - 2 + 15) {
        put(out + 510, 0xe000, 2);
    } else if (lba >= DATA_LBA + GB_FIRST - 2 && lba < DATA_LBA + GG_FIRST - 2) {
        unsigned sector = lba - DATA_LBA + 2 - GB_FIRST;
        unsigned i = sector / APP_SECTORS, offset = (sector % APP_SECTORS) * 512;
        if (offset < size[i])
            memcpy(out, packages[i] + offset, size[i] - offset < 512 ? size[i] - offset : 512);
    }
    return true;
}

/* ---- The session's music: the same bytes again and again ----------------- */

static unsigned position;

static bool music_open(const char *source, bool compact)
{
    (void)source;
    (void)compact;
    position = 0;
    return true;
}

static void music_nothing(void) {}

static int music_event(void)
{
    return PLAYER_TICK; /* nothing to say */
}

static size_t music_read(void *to, size_t size)
{
    size_t whole = (size_t)(arena_music_end - arena_music), left = whole - position;
    size_t n = size < left ? size : left;
    memcpy(to, arena_music + position, n);
    position = (unsigned)((position + n) % whole);
    return n;
}

static size_t music_waiting(void)
{
    return (size_t)(arena_music_end - arena_music);
}

static bool music_ended(void)
{
    return false;
}

static bool music_says(char *out, size_t size)
{
    (void)out;
    (void)size;
    return false;
}

static const s3_live_t music = {
    .open = music_open, .close = music_nothing, .quit = music_nothing, .event = music_event,
    .read = music_read, .waiting = music_waiting, .ended = music_ended, .says = music_says,
};

static const os_track_t track = {.source = "http://arena/", .title = "arena", .line = ""};

/* What the player hands to the speaker, the first blocks after a start. */
static uint32_t sum;
static unsigned summed = MUSIC_BLOCKS;

bool __real_s3_play_output(int16_t *samples);
bool __wrap_s3_play_output(int16_t *samples);
bool __wrap_s3_play_output(int16_t *samples)
{
    bool out = __real_s3_play_output(samples);
    if (out && summed < MUSIC_BLOCKS) {
        ++summed;
        for (unsigned i = 0; i < S3_FRAMES; ++i)
            sum = (sum ^ (uint16_t)samples[i]) * 16777619u;
    }
    return out;
}

/* The emulator has no codec on its bus: every write is taken. */
bool __wrap_s3_bus_write(uint8_t address, uint8_t reg, const uint8_t *data, size_t count);
bool __wrap_s3_bus_write(uint8_t address, uint8_t reg, const uint8_t *data, size_t count)
{
    (void)address;
    (void)reg;
    (void)data;
    (void)count;
    return true;
}

/* The emulator's random source does not pass its own check, and without a
 * seed the network never starts and the TCP stack never takes a turn. */
bool __wrap_vault_random(uint8_t *out, size_t size);
bool __wrap_vault_random(uint8_t *out, size_t size)
{
    memset(out, 0x5c, size);
    return true;
}

/* ---- The home screen and the jobs ---------------------------------------- */

static uint32_t frame;
static unsigned frames;
static const desktop_t *desktop;

bool __real_s3_show(const desktop_t *d);
bool __wrap_s3_show(const desktop_t *d);
bool __wrap_s3_show(const desktop_t *d)
{
    bool ok = __real_s3_show(d);
    desktop = d;
    if (ok && s3_strip_piece()) {
        frame = s3_show_crc(d);
        ++frames;
    }
    return ok;
}

/* The large test package has no pin in the product. This session alone takes
 * it, by the digest that pin.py wrote down for it. */
bool __real_s3_official(const uint8_t sha256[32], uint32_t size, char id[OFFICIAL_ID]);
bool __wrap_s3_official(const uint8_t sha256[32], uint32_t size, char id[OFFICIAL_ID]);
bool __wrap_s3_official(const uint8_t sha256[32], uint32_t size, char id[OFFICIAL_ID])
{
    static const uint8_t pin[32] = LARGE_SHA256;
    if (size != LARGE_SIZE || memcmp(sha256, pin, sizeof pin))
        return __real_s3_official(sha256, size, id);
    memcpy(id, "large", sizeof "large");
    return true;
}

struct direct;
int __real_direct_run(struct direct *d);
int __wrap_direct_run(struct direct *d);
static unsigned runs;
static int result;

int __wrap_direct_run(struct direct *d)
{
    ++runs;
    return result = __real_direct_run(d);
}

/* The page not back yet, for as many calls of a take as asked. */
static unsigned page_held;

uint8_t *__real_s3_app_buffer(unsigned size);
uint8_t *__wrap_s3_app_buffer(unsigned size);
uint8_t *__wrap_s3_app_buffer(unsigned size)
{
    if (page_held) {
        --page_held;
        return NULL;
    }
    return __real_s3_app_buffer(size);
}

/* ---- Time and reports ---------------------------------------------------- */

static int64_t entered_us;
static uint32_t entered_at;

static uint32_t cycles(void)
{
    uint32_t now;
    __asm__ volatile ("rsr.ccount %0" : "=a"(now));
    return now;
}

/* The scheduler's time, also while the hook does not return. */
static int64_t now_us(void)
{
    return entered_us + (cycles() - entered_at) / s3_ticks_us;
}

static uint32_t now_ms(void)
{
    return (uint32_t)(now_us() / 1000);
}

static unsigned step, round_of, polls;
static bool failed;

static void number(uint32_t value, unsigned base)
{
    char text[12];
    unsigned at = sizeof text - 1;
    text[at] = 0;
    do {
        text[--at] = "0123456789abcdef"[value % base];
        value /= base;
    } while (value);
    emit(text + at);
}

/* One line: what failed, the round and an address or value. */
static bool fail(const char *what, uintptr_t value)
{
    emit("!arena-");
    emit(what);
    emit(" round ");
    number(round_of, 10);
    emit(" value ");
    number((uint32_t)value, 16);
    emit("\n");
    failed = true;
    return false;
}

/* ---- The small loop ------------------------------------------------------ */

static void turn(void)
{
    uint32_t from = now_ms();
    s3_play_time(now_us());
    svc_net_run(NULL, from);
    s3_play_step();
    s3_voice_step(from, s3_preferences()->volume);
    s3_guard_pass(from);
    while (now_ms() - from < TURN_MS) {}
}

/* ---- Tasks that hold what a take has to wait for ------------------------- */

static unsigned ready;

static void idle_until_cancelled(void)
{
    while (!s3_fiber_cancelled())
        vTaskDelay(50);
}

static unsigned slow_steps = SLOW_STEPS;

/* A lease and a heap block. The second takes some turns to let go. */
static void holder(void *arg)
{
    bool slow = arg != NULL;
    uint8_t *lease = svc_room_borrow(LEASE_BYTES);
    uint8_t *block = malloc(slow ? 1536 : 768);
    if (lease && block) {
        memset(lease, 0x5a, LEASE_BYTES);
        block[0] = 1;
        ready |= slow ? 2 : 1;
        idle_until_cancelled();
        for (unsigned i = 0; slow && i < slow_steps; ++i) {
            s3_fiber_self()->cancelled = false;
            vTaskDelay(1);
        }
    }
    free(block);
}

/* The connection, held by one and waited for by the other. */
static void caller(void *arg)
{
    ready |= arg ? 2 : 1;
    svc_conn_t *c = svc_conn_take();
    if (c) {
        idle_until_cancelled();
        svc_conn_give(c);
    }
}

/* Takes its cancel back for longer than a take waits. */
static void stubborn(void *arg)
{
    (void)arg;
    uint32_t from = s3_fiber_now();
    while (s3_fiber_now() - from < STUBBORN_MS) {
        s3_fiber_self()->cancelled = false;
        vTaskDelay(10);
    }
}

static void nothing(void *arg)
{
    (void)arg;
}

static bool task(TaskFunction_t fn, void *arg)
{
    return xTaskCreatePinnedToCore(fn, "arena", 4096, arg, 1, NULL, 0) == pdPASS;
}

static bool alive(void)
{
    for (unsigned i = 0; i < SVC_TASKS; ++i) {
        s3_fiber_state_t s = svc_task(i)->state;
        if (s == S3_FIBER_READY || s == S3_FIBER_PARKED)
            return true;
    }
    return false;
}

/* Two tasks, the second on a leased stack: the page is lent as app_host
 * lends it to an open app. Run here, as a redraw would recall the page. */
static bool pair(TaskFunction_t fn)
{
    uint8_t *page = s3_app_buffer(OS_APP_PAGE);
    if (!page)
        return fail("page", 0);
    svc_room_lend(page + OS_APP_PAGE - PAGE_LENT, PAGE_LENT);
    ready = 0;
    if (!task(fn, NULL) || !task(fn, (void *)1))
        return fail("tasks", 0);
    for (uint32_t from = now_ms();; turn()) {
        svc_room_stats_t room = svc_room_stats();
        if (ready == 3 && (fn != caller || (room.used == 1 && room.waiting == 1)))
            return true;
        if (now_ms() - from > SETUP_MS)
            return fail("setup", ready);
    }
}

/* ---- The arena ----------------------------------------------------------- */

static size_t whole(void)
{
    return (size_t)(ram_arena_end - ram_arena);
}

static uint32_t expected(const uint32_t *at)
{
    return (uint32_t)(uintptr_t)at * 2654435761u ^ round_of * 0x9e3779b9u;
}

static bool zero(const char *what)
{
    for (const uint32_t *p = (void *)ram_arena; p < (const uint32_t *)(void *)ram_arena_end; ++p)
        if (*p)
            return fail(what, (uintptr_t)p);
    return true;
}

/* The open app's frame starts where the arena ends. Nothing draws into it
 * between a take and its give. */
static void set_guard(void)
{
    memset(pixels, 0xa5, GUARD_WORDS * 4);
}

static bool guard_intact(void)
{
    const uint32_t *p = (const void *)pixels;
    if ((const uint8_t *)pixels != ram_arena_end)
        return fail("layout", (uintptr_t)pixels);
    for (unsigned i = 0; i < GUARD_WORDS; ++i)
        if (p[i] != 0xa5a5a5a5u)
            return fail("beyond", (uintptr_t)(p + i));
    return true;
}

static bool refused(void)
{
    if (os_play(&track, 1, 0) || s3_play_pending() || s3_play_open())
        return fail("allowed-play", 0);
    s3_play_pause(false);
    s3_play_move(1);
    if (s3_play_pending() || s3_play_open())
        return fail("allowed-resume", 0);
    s3_play_scan();
    if (s3_play_scanning())
        return fail("allowed-scan", 0);
    if (task(nothing, NULL))
        return fail("allowed-task", 0);
    if (vpn_start(VPN_WIREGUARD))
        return fail("allowed-vpn", 0);
    return true;
}

/* READY to the give, in one call of the hook. */
static bool taken(size_t state)
{
    size_t size;
    uint8_t *at = s3_arena(&size), *top = s3_arena_state();
    if (at != ram_arena || top != at + size || (uintptr_t)top % 16 ||
        top + state > ram_arena_end || (size_t)(ram_arena_end - top) >= state + 16)
        return fail("bounds", (uintptr_t)top);
    if (s3_arena_take(now_ms(), 0) != S3_ARENA_REFUSED)
        return fail("twice", 0);
    if (!zero("zero") || !guard_intact())
        return false;
    uint32_t *end = (void *)ram_arena_end;
    for (uint32_t *p = (void *)ram_arena; p < end; ++p)
        *p = expected(p);
    unsigned audible = 0;
    for (unsigned i = 0; i < TAKEN_TURNS; ++i) {
        if (i == 5 && !refused())
            return false;
        if (i == 10) {
            s3_wifi_open(S3_WIFI_FOR_ARENA);
            s3_wifi_system_run(NULL, now_ms());
        }
        if (i == 15) {
            audible = s3_test_audible();
            os_tone(880, 40); /* a key */
        }
        if (i == 30)
            os_tone(880, 400); /* an alarm */
        uint32_t before = now_ms();
        turn();
        if ((int32_t)(svc_net_stack()->now - before) < 0)
            return fail("no-network", i);
        svc_room_stats_t room = svc_room_stats();
        if (room.used || room.leases || room.lent)
            return fail("lent", room.lent);
    }
    if (s3_test_audible() == audible)
        return fail("tones", audible);
    for (const uint32_t *p = (void *)ram_arena; p < end; ++p)
        if (*p != expected(p))
            return fail("written", (uintptr_t)p);
    if (!guard_intact())
        return false;
    s3_arena_give();
    if (!zero("give") || !guard_intact())
        return false;
    if (s3_arena(&size) || size || s3_arena_state())
        return fail("still-taken", size);
    return true;
}

/* The largest stretch of the arena that no buffer of another owner covers. */
static uint32_t *gap(void)
{
#define ROW(at, bytes) {at, bytes},
    static const struct {
        uintptr_t at;
        size_t bytes;
    } rows[] = {RAM_PLAN_BUFFERS(ROW)};
    uintptr_t from = (uintptr_t)ram_arena, best = 0;
    size_t most = 0;
    for (unsigned i = 0; i <= sizeof rows / sizeof *rows; ++i) {
        bool last = i == sizeof rows / sizeof *rows;
        uintptr_t to = last ? (uintptr_t)ram_arena_end : rows[i].at;
        if (to > (uintptr_t)ram_arena_end)
            to = (uintptr_t)ram_arena_end;
        if (to > from && to - from > most) {
            most = to - from;
            best = from;
        }
        if (!last && rows[i].at + rows[i].bytes > from)
            from = rows[i].at + rows[i].bytes;
    }
    return most >= GAP_BYTES ? (void *)best : NULL;
}

/* ---- The session --------------------------------------------------------- */

enum {
    SETTLE, BASE, BASE_NEWS, MUSIC, MUSIC_WAIT, PREPARE, TAKE, REDRAW, HELD_PREPARE, HELD_TAKE,
    MID_PREPARE, MID_DRAIN, REFUSE_PREPARE, REFUSE_TAKE, REFUSE_DRAIN, AGAIN, AGAIN_NEWS,
    LARGE_SELECT, LARGE_HOME, LARGE_MUSIC, LARGE_OPEN, LARGE_SHOWN, LARGE_CLOSED,
    CHANGE_OPEN, CHANGE_LARGE, CHANGE_TO_SMALL, CHANGE_SMALL, CHANGE_NOT, CHANGE_DRAIN, CHANGE_TO_LARGE,
    FLASH_SMALL, FLASH_CHANGE, FLASH_LARGE, KEPT_SMALL, KEPT_LARGE, CHANGE_CLOSED, CARD_APPS,
    GAMEBOY, NES, P8,
    SNES, SMS, PCE, DONE,
};
enum { PLAIN, NEWS, LEASES, CONNECTION, PAUSED, BUSY };

/* Rounds with a live task, a taken connection, a lease, a heap block, an
 * open source and a running scan at the first call of the take. */
enum { LIVE, TAKEN, LEASED, HEAP, OPEN, SCAN, OWNERS };
static unsigned busy[OWNERS];
static unsigned turns, most_turns;
static uint32_t since, started, first_sum, home, mark, mark_frames;
static unsigned seen_frames, still;
static int news_result;
static unsigned news_runs, news_ends;
static bool cancelled_job, news_open;
static int after_news, after_music;

static void go(unsigned next)
{
    step = next;
    since = now_ms();
}

static bool news(void)
{
    int k = s3_apps_find("news");
    return k >= 0 && s3_app_open(k, now_us()) == S3_APPS_READY;
}

/* One poll of News open with its job: true once it has read the result and
 * let the room's lease go. Then it is closed. */
static bool news_done(void)
{
    if (!news_open) {
        news_runs = runs;
        if (!news())
            return fail("news-open", 0);
        news_open = true;
    }
    gfx_surface_t surface;
    gfx_surface_init(&surface, pixels, GFX_W, GFX_ROWS, GFX_RGB565);
    s3_app_draw(&surface, now_us(), NULL);
    if (runs == news_runs || svc_room_stats().leases) {
        if (now_ms() - since > NEWS_MS)
            return fail("news", runs);
        return false;
    }
    s3_app_close();
    news_open = false;
    return true;
}

/* Selects and returns: the launcher draws again and shows the same. */
static int redraw(void)
{
    ++mark;
    if (mark == 1) {
        mark_frames = frames;
        return S3_KEY_RIGHT;
    }
    if (mark == 2) {
        since = now_ms();
        still = 0;
        return S3_KEY_LEFT;
    }
    return 0;
}

/* The launcher slides to the key in a few frames, 16 ms apart. Time alone
 * would not tell the last one: the emulator's clock jumps with a loaded host,
 * while polls are passes of the loop, each of which draws what is due. */
static bool drawn(void)
{
    if (mark < 2)
        return false;
    still = frames == seen_frames ? still + 1 : 0;
    seen_frames = frames;
    if (frames == mark_frames || still < STILL_POLLS) {
        if (now_ms() - since > SETUP_MS)
            return fail("no-frame", still);
        return false;
    }
    mark = 0;
    return true;
}

static void start_music(void)
{
    s3_play_stop();
    summed = 0;
    sum = 2166136261u;
    mark = s3_test_blocks();
    if (!s3_play_list(&track, 1, 0, false, ""))
        fail("play", 0);
}

static bool music_out(void)
{
    if (summed < MUSIC_BLOCKS || s3_test_blocks() - mark < MUSIC_BLOCKS) {
        if (now_ms() - since > MUSIC_MS)
            return fail("music", summed);
        return false;
    }
    if (!first_sum)
        first_sum = sum;
    if (sum != first_sum)
        return fail("music-crc", sum);
    mark = 0;
    return true;
}

static void count_owners(void)
{
    svc_room_stats_t room = svc_room_stats();
    busy[LIVE] += alive();
    busy[TAKEN] += room.used != 0;
    busy[LEASED] += room.leases != 0;
    busy[HEAP] += svc_heap_used() != 0;
    busy[OPEN] += s3_play_open();
    busy[SCAN] += s3_play_scanning();
}

/* What a take meets, by turn of the round. */
static bool prepare(unsigned kind)
{
    switch (kind) {
    case NEWS:
        if (!news() || !alive())
            return fail("news-open", 0);
        /* Closed at once, or with the job having run and holding its answer. */
        if (round_of / KINDS & 1)
            turn();
        s3_app_close();
        if (alive())
            return fail("news-close", 0);
        cancelled_job = true;
        return true;
    case LEASES:
        return pair(holder);
    case CONNECTION:
        return pair(caller);
    case PAUSED:
        s3_play_pause(true);
        if (!s3_play_open())
            return fail("paused", 0);
        return true;
    case BUSY:
        /* In the same call of the hook as the first take. */
        if (round_of / KINDS & 1) {
            if (!s3_play_list(&track, 1, 0, false, ""))
                return fail("play", 0);
        } else {
            s3_play_scan();
            if (!s3_play_scanning())
                return fail("scan", 0);
        }
        return true;
    default:
        return true;
    }
}

/* ---- The large app, by keys ---------------------------------------------- */

static unsigned large_waits, large_most;
static const uint8_t *page_at; /* The app page, which no open app gives away. */

/* No new frame for a while. */
static bool settled(void)
{
    still = frames == seen_frames ? still + 1 : 0;
    seen_frames = frames;
    if (still >= STILL_POLLS)
        return true;
    if (now_ms() - since > SETUP_MS)
        fail("large-moving", still);
    return false;
}

/* The checksum that the app shows. */
static uint32_t bars(void)
{
    uint32_t sum = 0;
    for (unsigned i = 0; i < 32; ++i)
        if (pixels[LARGE_ROW * GFX_W + LARGE_LEFT + i * LARGE_BAR + LARGE_BAR / 2] == 0xFFFF)
            sum |= 1u << i;
    return sum;
}

/* One poll of the large app's part. The key to deliver, or 0. */
static int large(void)
{
    static uint32_t want[2]; /* Without a key, and with one. */
    static bool pressed;
    size_t size;
    switch (step) {
    case LARGE_SELECT: {
        int k = s3_apps_find("large");
        if (k < 0 || !desktop)
            return fail("large-missing", 0);
        if (desktop->selection != APPS + (unsigned)k) {
            if (now_ms() - since > LARGE_SELECT_MS)
                fail("large-select", desktop->selection);
            return S3_KEY_RIGHT;
        }
        want[0] = large_sum(0, OS_BECAME_NOTHING);
        want[1] = large_sum(1, OS_BECAME_NOTHING);
        round_of = 1;
        still = 0;
        go(LARGE_HOME);
        return 0;
    }
    case LARGE_HOME:
        if (!settled())
            return 0;
        if (round_of == 1)
            home = frame;
        if (frame != home || desktop->view != HOME || desktop->selection < APPS)
            return fail("large-home", frame);
        if (round_of > LARGE_ROUNDS) {
            emit("arena: large app, turns of a wait ");
            number(large_most, 10);
            emit("\n@arena-large ");
            number(LARGE_ROUNDS, 10);
            emit("\n");
            page_at = s3_app_buffer(OS_APP_PAGE);
            if (!page_at)
                return fail("change-page", 0);
            round_of = 1;
            go(CHANGE_OPEN);
            return S3_KEY_ENTER;
        }
        if (round_of == 1)
            start_music();
        go(LARGE_MUSIC);
        return 0;
    case LARGE_MUSIC:
        /* A tune plays while the first one opens. */
        if (round_of == 1 && !music_out())
            return 0;
        if (round_of == 1 && !s3_play_open())
            return fail("large-quiet", 0);
        large_waits = 0;
        pressed = false;
        go(LARGE_OPEN);
        return S3_KEY_ENTER;
    case LARGE_OPEN:
        if (*s3_app_id()) {
            if (strcmp(s3_app_id(), "large") || s3_app_waiting() || !s3_arena(&size) || s3_play_open() ||
                !svc_tasks_held())
                return fail("large-open", size);
            if (large_waits > large_most)
                large_most = large_waits;
            go(LARGE_SHOWN);
            return 0;
        }
        if (!s3_app_waiting() || desktop->view == HOME)
            return fail("large-refused", desktop->refused);
        if (now_ms() - since > S3_ARENA_WAIT_MS + REFUSE_SLACK_MS)
            return fail("large-slow", large_waits);
        /* Neither home nor the app may hear this. */
        return ++large_waits % 2 ? S3_KEY_RIGHT : 0;
    case LARGE_SHOWN:
        if (bars() != want[pressed]) {
            if (now_ms() - since > SETUP_MS)
                return fail("large-sum", bars());
            return 0;
        }
        if (!pressed) {
            pressed = true;
            since = now_ms();
            return 'a';
        }
        go(LARGE_CLOSED);
        return S3_KEY_ESC;
    case LARGE_CLOSED:
        if (*s3_app_id() || s3_arena(&size) || size)
            return fail("large-closed", size);
        ++round_of;
        still = 0;
        go(LARGE_HOME);
        return 0;
    }
    return 0;
}

/* ---- The two tables of the large app ------------------------------------- */

/* What stands in the way of the large table in this round. */
enum { FREE, HELD, TOO_LONG, GIVEN_UP, WAYS };

static unsigned change_most;

/* True once the app shows `sum`. Until then it is the open app for everybody,
 * never home or a question, and a wait leaves its last picture as it is. */
static bool changed(uint32_t sum, uint32_t old, int *key)
{
    if (strcmp(s3_app_id(), "large") || (desktop->view != APPS && desktop->view != OPENING))
        return fail("change-left", desktop->view);
    if (s3_app_waiting()) {
        ++large_waits;
        if (bars() != old)
            return fail("change-picture", bars());
        if (now_ms() - since > S3_ARENA_WAIT_MS + REFUSE_SLACK_MS)
            return fail("change-slow", large_waits);
        *key = large_waits % 2 ? S3_KEY_RIGHT : 0; /* For nobody. */
        return false;
    }
    if (bars() == sum && !s3_app_changes())
        return true;
    if (now_ms() - since > S3_ARENA_WAIT_MS + SETUP_MS)
        return fail("change-sum", bars());
    return false;
}

/* The small table is open and nothing of the large one is left. */
static bool small_clean(bool after_large)
{
    enum { OWN = (4 * (LARGE_HEAD + SMALL_STATE) + 15) & ~15 };
    static unsigned heap;
    svc_room_stats_t room = svc_room_stats();
    size_t size;
    if (s3_arena(&size) || size || s3_arena_state() || svc_tasks_held())
        return fail("change-arena", size);
    if (room.leases || room.used || room.waiting || room.lent != OS_APP_PAGE - OWN)
        return fail("change-room", room.lent);
    if (round_of == 1 && after_large)
        heap = svc_heap_used();
    if (svc_heap_used() != heap)
        return fail("change-heap", svc_heap_used());
    for (unsigned i = OWN; after_large && i < OS_APP_PAGE; ++i)
        if (page_at[i])
            return fail("change-dirty", i);
    return true;
}

/* Both tasks of a service, with leases of the page under the small table. */
static bool holders(void)
{
    ready = 0;
    slow_steps = SLOW_CHANGE;
    if (!task(holder, NULL) || !task(holder, (void *)1))
        return fail("tasks", 0);
    for (uint32_t from = now_ms(); ready != 3; turn())
        if (now_ms() - from > SETUP_MS)
            return fail("setup", ready);
    return true;
}

/* One poll of the changes. The key to deliver, or 0. */
static int change(void)
{
    static uint32_t first, large_again, small_again, small_back, old;
    unsigned way = round_of % WAYS;
    int ask = round_of / WAYS & 1 ? 'd' : 'b', key = 0; /* With a key, or as it draws. */
    size_t size;
    switch (step) {
    case CHANGE_OPEN:
        first = large_sum(0, OS_BECAME_NOTHING);
        large_again = large_sum(0, OS_BECAME_THIS);
        small_again = small_sum(0, OS_BECAME_THIS);
        small_back = small_sum(0, OS_BECAME_BACK);
        go(CHANGE_LARGE);
        return 0;
    case CHANGE_LARGE:
        /* Opened as always the first time, which has its own tests above. */
        if (round_of == 1 && (!*s3_app_id() || bars() != first)) {
            if (now_ms() - since > S3_ARENA_WAIT_MS + SETUP_MS)
                fail("change-open", bars());
            return 0;
        }
        if (!s3_arena(&size) || size < 4 * LARGE_BLOCK || svc_room_stats().lent || !svc_tasks_held())
            return fail("change-large", size);
        old = round_of == 1 ? first : large_again;
        large_waits = 0;
        go(CHANGE_TO_SMALL);
        return ask;
    case CHANGE_TO_SMALL:
        if (!changed(small_again, old, &key))
            return key;
        old = small_again;
        go(CHANGE_SMALL);
        return 0;
    case CHANGE_SMALL:
        if (!small_clean(old == small_again))
            return 0;
        if (round_of > CHANGE_ROUNDS) {
            go(FLASH_SMALL);
            return 'f';
        }
        large_waits = 0;
        if ((way == HELD && !holders()) || (way >= TOO_LONG && old == small_again && !task(stubborn, NULL)))
            return fail("change-tasks", way);
        go(way >= TOO_LONG && old == small_again ? CHANGE_NOT : CHANGE_TO_LARGE);
        return ask;
    case CHANGE_NOT:
        /* The memory does not come, or the owner does not want to wait. */
        if (way == GIVEN_UP && s3_app_waiting() && large_waits < 3) {
            ++large_waits;
            return large_waits == 3 ? S3_KEY_ESC : 0;
        }
        if (!changed(small_back, old, &key))
            return way == GIVEN_UP ? 0 : key;
        if (way == TOO_LONG ? now_ms() - since < S3_ARENA_WAIT_MS : now_ms() - since > S3_ARENA_WAIT_MS / 2)
            return fail("change-time", now_ms() - since);
        old = small_back;
        go(CHANGE_DRAIN);
        return 0;
    case CHANGE_DRAIN:
        if (alive()) {
            if (now_ms() - since > SETUP_MS)
                fail("change-drain", 0);
            return 0;
        }
        go(CHANGE_SMALL); /* And then it works. */
        return 0;
    case CHANGE_TO_LARGE:
        if (!changed(large_again, old, &key))
            return key;
        if (way == HELD && !large_waits)
            return fail("change-held", 0); /* It was to wait, and was not seen to. */
        if (large_waits > change_most)
            change_most = large_waits;
        ++round_of;
        go(CHANGE_LARGE);
        return 0;
    case FLASH_SMALL:
        if (!changed(small_sum(FLASH_KEYS, OS_BECAME_THIS), old, &key))
            return key;
        old = small_sum(FLASH_KEYS, OS_BECAME_THIS);
        go(FLASH_CHANGE);
        return 'b';
    case FLASH_CHANGE:
        if (!changed(large_again, old, &key))
            return key;
        old = large_again;
        go(FLASH_LARGE);
        return 'f';
    case FLASH_LARGE:
        if (!changed(large_sum(FLASH_KEYS, OS_BECAME_THIS), old, &key))
            return key;
        old = large_sum(FLASH_KEYS, OS_BECAME_THIS);
        go(KEPT_SMALL);
        return 'k';
    case KEPT_SMALL:
        if (!changed(small_sum(KEPT_KEYS, OS_BECAME_THIS), old, &key))
            return key;
        old = small_sum(KEPT_KEYS, OS_BECAME_THIS);
        go(KEPT_LARGE);
        return 'k';
    case KEPT_LARGE:
        if (!changed(large_sum(KEPT_KEYS, OS_BECAME_THIS), old, &key))
            return key;
        go(CHANGE_CLOSED);
        return S3_KEY_ESC;
    case CHANGE_CLOSED:
        if (*s3_app_id()) {
            if (now_ms() - since > SETUP_MS)
                fail("change-closed", 0);
            return 0;
        }
        if (!settled())
            return 0;
        if (frame != home || desktop->view != HOME || s3_arena(&size) || size)
            return fail("change-home", frame);
        emit("arena: two tables, turns of a wait ");
        number(change_most, 10);
        emit("\n@arena-change ");
        number(CHANGE_ROUNDS, 10);
        emit("\n@arena-flash\n@arena-kept\n");
        after_music = CARD_APPS;
        go(AGAIN);
        return 0;
    }
    return 0;
}

static uint32_t display_sum(void)
{
    uint32_t sum = 0;
    for (int i = 0; i < GFX_W * GFX_H; ++i)
        sum = sum * 31 + pixels[i];
    return sum;
}

/* Start the built-in game, then load a program from the virtual card without
 * closing the emulator. Each program paints a solid colour. Check the
 * viewport and PCM queue, then let the next console take the same arena. */
static int console(int kind)
{
    bool nes = kind == NES, p8 = kind == P8, snes = kind == SNES;
    static const char *const systems[] = {"gameboy", "nes", "p8", "snes", "sms", "pce"};
    int k = s3_apps_find(systems[kind - GAMEBOY]);
    if (k < 0)
        return fail("console-missing", kind);
    int64_t now = now_us();
    int r = s3_app_waiting() ? s3_app_opening(now) : s3_app_open(k, now);
    if (r == S3_APPS_WAIT)
        return 0;
    if (r != S3_APPS_READY || !s3_arena_state())
        return fail("console-open", r);
    gfx_surface_t surface;
    gfx_surface_init(&surface, pixels, GFX_W, GFX_ROWS, GFX_RGB565);
    for (int i = 0; i < 4; ++i)
        s3_app_draw(&surface, now += 17000, NULL);
    if (!s3_app_key(OS_KEY_ENTER, now))
        return fail("builtin-enter", kind);
    for (int i = 0; i < 12; ++i)
        s3_app_draw(&surface, now += 17000, NULL);
    uint32_t title = display_sum();
    if ((!snes && !s3_pcm_queued()) || !s3_app_key(OS_KEY_ENTER, now))
        return fail("builtin-start", kind);
    for (int i = 0; i < 8; ++i)
        s3_app_draw(&surface, now += 17000, NULL);
    if (display_sum() == title || !s3_app_key(OS_KEY_ESC, now) || s3_pcm_active() ||
        !s3_app_key(OS_KEY_UP, now) || !s3_app_key(OS_KEY_ENTER, now))
        return fail("builtin-play", kind);
    for (int i = 0; i < 4; ++i)
        s3_app_draw(&surface, now += 17000, NULL);
    if (!s3_app_key(OS_KEY_DOWN, now) || !s3_app_key(OS_KEY_ENTER, now))
        return fail("console-enter", 0);
    for (int i = 0; i < 24 && (snes ? i < 4 : !s3_pcm_queued()); ++i)
        s3_app_draw(&surface, now += 17000, NULL);
    if (snes ? s3_pcm_active() : (!s3_pcm_queued() || s3_pcm_wait()))
        return fail("console-audio", s3_pcm_active());
    /* Allow the program two more frames to initialise its display. */
    for (int i = 0; i < 2; ++i)
        s3_app_draw(&surface, now += 17000, NULL);
    int border = p8 ? 56 : nes || snes || kind == PCE ? 30 : 45;
    uint16_t colour = snes || kind == SMS || kind == PCE ? 0xf800 : p8 ? gfx_rgb(0x29, 0xad, 0xff) : nes ? 0xd986 : gfx_rgb(0x13, 0x2e, 0x32);
    for (int y = p8 ? 3 : 0; y < (p8 ? 131 : GFX_H); ++y)
        for (int x = border; x < GFX_W - border; ++x)
            if (pixels[y * GFX_W + x] != colour)
                return fail("console-video", y * GFX_W + x);
    if (!s3_app_key(OS_KEY_ESC, now) || s3_pcm_active())
        return fail("console-pause", 0);
    if (kind == GAMEBOY) {
        if (!s3_app_key(OS_KEY_UP, now) || !s3_app_key(OS_KEY_ENTER, now))
            return fail("gbc-list", 0);
        for (int i = 0; i < 4; ++i)
            s3_app_draw(&surface, now += 17000, NULL);
        if (!s3_app_key(OS_KEY_DOWN, now) || !s3_app_key(OS_KEY_ENTER, now))
            return fail("gbc-open", 0);
        for (int i = 0; i < 12; ++i)
            s3_app_draw(&surface, now += 17000, NULL);
        for (int y = 0; y < GFX_H; ++y)
            for (int x = border; x < GFX_W - border; ++x)
                if (pixels[y * GFX_W + x] != 0xf800)
                    return fail("gbc-video", y * GFX_W + x);
        if (!s3_pcm_queued() || !s3_app_key(OS_KEY_ESC, now) || s3_pcm_active())
            return fail("gbc-pause", 0);
        emit("@arena-gbc\n");
    }
    s3_app_close();
    if (s3_arena_state() || *s3_app_id())
        return fail("console-close", 0);
    emit(kind == SMS ? "@arena-sms-gg\n" : kind == PCE ? "@arena-pce\n" :
         snes ? "@arena-snes\n" : p8 ? "@arena-p8\n" : nes ? "@arena-nes\n" : "@arena-gameboy\n");
    go(kind + 1);
    return 0;
}

static size_t state_size(void)
{
    static const uint16_t sizes[] = {S3_ARENA_STATE, 0, 1001, 16};
    return sizes[round_of % 4];
}

static void report(void)
{
    static const char *const names[OWNERS] = {" task ", " connection ", " lease ", " heap ",
                                              " source ", " scan "};
    emit("arena: rounds ");
    number(ROUNDS, 10);
    emit(" ms ");
    number(now_ms() - started, 10);
    emit(" turns ");
    number(most_turns, 10);
    emit(" bytes ");
    number((uint32_t)whole(), 10);
    emit(" busy at a take:");
    for (unsigned i = 0; i < OWNERS; ++i) {
        emit(names[i]);
        number(busy[i], 10);
    }
    emit("\narena: news jobs ended ");
    number(news_ends, 10);
    emit("\n");
}

/* Returns the key to deliver, or 0. */
static int session(void)
{
    static uint32_t *pattern;
    switch (step) {
    case SETTLE:
        if (++polls < 100)
            return 0;
        s3_play_live(&music);
        set_guard();
        go(BASE);
        return 0;
    case BASE: {
        int key = redraw();
        if (key || !drawn())
            return key;
        home = frame;
        go(BASE_NEWS);
        return 0;
    }
    case BASE_NEWS:
        if (!news_done())
            return 0;
        news_result = result;
        set_guard();
        started = now_ms();
        round_of = 1;
        go(MUSIC);
        return 0;
    case MUSIC: {
        unsigned kind = (round_of - 1) % KINDS;
        /* The job cancelled some rounds ago, run to its end. */
        if (kind == PLAIN && cancelled_job) {
            if (!news_done())
                return 0;
            if (result != news_result)
                return fail("news-result", (uintptr_t)result);
            cancelled_job = false;
            ++news_ends;
        }
        start_music();
        go(MUSIC_WAIT);
        return 0;
    }
    case MUSIC_WAIT:
        if (music_out())
            go(PREPARE);
        return 0;
    case PREPARE:
        set_guard();
        if (!prepare((round_of - 1) % KINDS))
            return 0;
        turns = 0;
        count_owners();
        go(TAKE);
        /* fall through */
    case TAKE: {
        uint32_t now = now_ms();
        ++turns;
        s3_arena_t r = s3_arena_take(now, state_size());
        if (r == S3_ARENA_REFUSED)
            return fail("refused", now - since);
        if (now - since > S3_ARENA_WAIT_MS)
            return fail("slow", now - since);
        if (r == S3_ARENA_WAIT)
            return 0;
        if (turns > most_turns)
            most_turns = turns;
        if (!taken(state_size()))
            return 0;
        go(REDRAW);
        return 0;
    }
    case REDRAW: {
        int key = redraw();
        if (key || !drawn())
            return key;
        if (frame != home)
            return fail("home", frame);
        if (round_of % MARK_EVERY == 0) {
            emit("@arena ");
            number(round_of, 10);
            emit("\n");
        }
        go(++round_of <= ROUNDS ? MUSIC : HELD_PREPARE);
        return 0;
    }
    case HELD_PREPARE:
        page_held = PAGE_HELD;
        set_guard();
        go(HELD_TAKE);
        return 0;
    case HELD_TAKE: {
        s3_arena_t r = s3_arena_take(now_ms(), 16);
        if (r == S3_ARENA_WAIT) {
            if (now_ms() - since > S3_ARENA_WAIT_MS)
                return fail("page-held", page_held);
            return 0;
        }
        if (r != S3_ARENA_READY || page_held)
            return fail("page-early", page_held);
        if (taken(16))
            go(MID_PREPARE);
        return 0;
    }
    case MID_PREPARE:
        pattern = gap();
        if (!pattern)
            return fail("gap", 0);
        if (!pair(holder))
            return 0;
        for (unsigned i = 0; i < GAP_BYTES / 4; ++i)
            pattern[i] = expected(pattern + i);
        if (s3_arena_take(now_ms(), 16) != S3_ARENA_WAIT)
            return fail("mid-wait", 0);
        s3_arena_give();
        if (s3_arena_state())
            return fail("still-taken", 0);
        for (unsigned i = 0; i < GAP_BYTES / 4; ++i)
            if (pattern[i] != expected(pattern + i))
                return fail("mid-written", (uintptr_t)(pattern + i));
        go(MID_DRAIN);
        return 0;
    case MID_DRAIN:
        if (alive()) {
            if (now_ms() - since > SETUP_MS)
                return fail("mid-drain", 0);
            return 0;
        }
        if (!task(nothing, NULL))
            return fail("mid-hold", 0);
        after_music = REFUSE_PREPARE;
        go(AGAIN);
        return 0;
    case AGAIN:
        if (alive())
            return 0;
        start_music();
        go(AGAIN_NEWS);
        return 0;
    case AGAIN_NEWS:
        /* Music, then a job. */
        if (mark) {
            if (!music_out())
                return 0;
            s3_play_stop();
            since = now_ms();
        }
        if (!news_done())
            return 0;
        if (result != news_result)
            return fail("news-result", (uintptr_t)result);
        go((unsigned)after_music);
        return 0;
    case REFUSE_PREPARE:
        start_music();
        go(REFUSE_TAKE);
        after_news = 0;
        return 0;
    case REFUSE_TAKE: {
        if (!after_news) {
            if (!music_out())
                return 0;
            if (!task(stubborn, NULL))
                return fail("tasks", 0);
            turn(); /* it has to have started */
            for (unsigned i = 0; i < GAP_BYTES / 4; ++i)
                pattern[i] = expected(pattern + i);
            after_news = 1;
            since = now_ms();
        }
        uint32_t now = now_ms();
        s3_arena_t r = s3_arena_take(now, 16);
        if (r == S3_ARENA_WAIT) {
            if (now - since > S3_ARENA_WAIT_MS + REFUSE_SLACK_MS)
                return fail("no-refusal", now - since);
            return 0;
        }
        if (r != S3_ARENA_REFUSED || now - since < S3_ARENA_WAIT_MS)
            return fail("early", now - since);
        if (s3_arena_state() || s3_play_pending() || !alive())
            return fail("refusal", 0);
        for (unsigned i = 0; i < GAP_BYTES / 4; ++i)
            if (pattern[i] != expected(pattern + i))
                return fail("refused-written", (uintptr_t)(pattern + i));
        go(REFUSE_DRAIN);
        return 0;
    }
    case REFUSE_DRAIN:
        if (alive()) {
            if (now_ms() - since > SETUP_MS)
                return fail("refuse-drain", 0);
            return 0;
        }
        after_music = LARGE_SELECT;
        go(AGAIN);
        return 0;
    case LARGE_SELECT:
    case LARGE_HOME:
    case LARGE_MUSIC:
    case LARGE_OPEN:
    case LARGE_SHOWN:
    case LARGE_CLOSED:
        return large();
    case CHANGE_OPEN:
    case CHANGE_LARGE:
    case CHANGE_TO_SMALL:
    case CHANGE_SMALL:
    case CHANGE_NOT:
    case CHANGE_DRAIN:
    case CHANGE_TO_LARGE:
    case FLASH_SMALL:
    case FLASH_CHANGE:
    case FLASH_LARGE:
    case KEPT_SMALL:
    case KEPT_LARGE:
    case CHANGE_CLOSED:
        return change();
    case CARD_APPS: {
        if (!s3_apps_look(s3_app_buffer(S3_APPS_WORK), false))
            return fail("console-scan", 0);
        static const char *const card_apps[] = {"gameboy", "snes", "sms", "pce"};
        for (unsigned i = 0; i < 4; ++i) {
            int k = s3_apps_find(card_apps[i]);
            if (k < 0 || s3_apps_app(k, "en").installed)
                return fail("console-source", i);
        }
        emit("@arena-card-apps\n");
        go(GAMEBOY);
        return 0;
    }
    case GAMEBOY:
        return console(GAMEBOY);
    case NES:
        return console(NES);
    case P8:
        return console(P8);
    case SNES:
        return console(SNES);
    case SMS:
        return console(SMS);
    case PCE:
        return console(PCE);
    case DONE:
        report();
        emit("@arena-ok\n");
        go(DONE + 1);
        return 0;
    default:
        return 0;
    }
}

bool s3_keys_init(void)
{
    return true;
}

bool s3_button(void)
{
    return false;
}

bool s3_keys_waiting(void)
{
    return false;
}

/* As input.c. */
bool s3_home_first(void)
{
    return false;
}

bool s3_key_event(keymap_t *map, int64_t now, os_key_t *out)
{
    (void)map;
    entered_us = now;
    entered_at = cycles();
    if (failed)
        return false;
    int key = session();
    *out = (os_key_t){.code = (uint16_t)key, .kind = OS_PRESS};
    return key != 0 && !failed;
}
