/* The card as a USB drive on a real board, RAM only. See README.md.
 *
 * drive.c, the USB class, the card driver and the file layer are the
 * system's. What else drive.c asks the system for is answered here as with
 * nothing open. This image writes nothing to the card itself: every block
 * that it gets is the computer's. */
#include "clock.c"
#include <string.h>
#include "boot/loader/sha256.h"
#include "card/blocks.h"
#include "card/files.h"
#include "card/volume.h"
#include "drive.h"
#include "net/portal.h"
#include "playback.h"
#include "sumios/system.h"
#include "store.h"
#include "transfer.h"
#include "usb/hid.h"
#include "usb/msc.h"
#include "usb/otg.h"
#include "voice.h"
#include "lines.h"

unsigned s3_ticks_us = 40;

/* --- The rest of the system, at rest --- */

static const live_play_t nothing;
const live_play_t *const s3_play = &nothing;
bool s3_play_scanning(void) { return false; }
void s3_play_stop(void) {}
bool s3_hid_pending(void) { return false; }
bool s3_portal_pending(void) { return false; }
const s3_portal_view_t *s3_portal(void)
{
    static const s3_portal_view_t closed;
    return &closed;
}
const s3_transfer_view_t *s3_transfer(void)
{
    static const s3_transfer_view_t closed;
    return &closed;
}
const voice_t *s3_voice(void)
{
    static const voice_t closed;
    return &closed;
}
enum s3_storage s3_storage(void) { return S3_RAM; }
const char *s3_app_id(void) { return ""; }
bool os_time(os_time_t *out)
{
    (void)out;
    return false;
}

/* --- The card, only read --- */

#ifdef LOOK
static void look(void)
{
    uint32_t space = 0, total = 0, from = crystal_ticks();
    bool known = os_space(&space, &total);
    begin("card", NULL);
    num("us", (crystal_ticks() - from) / 16);
    num("known", known);
    num("error", os_error());
    num("foreign", s3_card_foreign());
    num("free", space);
    num("total", total);
    end();
    static os_entry_t e;
    os_folder_t *root = known ? os_folder_open("/") : NULL;
    for (unsigned i = 0; root && i < 200 && os_folder_next(root, &e); ++i) {
        begin("entry", NULL);
        num("folder", e.folder);
        num("size", e.size);
        add(" name=");
        add(e.name);
        end();
        s3_ram_progress();
    }
    if (root)
        os_folder_close(root);
    s3_files_release();
}
#else

/* --- Time --- */

/* Milliseconds that wrap at 32 bits. The crystal's ticks wrap after 268 s. */
static uint32_t ms(void)
{
    static uint32_t last, rest, count;
    uint32_t t = crystal_ticks();
    rest += t - last;
    last = t;
    count += rest / 16000;
    rest %= 16000;
    s3_ram_progress();
    return count;
}

static void nap(uint32_t time)
{
    uint32_t from = ms();
    while (ms() - from < time) {}
}

/* --- What the computer asks for --- */

enum { FIRST = 72, LIMIT_MS = 240000, AWAY_MS = 10000, ALONE_MS = 30000 };
static struct {
    uint32_t at;
    uint8_t kind, bytes[8];
} asked[FIRST];
static unsigned requests;
static uint16_t commands[256];
static uint32_t started;
static const otg_function_t *drive;

static void note(char kind, const uint8_t bytes[8])
{
    if (requests < FIRST) {
        asked[requests].at = ms() - started;
        asked[requests].kind = (uint8_t)kind;
        memcpy(asked[requests].bytes, bytes, 8);
    }
    ++requests;
}

static int setup(const uint8_t packet[8], uint8_t reply[USB_CONTROL])
{
    int n = drive->setup(packet, reply);
    note(n == USB_STALL ? 's' : 'S', packet);
    return n;
}

static void reset(void)
{
    note('R', (const uint8_t[8]){0});
    drive->reset();
}

static void suspend(bool on)
{
    note('Z', (const uint8_t[8]){on});
    drive->suspend(on);
}

/* A command block has 31 bytes: the length asked for at 8, the command at 15. */
static void receive(const uint8_t *packet, unsigned count)
{
    if (count == 31 && !memcmp(packet, "USBC", 4)) {
        const uint8_t bytes[8] = {packet[15], packet[17], packet[18], packet[19], packet[20],
                                  packet[8], packet[9], packet[10]};
        if (commands[packet[15]]++ < 4)
            note('C', bytes);
    }
    drive->receive(packet, count);
}

/* The linker puts these between the class and the controller. */
bool __real_otg_start(const otg_function_t *function);
bool __wrap_otg_start(const otg_function_t *function);
bool __wrap_otg_start(const otg_function_t *function)
{
    static otg_function_t between;
    drive = function;
    between = *function;
    between.setup = setup;
    between.reset = reset;
    between.suspend = suspend;
    between.receive = receive;
    return __real_otg_start(&between);
}

/* --- The drive --- */

static struct {
    uint32_t at, kb;
    uint8_t state, why;
} turns[24];
static unsigned changes;
static msc_view_t seen;
static uint32_t longest, passes;

static void lend(void)
{
    link_drive_t old = {.state = UINT8_MAX};
    uint32_t away = 0;
    started = ms();
    s3_drive_give();
    for (;;) {
        uint32_t now = ms(), from = crystal_ticks();
        s3_drive_step(now);
        uint32_t took = crystal_ticks() - from;
        if (took > longest)
            longest = took;
        ++passes;
        link_drive_t v = *s3_drive();
        if (v.state != old.state || v.why != old.why) {
            if (changes < sizeof turns / sizeof *turns) {
                turns[changes].at = now - started;
                turns[changes].kb = v.written;
                turns[changes].state = v.state;
                turns[changes].why = v.why;
            }
            ++changes;
            away = now;
        }
        old = v;
        if (v.state == LINK_DRIVE_BACK || v.state == LINK_DRIVE_FAILED)
            return;
        if (v.state >= LINK_DRIVE_WAITING && v.state <= LINK_DRIVE_QUIET)
            seen = msc_view();
        /* As the owner's Enter. */
        if ((v.state == LINK_DRIVE_QUIET && now - away >= AWAY_MS) || now - started >= LIMIT_MS ||
            (v.state == LINK_DRIVE_WAITING && now - away >= ALONE_MS))
            s3_drive_take();
        if (s3_drive_wait())
            while (ms() == now) {}
    }
}

/* What is on the card now, read by our own files. */
static struct {
    bool there, whole;
    uint32_t size, digest[8];
} file;

static void check(void)
{
    static uint8_t bytes[4096];
    os_entry_t e;
    file.there = os_look("/sumi-usb-test.bin", &e);
    os_file_t *f = file.there ? os_open("/sumi-usb-test.bin", OS_READ) : NULL;
    if (!f)
        return;
    s3_sha256_t hash;
    s3_sha256_begin(&hash);
    for (size_t n; (n = os_read(f, bytes, sizeof bytes)) != 0; file.size += n) {
        s3_sha256_add(&hash, bytes, n);
        s3_ram_progress();
    }
    file.whole = file.size == e.size;
    os_close(f);
    uint8_t digest[32];
    s3_sha256_end(&hash, digest);
    for (unsigned i = 0; i < 8; ++i)
        file.digest[i] = (uint32_t)digest[4 * i] << 24 | (uint32_t)digest[4 * i + 1] << 16 |
                         (uint32_t)digest[4 * i + 2] << 8 | digest[4 * i + 3];
    s3_files_release();
}

/* A hang stays for a debugger to look at. The ROM leaves MWDT0 in its flash
 * start mode, bit 14, and a third of a second after the pins went back to USB
 * Serial/JTAG that restarted the board, report and all. S3 TRM ch. 13. */
static void unwatched(void)
{
    volatile uint32_t *rtc = (volatile uint32_t *)0x60008000;
    rtc[0xb0 / 4] = 0x50d83aa1;
    rtc[0x98 / 4] &= ~(1u << 31 | 1u << 12);
    rtc[0xb0 / 4] = 0;
    rtc[0xb8 / 4] = 0x8f1d312a;
    rtc[0xb4 / 4] |= 1u << 31;
    rtc[0xb8 / 4] = 0;
    volatile uint32_t *group = (volatile uint32_t *)0x6001f000;
    group[0x64 / 4] = 0x50d83aa1;
    group[0x48 / 4] = 0;
    group[0x64 / 4] = 0;
}

static void report(void)
{
    lines = 0;
    usb_send("\n@report\n");
    for (unsigned i = 0; i < changes && i < sizeof turns / sizeof *turns; ++i) {
        begin("state", NULL);
        num("ms", turns[i].at);
        num("state", turns[i].state);
        num("why", turns[i].why);
        num("kb", turns[i].kb);
        end();
    }
    for (unsigned i = 0; i < requests && i < FIRST; ++i) {
        const uint8_t *b = asked[i].bytes;
        begin("asked", NULL);
        num("ms", asked[i].at);
        add(" ");
        add((const char[]){(char)asked[i].kind, 0});
        for (unsigned j = 0; j < 8; ++j) {
            add(" ");
            hex(b[j], 2);
        }
        end();
    }
    for (unsigned i = 0; i < 256; ++i)
        if (commands[i]) {
            begin("command", NULL);
            num("code", i);
            num("count", commands[i]);
            end();
        }
    begin("drive", NULL);
    num("changes", changes);
    num("requests", requests);
    num("commands", seen.commands);
    num("read", seen.read);
    num("written", seen.written);
    num("passes", passes);
    num("longest_us", longest / 16);
    end();
    begin("file", NULL);
    num("there", file.there);
    num("whole", file.whole);
    num("size", file.size);
    end();
    begin("sha256", NULL);
    add(" ");
    for (unsigned i = 0; i < 8; ++i)
        hex(file.digest[i], 8);
    end();
}
#endif

void probe(void)
{
    s3_ticks_us = s3_clock_start();
    usb_send("\n@drive-probe\n");
    begin("start", NULL);
    num("mhz", s3_ticks_us);
    end();
#ifdef LOOK
    look();
    usb_send("@done\n");
    for (uint32_t from = crystal_ticks();;) {
        s3_ram_progress();
        if (crystal_ticks() - from > 16000000) {
            from = crystal_ticks();
            usb_send("@alive\n");
        }
    }
#else
    if (s3_ticks_us != 240) {
        usb_send("@refused\n");
        for (;;)
            s3_ram_progress();
    }
    unwatched();
    usb_send("@lending\n");
    nap(1500); /* The computer lets go of the port. */
    lend();
    check();
    for (;;) {
        /* Only for a computer that reads: a full FIFO would lose lines. */
        volatile uint32_t *status = (volatile uint32_t *)0x60038004;
        usb_send("@back\n");
        nap(200);
        if (*status & 2) {
            report();
            usb_send("@done\n");
        }
        nap(800);
    }
#endif
}
