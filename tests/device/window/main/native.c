/* Exercises both aliases of the production mapping using two test programs
 * with the same link addresses. Only for disposable emulator disks. */
#include <stdarg.h>
#include "window.h"
#include "../app/work.h"
#include "boot/catalog/scan.h"
#include "boot/mapper.h"
#include "boot/uart.h"
#include "boot/loader/trial.h"

static struct app_header head;
static unsigned messages;
static const char *reported;
static uint32_t reported_global, reported_quotient;
static uint8_t input[1024];
static uint16_t left[1024], right[1024];

static void say(const char *format, ...)
{
    if (!format || memcmp(format, "app: %s", 7))
        return;
    va_list ap;
    va_start(ap, format);
    reported = va_arg(ap, const char *);
    reported_global = va_arg(ap, unsigned);
    reported_quotient = va_arg(ap, unsigned);
    va_end(ap);
    ++messages;
}

static uint32_t twice(uint32_t x)
{
    return x * 2;
}

static uint32_t callback(uint32_t (*f)(uint32_t), uint32_t x)
{
    uint32_t address = (uint32_t)f;
    if (address < APP_CODE + sizeof head || address >= head.text_end)
        return UINT32_MAX;
    return f(x);
}

static const struct sys gates = {APP_ABI, say, twice, callback};

static const char *open_page(unsigned page)
{
    extern int rom_read(uint32_t, uint32_t *, int32_t);
    uint32_t offset = S3_APPS + page * APP_WINDOW;
    if (rom_read(offset, (uint32_t *)&head, sizeof head))
        return "read";
    const char *error = window_header(&head);
    if (error)
        return error;
    map_flash_pages((APP_CODE - 0x42000000) / APP_WINDOW, offset, 1);
    error = window_verify(&head, (const uint8_t *)APP_CONST);
    if (!error)
        window_load(&head);
    return error;
}

static bool check(unsigned page)
{
    static const char *const names[2] = {APP_NAME_A, APP_NAME_B};
    static const uint8_t table[2][16] = {APP_TABLE_A, APP_TABLE_B};
    const char *error = open_page(page);
    if (error) {
        emit(error);
        return false;
    }
    app_entry *entry = (app_entry *)head.entry;
    struct app_io io = {.num = 0x0123456789abcdefull, .den = 1000003, .n = 40};
    uint32_t (*identity)(uint32_t) = page ? app_identity_b : app_identity_a;
    if (entry(&gates, APP_HELLO, &io) || io.identity != identity(7))
        return false;
    messages = 0;
    uint32_t sum = 0, table_sum = 0;
    for (unsigned i = 0; names[page][i]; ++i)
        sum += names[page][i];
    for (unsigned i = 0; i < io.n; ++i)
        table_sum += table[page][i & 15] * (i + 1);
    for (unsigned attempt = 0; attempt < 2; ++attempt) {
        io.pick = attempt;
        if (entry(&gates, APP_CHECK, &io) || messages != attempt + 1 ||
            io.name_len != strlen(names[page]) || (uint32_t)io.name < APP_CONST ||
            (uint32_t)io.name > APP_CONST + head.size - io.name_len - 1 ||
            memcmp(io.name, names[page], io.name_len + 1) || io.name_sum != sum ||
            io.copy_sum != sum || io.table_sum != table_sum || io.twice != 42 ||
            io.pointer != (attempt ? 27 : identity(9)) || io.back != identity(5) ||
            io.global_before != APP_GLOBAL + attempt || io.global_after != io.global_before + 1 ||
            io.bss_dirty != attempt * 1020 || io.bss_sum != 4 * 255 * 128 ||
            io.quotient != io.num / io.den || io.remainder != io.num % io.den ||
            reported != io.name || reported_global != io.global_after ||
            reported_quotient != (uint32_t)io.quotient)
            return false;
    }
    io.src = input;
    io.dst = right;
    io.n = sizeof input;
    for (unsigned i = 0; i < io.n; ++i)
        input[i] = i * 19 + page;
    uint32_t result = work(left, input, io.n);
    return !entry(&gates, APP_TIME, &io) && io.value == result && io.cycles &&
           !memcmp(left, right, sizeof left);
}

void probe(void)
{
    for (unsigned i = 0; i < 100; ++i) {
        if (!check(i % 2)) {
            emit("!window-execute\n");
            return;
        }
    }
    emit("@window-mapped-100\n");
    /* A corrupted byte, then two images with wrapped sizes. */
    const char *error = open_page(2);
    if (!error || memcmp(error, "CRC", 4)) {
        emit("!window-crc\n");
        return;
    }
    emit("@window-crc\n");
    if (!open_page(3) || !open_page(4) || !check(0)) {
        emit("!window-bounds\n");
        return;
    }
    s3_confirm_boot();
    emit("@window-done\n");
}
