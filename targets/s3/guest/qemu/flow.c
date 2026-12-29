/* QEMU only. The boot menu of the packaged board on one disposable disk, by
 * keys alone: the first setup, the test guest copied from a virtual card and
 * started, its three short runs, the page that says so, the removal, and the
 * start after it, which waits in the window because the card has the file. */
#include "../page.h"
#include "../start.h"
#include "../system.h"
#include "../../app.h"
#include "../../boot/uart.h"
#include "../../bus.h"
#include "../../desktop.h"
#include "../../guard.h"
#include "../../home.h"
#include "../../keys.h"
#include "../../store.h"
#include "../../tests/card_model.h"
#include <string.h>

/* ---- A card with /firmware/guest.bin: FAT16, one sector a cluster ---- */

extern const uint8_t guest_on_card[], guest_on_card_end[];
enum { SECTORS = 16384, FAT = 64, ROOT = 1 + 2 * FAT, DATA = ROOT + 32, FOLDER = 2, FILE_AT = 3 };

static void put(uint8_t *p, uint32_t v, unsigned bytes)
{
    for (; bytes--; v >>= 8)
        *p++ = (uint8_t)v;
}

static void entry(uint8_t *p, const char *name, uint8_t kind, unsigned cluster, uint32_t size)
{
    memcpy(p, name, 11);
    p[11] = kind;
    put(p + 26, cluster, 2);
    put(p + 28, size, 4);
}

bool __wrap_model_sector(uint32_t lba, uint8_t out[512])
{
    uint32_t size = (uint32_t)(guest_on_card_end - guest_on_card), count = (size + 511) / 512;
    memset(out, 0, 512);
    if (lba >= SECTORS)
        return false;
    if (!lba) {
        out[0] = 0xeb;
        put(out + 11, 512, 2);
        out[13] = 1;
        put(out + 14, 1, 2);
        out[16] = 2;
        put(out + 17, 512, 2);
        put(out + 19, SECTORS, 2);
        put(out + 22, FAT, 2);
        put(out + 510, 0xaa55, 2);
    } else if (lba < ROOT) {
        unsigned first = (lba - 1) % FAT * 256;
        for (unsigned i = 0; i < 256; ++i) {
            unsigned c = first + i;
            if (c <= FOLDER || c == FILE_AT + count - 1)
                put(out + 2 * i, 0xffff, 2);
            else if (c < FILE_AT + count)
                put(out + 2 * i, c + 1, 2);
        }
    } else if (lba == ROOT) {
        entry(out, "FIRMWARE   ", 16, FOLDER, 0);
    } else if (lba == DATA) {
        entry(out, "GUEST   BIN", 32, FILE_AT, size);
    } else if (lba > DATA && lba <= DATA + count) {
        uint32_t at = (lba - DATA - 1) * 512;
        memcpy(out, guest_on_card + at, size - at < 512 ? size - at : 512);
    }
    return true;
}

/* ---- The keys ---- */

bool s3_button(void) { return false; }
bool s3_keys_waiting(void) { return false; }
bool s3_keys_init(void)
{
    s3_bus_init();
    return true;
}

enum { AWAIT = 0x8000, SAY = 0x9000, RESTART = 0xa000 }; /* AWAIT: a state of the page before the next key. */
static const int setup[] = {
    GO_HOME, S3_KEY_ENTER, S3_KEY_ENTER, 'l', 'o', 'n', 'd', 'o', 'n', S3_KEY_ENTER, S3_KEY_ENTER, GO_HOME,
    /* The first install asks once more, with Cancel selected. */
    GO_HOME, 'b', 'o', 'o', 't', S3_KEY_ENTER, AWAIT | LINK_GUEST_LIST, S3_KEY_DOWN, S3_KEY_ENTER,
    AWAIT | LINK_GUEST_FOUND, S3_KEY_ENTER, S3_KEY_RIGHT, S3_KEY_ENTER, AWAIT | LINK_GUEST_READY, SAY | 0,
    S3_KEY_ENTER,
};
static const int back[] = {
    AWAIT | LINK_GUEST_BACK, SAY | 1, S3_KEY_ENTER, /* Keep it. */
    GO_HOME, 'b', 'o', 'o', 't', S3_KEY_ENTER, AWAIT | LINK_GUEST_LIST, S3_KEY_UP, S3_KEY_UP, S3_KEY_DOWN,
    S3_KEY_BACKSPACE, S3_KEY_RIGHT, S3_KEY_ENTER, AWAIT | LINK_GUEST_LIST, SAY | 2, RESTART,
};
static const int over[] = {SAY | 3};

static const int *script;
static unsigned step, steps;

static const link_guest_t *view(void)
{
    return &((const guest_page_t *)s3_home_frame()->pictures)->view;
}

static void wrong(const char *what)
{
    emit(what);
    for (;;) {}
}

static void say(int what)
{
    switch (what) {
    case 0:
        if (!s3_guest_here() || !view()->here)
            wrong("!flow-ready\n");
        emit("@flow-ready\n");
        break;
    case 1:
        if (!s3_guest_here() || view()->why != LINK_GUEST_STOPPED)
            wrong("!flow-back\n");
        emit("@flow-back\n");
        break;
    case 2:
        if (s3_guest_here() || view()->here || view()->count != 1)
            wrong("!flow-removed\n");
        emit("@flow-removed\n");
        break;
    default:
        if (s3_guest_here() || s3_home_editing() || !s3_home_settings())
            wrong("!flow-over\n");
        emit("@flow-over\n");
    }
}

/* The next key, or 0 while the page works or the flash has something to write. */
static int next(void)
{
    if (!s3_guard_on() || s3_storage() == S3_PENDING || s3_home_guest_works())
        return 0;
    if (!script) {
        bool first = s3_home_editing(), here = s3_guest_here();
        script = first ? setup : here ? back : over;
        steps = first ? sizeof setup / sizeof *setup : here ? sizeof back / sizeof *back : 1;
    }
    if (step == steps)
        return 0;
    int now = script[step];
    if ((now & 0xf000) == AWAIT) {
        if (view()->state == LINK_GUEST_FAILED)
            wrong("!flow-failed\n");
        if (view()->state != (now & 0xff))
            return 0;
        ++step;
        return 0;
    }
    ++step;
    if ((now & 0xf000) == SAY) {
        say(now & 0xff);
        return 0;
    }
    if (now == RESTART)
        s3_restart();
    return now;
}

bool s3_key_event(keymap_t *map, int64_t now, os_key_t *out)
{
    (void)map;
    (void)now;
    int code = next();
    *out = (os_key_t){.code = (uint16_t)code, .kind = OS_PRESS};
    return code != 0;
}
