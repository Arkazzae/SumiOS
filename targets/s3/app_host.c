/* One active app owns the shared state and the mapped page until close. */
#include <string.h>
#include "app.h"
#include "keys.h"
#include "store.h"
#include "preferences.h"
#include "gfx/assets.h"
#include "sumios/app.h"
#include "sumios/system.h"
#ifdef S3_BOOT_APPS
#include "card/files.h"
#include "civil.h"
#include "ir.h"
#include "pcm.h"
#include "playback.h"
#include "vault.h"
#endif

#if defined(S3_BOOT_APPS) && !defined(HOST)
#include "boot/catalog/xip.h"
#include "package.h"
#else
extern const os_app_t app_qr;
#ifdef S3_BOOT_APPS
#define S3_PACKAGE(name, key) extern const os_app_t app_##name;
#include "boot/catalog/apps.inc"
#undef S3_PACKAGE
#endif
#endif
#ifdef S3_BOOT_APPS
/* Inactive app memory doubles as a full-page card staging buffer.
 * App state itself is always restricted to the SDK's 48 KiB. */
#ifdef S3_FLASH_STORE
static _Alignas(16) unsigned char state[OS_APP_PAGE];
#else
static _Alignas(16) unsigned char state[OS_MEMORY_MAX];
#endif
static const char *namespace;
#else
static _Alignas(16) unsigned char state[8192];
#endif
static const os_app_t *active;
static const os_tilt_t *reading;
static bool typing;

#ifdef S3_BOOT_APPS
const char *s3_app_id(void)
{
    return active ? (namespace ? namespace : "qr") : "";
}
#endif

size_t os_load(const char *name, void *data, size_t size)
{
#ifdef S3_BOOT_APPS
    if (namespace)
        return s3_app_load(namespace, name, data, size);
#endif
    return s3_load(s3_qr_key(name), data, size);
}

bool os_save(const char *name, const void *data, size_t size)
{
#ifdef S3_BOOT_APPS
    if (namespace)
        return s3_app_save(namespace, name, data, size);
#endif
    return s3_save(s3_qr_key(name), data, size);
}

void os_forget(const char *name)
{
    os_save(name, NULL, 0);
}

bool os_tilt(os_tilt_t *out)
{
    if (!reading || !out)
        return false;
    *out = *reading;
    return true;
}

#ifndef S3_BOOT_APPS
const gfx_font_t *os_font(os_font_t font)
{
    return font == OS_FONT_12 || font == OS_FONT_12_BOLD ? &gfx_font_inter_12_600
                                                         : &gfx_font_inter_15_600;
}

#endif

const char *os_language(void)
{
    return s3_preferences()->language;
}

void os_typing(bool on)
{
    typing = on;
}

bool s3_app_typing(void)
{
    return typing;
}

bool s3_app_open(unsigned index, int64_t now)
{
    if (active || index >= S3_APP_COUNT)
        return false;
#if defined(S3_BOOT_APPS) && !defined(HOST)
    const os_app_t *app = s3_map_app(index);
#elif defined(S3_BOOT_APPS)
    static const struct { const os_app_t *app; const char *id; } apps[] = {
        {&app_qr, NULL},
#define S3_PACKAGE(name, key) {&app_##name, #name},
#include "boot/catalog/apps.inc"
#undef S3_PACKAGE
    };
    const os_app_t *app = apps[index].app;
#else
    const os_app_t *app = index == S3_APP_QR ? &app_qr : NULL;
#endif
    if (!app || app->api != SUMIOS_API || app->memory > OS_MEMORY_MAX || app->memory > sizeof state)
        return false;
#ifdef S3_BOOT_APPS
    s3_notice_focus(index);
    /* QR retains the original numbered keys on existing volumes. */
#ifdef HOST
    namespace = apps[index].id;
#else
    namespace = index == S3_APP_QR ? NULL : ((const os_package_t *)OS_APP_DATA)->id;
#endif
#endif
    memset(state, 0, app->memory);
    active = app;
    app->open(state, now);
    return true;
}

void s3_app_close(void)
{
    if (active) {
        active->close(state);
#ifdef S3_BOOT_APPS
        s3_ir_close();
        s3_vault_close();
        s3_pcm_close();
        s3_play_forget();
        s3_files_release();
        s3_notice_focus(S3_APP_COUNT);
#endif
        memset(state, 0, active->memory);
    }
#ifdef S3_BOOT_APPS
    namespace = NULL;
#endif
    active = NULL;
    typing = false;
}

bool s3_app_event(const os_key_t *key, int64_t now, const os_tilt_t *sample)
{
    reading = sample;
    bool handled = active && active->key(state, key, now);
    reading = NULL;
    return handled;
}

bool s3_app_key(int key, int64_t now)
{
    return key > 0 && key <= UINT16_MAX &&
           s3_app_event(&(os_key_t){.code = (uint16_t)key, .kind = OS_PRESS}, now, NULL);
}

int64_t s3_app_draw(gfx_surface_t *surface, int64_t now, const os_tilt_t *sample)
{
    if (!active)
        return OS_NEVER;
    reading = sample;
    int64_t next = active->draw(state, surface, now);
    reading = NULL;
    return next;
}

void s3_qr_reset(void)
{
    if (s3_storage() != S3_RAM)
        return;
    s3_app_close();
    memset(state, 0, sizeof state);
    for (unsigned key = S3_QR_FIRST; key <= S3_QR_PLACE; ++key)
        s3_save(key, NULL, 0);
}

#ifdef S3_BOOT_APPS
uint8_t *s3_app_buffer(unsigned size)
{
    return !active && size <= sizeof state ? state : NULL;
}
#endif
