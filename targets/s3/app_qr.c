/* Static host for the QR application. No filesystem or persistent storage. */
#include <string.h>
#include "app.h"
#include "keys.h"
#include "gfx/assets.h"
#include "sumios/app.h"
#include "sumios/system.h"

extern const os_app_t app_qr;
static _Alignas(16) unsigned char state[8192];
static bool typing, active;

/* The QR app uses ca..cp and place. A draft can hold a six-byte cursor
 * record followed by the four-byte header and all four text fields. */
enum { SLOTS = 16, CAPACITY = 6 + 4 + 401 + 64 + 32 + 64 };
typedef struct {
    uint16_t size;
    unsigned char data[CAPACITY];
} value_t;
static value_t records[SLOTS + 1];

static value_t *lookup(const char *name)
{
    if (!strncmp(name, "place", 6))
        return records + SLOTS;
    if (name[0] == 'c' && name[1] >= 'a' && name[1] < 'a' + SLOTS && !name[2])
        return &records[name[1] - 'a'];
    return NULL;
}

size_t os_load(const char *name, void *data, size_t size)
{
    const value_t *v = lookup(name);
    if (!v || !v->size)
        return 0;
    if (size)
        memcpy(data, v->data, size < v->size ? size : v->size);
    return v->size;
}

bool os_save(const char *name, const void *data, size_t size)
{
    value_t *v = lookup(name);
    if (!v || size > CAPACITY)
        return false;
    if (size)
        memcpy(v->data, data, size);
    if (size < v->size)
        memset(v->data + size, 0, v->size - size);
    v->size = (uint16_t)size;
    return true;
}

const gfx_font_t *os_font(os_font_t font)
{
    return font == OS_FONT_12 || font == OS_FONT_12_BOLD ? &gfx_font_inter_12_600
                                                         : &gfx_font_inter_15_600;
}

const char *os_language(void)
{
    return "en";
}

void os_typing(bool on)
{
    typing = on;
}

bool s3_qr_typing(void)
{
    return typing;
}

/* This app ignores time and always returns OS_NEVER. */
bool s3_qr_open(void)
{
    if (active || app_qr.api != SUMIOS_API || app_qr.memory > sizeof state)
        return false;
    memset(state, 0, sizeof state);
    app_qr.open(state, 0);
    active = true;
    return true;
}

void s3_qr_close(void)
{
    if (active)
        app_qr.close(state);
    active = typing = false;
}

bool s3_qr_key(int key)
{
    if (!active || key <= 0 || key > UINT16_MAX)
        return false;
    switch (key) {
    case S3_KEY_LEFT: key = OS_KEY_LEFT; break;
    case S3_KEY_RIGHT: key = OS_KEY_RIGHT; break;
    case S3_KEY_UP: key = OS_KEY_UP; break;
    case S3_KEY_DOWN: key = OS_KEY_DOWN; break;
    }
    os_key_t k = {.code = (uint16_t)key, .kind = OS_PRESS};
    return app_qr.key(state, &k, 0);
}

void s3_qr_draw(gfx_surface_t *surface)
{
    if (active)
        app_qr.draw(state, surface, 0);
}

void s3_qr_reset(void)
{
    s3_qr_close();
    memset(state, 0, sizeof state);
    memset(records, 0, sizeof records);
}
