#include "values.h"

#include <stdio.h>
#include <string.h>

#include "sumios/system.h"
#ifndef SUMIOS_HOST_TEST
#include "nvs.h"
#endif
#include "system/catalog.h"
#include "system/services.h"

enum {
    NAME = 16,
    VALUE_MAX = 1024,
    ENTRY = 32, /* NVS stores in entries of 32 bytes, 126 to a page. */
    /* Two pages stay free for the system's own settings and for what NVS leaves unused at the
     * end of a page. */
    RESERVE = 2 * 126,
};

/* Values waiting in the room, one after the other, each padded to 4 bytes. */
typedef struct {
    char name[NAME];
    uint16_t size;
} record_t;

static const char PARTITION[] = "settings";
static uint8_t *room;
static uint32_t used;
static char space[16]; /* "app-" and the CRC of the id: NVS allows 15 characters. */
static bool lost;      /* A value did not fit when it was written. */

static uint32_t length(const record_t *r)
{
    return (sizeof *r + r->size + 3) & ~3u;
}

static record_t *find(const char *name)
{
    for (uint32_t at = 0; at < used; at += length((record_t *)(void *)(room + at))) {
        record_t *r = (record_t *)(void *)(room + at);
        if (!strcmp(r->name, name))
            return r;
    }
    return NULL;
}

void values_start(uint8_t *where, const char *id)
{
    room = where;
    used = 0;
    lost = false;
    snprintf(space, sizeof space, "app-%08lx", (unsigned long)catalog_crc(0, id, strlen(id)));
}

bool values_waiting(void)
{
    return used;
}

void values_flush(void)
{
    nvs_handle_t store;
    if (!used || nvs_open_from_partition(PARTITION, space, NVS_READWRITE, &store) != ESP_OK)
        return;
    for (uint32_t at = 0; at < used; at += length((record_t *)(void *)(room + at))) {
        const record_t *r = (const record_t *)(const void *)(room + at);
        if (r->size)
            lost |= nvs_set_blob(store, r->name, r + 1, r->size) != ESP_OK;
        else
            nvs_erase_key(store, r->name);
    }
    lost |= nvs_commit(store) != ESP_OK;
    nvs_close(store);
    used = 0;
}

static bool named(const char *name)
{
    size_t n = strnlen(name, NAME);
    return n && n < NAME;
}

/* Entries a value takes at least: a header, its data and an index. One of size 0 is taken away. */
static uint32_t entries(uint32_t size)
{
    return size ? (size + ENTRY - 1) / ENTRY + 2 : 0;
}

/* Whether the store has room for what waits, with `size` bytes in place of `name`. A value that was
 * lost since the last call makes it say no once. */
static bool fits(const char *name, size_t size)
{
    nvs_stats_t stats;
    if (!size)
        return true;
    if (lost || nvs_get_stats(PARTITION, &stats) != ESP_OK) {
        lost = false;
        return false;
    }
    uint32_t need = entries(size) + RESERVE;
    for (uint32_t at = 0; at < used; at += length((record_t *)(void *)(room + at))) {
        const record_t *r = (const record_t *)(const void *)(room + at);
        if (strcmp(r->name, name))
            need += entries(r->size);
    }
    return need <= stats.available_entries;
}

static bool keep(const char *name, const void *data, size_t size)
{
    if (!fits(name, size))
        return false;
    record_t *old = find(name);
    record_t r = {.size = (uint16_t)size};
    /* A larger replacement can force a flush. Keep the last accepted value
     * in the queue until the settings partition can actually be opened. */
    if (used - (old ? length(old) : 0) + length(&r) > VALUES_ROOM) {
        values_flush();
        if (used)
            return false;
    } else if (old) {
        uint32_t at = (uint32_t)((uint8_t *)old - room), n = length(old);
        memmove(old, room + at + n, used - at - n);
        used -= n;
    }
    strcpy(r.name, name);
    memcpy(room + used, &r, sizeof r);
    if (size)
        memcpy(room + used + sizeof r, data, size);
    used += length(&r);
    return true;
}

bool os_save(const char *name, const void *data, size_t size)
{
    if (!named(name) || size > VALUE_MAX)
        return false;
    app_hold();
    bool kept = keep(name, data, size);
    app_release();
    return kept;
}

void os_forget(const char *name)
{
    if (!named(name))
        return;
    app_hold();
    keep(name, NULL, 0);
    app_release();
}

size_t os_load(const char *name, void *data, size_t size)
{
    if (!named(name))
        return 0;
    app_hold();
    const record_t *r = find(name);
    size_t n = 0;
    if (r) {
        n = r->size;
        memcpy(data, r + 1, n < size ? n : size);
    } else {
        nvs_handle_t store;
        uint8_t value[VALUE_MAX];
        if (nvs_open_from_partition(PARTITION, space, NVS_READONLY, &store) == ESP_OK) {
            n = sizeof value;
            if (nvs_get_blob(store, name, value, &n) != ESP_OK)
                n = 0;
            memcpy(data, value, n < size ? n : size);
            nvs_close(store);
        }
    }
    app_release();
    return n;
}
