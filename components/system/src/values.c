#include "values.h"

#include <stdio.h>
#include <string.h>

#include "sumios/system.h"
#include "nvs.h"
#include "system/catalog.h"
#include "system/services.h"

enum { NAME = 16, VALUE_MAX = 1024 };

/* Values waiting in the room, one after the other, each padded to 4 bytes. */
typedef struct {
    char name[NAME];
    uint16_t size;
} record_t;

static const char PARTITION[] = "settings";
static uint8_t *room;
static uint32_t used;
static char space[16]; /* "app-" and the CRC of the id: NVS allows 15 characters. */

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
        nvs_set_blob(store, r->name, r + 1, r->size);
    }
    nvs_commit(store);
    nvs_close(store);
    used = 0;
}

static bool named(const char *name)
{
    size_t n = strnlen(name, NAME);
    return n && n < NAME;
}

bool os_save(const char *name, const void *data, size_t size)
{
    if (!named(name) || size > VALUE_MAX)
        return false;
    app_hold();
    record_t *old = find(name);
    if (old) {
        uint32_t at = (uint32_t)((uint8_t *)old - room), n = length(old);
        memmove(old, room + at + n, used - at - n);
        used -= n;
    }
    record_t r = {.size = (uint16_t)size};
    strcpy(r.name, name);
    if (used + length(&r) > VALUES_ROOM)
        values_flush();
    if (used + length(&r) > VALUES_ROOM) {
        app_release();
        return false; /* The settings partition could not be opened. */
    }
    memcpy(room + used, &r, sizeof r);
    memcpy(room + used + sizeof r, data, size);
    used += length(&r);
    app_release();
    return true;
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
