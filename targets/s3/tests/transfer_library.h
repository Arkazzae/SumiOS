/* What a transferred package meets on the device: the library on a partition
 * in RAM, the owner's list in the settings store on the NOR model, the app
 * page. For the bridge and for test_transfer_apps.c. */
#pragma once
#include "../transfer.h"
#include "../card/install.h"
#include "../card/permit.h"
#include "../store.h"
#include "../svc/settings.h"
#include "files_disk.h"
#include "nor.h"
#include "sumios/system.h"
#include <assert.h>
#include <string.h>

enum { PAGES = 3, FUNCTIONS = 50 }; /* The last page is the shelf. */
static _Alignas(16) uint8_t part[PAGES * OS_APP_PAGE], app_page[OS_APP_PAGE], state[S3_APPS_STATE];
static long power = -1;  /* Changes of flash until they stop in the middle of one, or -1. */
static bool power_back;  /* Only that one failed. */
static long changes;
static void (*on_change)(void);

void s3_notify_gone(const char *id);
void s3_notify_gone(const char *id) { (void)id; }

/* The bytes of a change that still happen. */
static unsigned powered(unsigned n)
{
    if (!changes++ && on_change)
        on_change();
    if (power < 0)
        return n;
    if (!power)
        return 0;
    if (--power)
        return n;
    if (power_back)
        power = -1;
    return n / 2;
}

static bool part_read(uint32_t at, void *out, unsigned n)
{
    memcpy(out, part + at, n);
    return true;
}

static bool part_program(uint32_t at, const void *bytes, unsigned n)
{
    const uint8_t *b = bytes;
    unsigned end = powered(n);
    for (unsigned i = 0; i < end; ++i)
        part[at + i] &= b[i];
    return end == n;
}

static bool part_erase(uint32_t at)
{
    unsigned end = powered(S3_SECTOR);
    memset(part + at, 0xff, end);
    return end == S3_SECTOR;
}

/* The signed list has one package. */
static struct {
    char id[16];
    uint32_t size;
    uint8_t sha256[32];
} official;

static bool listed(const uint8_t *sha256, uint32_t size, char *id)
{
    if (size != official.size || memcmp(sha256, official.sha256, 32))
        return false;
    memcpy(id, official.id, sizeof official.id);
    return true;
}

static bool named(const char *id, uint32_t size)
{
    return !strcmp(id, official.id) && (!size || size == official.size);
}

static bool each(void (*entry)(void *context, const official_entry_t *entry), void *context)
{
    official_entry_t e = {.kind = OFFICIAL_APP, .size = official.size};
    memcpy(e.id, official.id, sizeof official.id);
    memcpy(e.sha256, official.sha256, 32);
    if (*e.id)
        entry(context, &e);
    return true;
}

static const os_app_t *map(const image_t *pin, uint32_t address)
{
    static const os_app_t app = {.api = SUMIOS_API};
    (void)pin;
    (void)address;
    return &app;
}

static void *memory(void)
{
    return state;
}

static const s3_apps_board_t board = {
    .flash = {part, PAGES, part_read, part_program, part_erase},
    .map = map, .listed = listed, .named = named, .each = each, .says = permit_says, .allowed = permit_has,
    .memory = memory,
};

/* A start of the device: what was not flushed is gone. */
static void start(void)
{
    static _Alignas(4) uint8_t scratch[S3_STORE_SCRATCH];
    power = -1;
    reset_io();
    bool mounted = s3_store_mount(scratch, sizeof scratch);
    assert(mounted);
    (void)mounted;
    s3_apps_start(&board, FUNCTIONS);
}

static void blank(void)
{
    memset(part, 0xff, sizeof part);
    memset(disk, 0xff, sizeof disk);
    start();
}

/* install.c also takes away an app's account, which nothing here does. */
bool settings_files(const char *id, const os_package_t *package)
{
    (void)id;
    (void)package;
    return false;
}

bool settings_forget(const char *id, const os_package_t *package)
{
    (void)id;
    (void)package;
    return true;
}

void settings_gone(const char *id)
{
    (void)id;
}

const char *os_language(void)
{
    return "en";
}

bool os_time(os_time_t *time)
{
    (void)time;
    return false;
}
