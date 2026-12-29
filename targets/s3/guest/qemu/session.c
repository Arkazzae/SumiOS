/* QEMU only. A system that is nothing but the way to a guest: it installs the
 * one that disk.py left in the library's last pages, starts it, and takes it
 * away once it is back. The flash is the product's (flash.c), and so is all
 * of the guest's code. */
#include "../system.h"
#include "../start.h"
#include "../../boot/loader/trial.h"
#include "../../boot/uart.h"
#include "../../flash.h"
#include <string.h>

enum { FILE_AT = 0x780000 };
extern int rom_read(uint32_t, uint32_t *, int32_t);

static guest_file_t file;
static guest_install_t in;
static uint32_t piece[1024];
static uint8_t before[GUEST_FLASH_PAGE], now[GUEST_FLASH_PAGE];

void s3_apps_taken(unsigned pages)
{
    emit(pages ? "!pages\n" : "@pages\n");
}

void s3_restart(void)
{
    *S3_STOPS = s3_stops_word(S3_WANTED);
    *(volatile uint32_t *)0x60008000 |= 1u << 31;
    for (;;) {}
}

/* The file once, for each of the two readings. The table says its length. */
static bool each(uint32_t size, bool write)
{
    for (uint32_t at = 0; at < size; at += sizeof piece) {
        uint32_t n = size - at < sizeof piece ? size - at : sizeof piece;
        if (rom_read(FILE_AT + at, piece, sizeof piece) ||
            !(write ? guest_install_feed(&in, piece, n) : guest_file_feed(&file, piece, n)))
            return false;
    }
    return true;
}

static const char *install(void)
{
    uint32_t size;
    int more;
    if (rom_read(FILE_AT - 4, &size, 4))
        return "!size\n";
    guest_file_begin(&file, size);
    if (!each(size, false) || guest_file_end(&file) != GUEST_OK)
        return "!file\n";
    if (guest_place(&file, OTA_B + OTA_LIMIT) != GUEST_OK)
        return "!place\n";
    if (!guest_install_begin(&in, &file, &s3_guest_io, "test.bin") || !each(size, true))
        return "!write\n";
    while ((more = guest_install_erase(&in)) > 0) {}
    return more || !guest_install_end(&in) ? "!end\n" : NULL;
}

void probe(void)
{
    s3_guest_boot();
    s3_confirm_boot();
    uint32_t back = s3_guest_back();
    s3_guest_start();
    if (!back && !s3_guest_here()) {
        /* An update has no business in the guest's place, nor before it. */
        const char *why = install();
        if (why) {
            emit(why);
            return;
        }
        s3_guest_start();
        uint32_t word = 0;
        if (!s3_guest_here() || s3_slot_io.erase(OTA_B) || s3_slot_io.erase(OTA_META_B) ||
            s3_guest_io.program(OTA_A, &word, 4) || s3_guest_io.erase(GUEST_END - 1)) {
            emit("!guard\n");
            return;
        }
        emit("@installed\n");
        s3_guest_open();
        emit("!open\n");
        return;
    }
    if (back != GUEST_BACK_STOPPED || !s3_guest_here()) {
        emit("!back\n");
        return;
    }
    emit("@back\n");
    if (!s3_guest_io.read(GUEST_SAVED, before, sizeof before) || !guest_remove(&s3_guest_io) ||
        !s3_guest_io.read(GUEST_TABLE, now, sizeof now) || memcmp(before, now, sizeof now)) {
        emit("!remove\n");
        return;
    }
    s3_guest_start();
    emit(s3_guest_here() || s3_guest_open() || !s3_slot_io.erase(OTA_B) ? "!there\n" : "@removed\n");
}
