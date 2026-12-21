/* The board's launch checks and app window on a fixture partition: a
 * four-page package, a one-page package, copies of the four-page one with
 * one changed byte on each page, and a copy in the last pages. Only for
 * disposable emulator disks. */
#include "boot/catalog/map.h"
#include "boot/catalog/scan.h"
#include "boot/mapper.h"
#include "boot/uart.h"
#include "boot/loader/trial.h"
#include "system/catalog.h"
#include "fixture_pins.h"
#include "table.h"

enum {
    PAGE = (OS_APP_DATA & 0x1ffffff) / OS_APP_PAGE, /* MMU entry 256. */
    INVALID = 1u << 14,
    WIDE_AT = S3_APPS, NARROW_AT = S3_APPS + 4 * OS_APP_PAGE,
    CHANGED_AT = S3_APPS + 5 * OS_APP_PAGE, /* Four copies, one changed page each. */
    LAST_AT = S3_END - 4 * OS_APP_PAGE,
};
_Static_assert(PAGE == 256, "app window at MMU entry 256");

static unsigned launches; /* Also gives the image a BSS for start.S. */

static const uint8_t *window(uint32_t offset, unsigned pages)
{
    map_app_window(PAGE, offset, pages, CATALOG_PAGES_MAX);
    return (const uint8_t *)OS_APP_DATA;
}

static uint32_t entry(unsigned i)
{
    return ((volatile uint32_t *)0x600c5000)[PAGE + i];
}

static uint32_t cycles(void)
{
    uint32_t c;
    __asm__ volatile("rsr.ccount %0" : "=a"(c));
    return c;
}

static void number(const char *label, uint32_t value)
{
    char line[48];
    unsigned n = 0;
    while (*label)
        line[n++] = *label++;
    char digits[10];
    unsigned k = 0;
    do {
        digits[k++] = '0' + value % 10;
        value /= 10;
    } while (value);
    while (k)
        line[n++] = digits[--k];
    line[n++] = '\n';
    line[n] = 0;
    emit(line);
}

static bool window_is(uint32_t offset, unsigned pages)
{
    for (unsigned i = 0; i < CATALOG_PAGES_MAX; ++i)
        if (entry(i) != (i < pages ? offset / OS_APP_PAGE + i : INVALID))
            return false;
    return true;
}

/* Opens the mapped app and checks the sum it read over all its constants,
 * the last word through the data alias, and where its code and data lie. */
static bool runs(const image_t *pin, uint32_t at, uint32_t words)
{
    const os_app_t *app = s3_map_package(pin, at, 0, window);
    uint32_t pages = (pin->size + OS_APP_PAGE - 1) / OS_APP_PAGE;
    if (!app || !window_is(at, pages))
        return false;
    fixture_t f = {0};
    ++launches;
    app->open(&f, 0);
    uint32_t last_page = OS_APP_PAGE * (pages - 1);
    bool ok = f.sum == fixture_sum(words) && f.last == WORD(words - 1) && *f.end == f.last &&
              app->draw(&f, NULL, 0) == f.sum && !app->key(&f, NULL, 0) &&
              (uint32_t)app->draw >= OS_APP_CODE + last_page &&
              (uint32_t)app->open >= OS_APP_CODE + last_page &&
              (uint32_t)f.end < OS_APP_DATA + pin->size;
    app->close(&f);
    return ok;
}

void probe(void)
{
    emit("@multipage-start\n");
    /* The cost of the launch checks alone: mapping and hashing. */
    uint32_t start = cycles();
    bool mapped = s3_map_package(&wide_pin, WIDE_AT, 0, window) != NULL;
    uint32_t wide_cycles = cycles() - start;
    start = cycles();
    mapped = mapped && s3_map_package(&narrow_pin, NARROW_AT, 0, window) != NULL;
    uint32_t narrow_cycles = cycles() - start;
    if (!mapped || !runs(&wide_pin, WIDE_AT, WIDE_WORDS) || (uint32_t)wide_pin.size <= 3 * OS_APP_PAGE) {
        emit("!wide\n");
        return;
    }
    emit("@wide-mapped\n");
    if (!runs(&narrow_pin, NARROW_AT, NARROW_WORDS) || entry(1) != INVALID || entry(3) != INVALID) {
        emit("!narrow\n");
        return;
    }
    emit("@narrow-mapped\n");
    number("multipage: map cycles wide ", wide_cycles);
    number("multipage: map cycles narrow ", narrow_cycles);

    for (unsigned i = 0; i < 20; ++i)
        if (!runs(&wide_pin, WIDE_AT, WIDE_WORDS) || !runs(&narrow_pin, NARROW_AT, NARROW_WORDS)) {
            emit("!relaunch\n");
            return;
        }
    emit("@relaunch-20\n");

    /* Each copy carries a valid catalog CRC. Only the pin refuses it. */
    for (unsigned page = 0; page < 4; ++page) {
        uint32_t at = CHANGED_AT + page * 4 * OS_APP_PAGE;
        if (!runs(&wide_pin, WIDE_AT, WIDE_WORDS) || s3_map_package(&wide_pin, at, 0, window) ||
            !window_is(0, 0)) {
            emit("!changed-page\n");
            return;
        }
    }
    emit("@changed-pages-refused\n");

    /* The last four pages fit; one page later crosses the partition end. */
    if (!runs(&wide_pin, LAST_AT, WIDE_WORDS) ||
        s3_map_package(&wide_pin, LAST_AT + OS_APP_PAGE, 0, window) || !window_is(0, 0) ||
        s3_map_package(&wide_pin, S3_END, 0, window) || !window_is(0, 0) ||
        !runs(&wide_pin, WIDE_AT, WIDE_WORDS)) {
        emit("!end\n");
        return;
    }
    emit("@end-refused\n");
    number("multipage: launches ", launches);
    s3_confirm_boot();
    emit("@multipage-done\n");
}
