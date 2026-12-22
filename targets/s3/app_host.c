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
#include "card/blocks.h"
#include "large.h"
#include "card/files.h"
#include "civil.h"
#include "home.h"
#include "package.h"
#include "ir.h"
#include "pcm.h"
#include "notes.h"
#include "playback.h"
#include "vault.h"
#include "usb/hid.h"
#ifdef S3_CARD
#include "net/internal.h"
#endif
#endif
#ifdef S3_SERVICES
#include "svc/play.h"
#include "svc/room.h"
#include "system/services.h"
#endif

#ifdef S3_GUARD
#include "guard.h"
#endif
#ifdef S3_LIBRARY
#include "card/apps.h"
#include "consent.h"
#else
extern const os_app_t app_qr;
#endif
/* The app still has a 48 KiB limit. The shell, cable Portal and SD or
 * USB staging can each use the whole page after the app has closed. */
static union {
#ifdef S3_BOOT_APPS
    _Alignas(16) uint8_t bytes[OS_APP_PAGE];
    s3_home_frame_t home;
#ifdef S3_CARD
    s3_net_t portal;
#endif
#else
    _Alignas(16) uint8_t bytes[8192];
#endif
} page;
#ifdef S3_BOOT_APPS
_Static_assert(sizeof page == OS_APP_PAGE, "desktop buffers exceed the shared page");
static const os_package_t *package; /* The open app, in the library's view. */
#endif
static const os_app_t *active;
static const os_tilt_t *reading;
static bool typing, tilted, keyed;
const os_tilt_t *(*s3_tilt_now)(void);

/* With the service layer, the page above the open app's memory is lent
 * to the service room (svc/room.h). Anything that takes more of the
 * page first asks for it back. A service still holding a lease after
 * its cancel keeps the page from the next user until it lets go. */
static bool page_back(void)
{
#ifdef S3_SERVICES
    return svc_room_recall();
#else
    return true;
#endif
}

static void page_lend(uint32_t memory)
{
#ifdef S3_SERVICES
    uint32_t used = (memory + 15) & ~15u;
    if (used < sizeof page.bytes)
        svc_room_lend(page.bytes + used, sizeof page.bytes - used);
#else
    (void)memory;
#endif
}

#ifdef S3_BOOT_APPS
const char *s3_app_id(void)
{
    return active ? package->id : "";
}

bool s3_app_game(void)
{
    return active && os_package_group(package) == OS_GROUP_GAMES;
}
#endif

#ifdef S3_SERVICES
/* For the job layer and chat: the open app, NULL with none. */
const char *app_caller(void)
{
    return active ? s3_app_id() : NULL;
}

bool app_is_chat(void)
{
    return active && !strcmp(package->id, "chat");
}

/* The network section of the open app's package and the most bytes it can
 * have, or NULL. For svc/app_http.c, which checks what is there. */
const char *app_network(size_t *room)
{
    return active ? s3_apps_network(package, room) : NULL;
}

/* The release VPN calls answer only the app named vpn. */
bool app_is_vpn(void)
{
    return active && !strcmp(package->id, "vpn");
}
#endif

size_t os_load(const char *name, void *data, size_t size)
{
#ifdef S3_BOOT_APPS
    return package ? s3_app_load(package->id, name, data, size) : 0;
#else
    return s3_load(s3_qr_key(name), data, size);
#endif
}

bool os_save(const char *name, const void *data, size_t size)
{
#ifdef S3_BOOT_APPS
    return package && s3_app_save(package->id, name, data, size);
#else
    return s3_save(s3_qr_key(name), data, size);
#endif
}

void os_forget(const char *name)
{
    os_save(name, NULL, 0);
}

bool os_tilt(os_tilt_t *out)
{
    if (!active || !out)
        return false;
    tilted = true;
    if (!reading && keyed && s3_tilt_now)
        reading = s3_tilt_now();
    if (reading)
        *out = *reading;
    return reading;
}

bool s3_app_tilted(void)
{
    return tilted;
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

#ifdef S3_LIBRARY
/* The library keeps its state at the end of the page, past the shell's
 * frame and the library's work at the start. */
enum { LIBRARY_AT = OS_APP_PAGE - S3_APPS_STATE };
_Static_assert(sizeof(s3_home_frame_t) <= LIBRARY_AT && (int)S3_APPS_WORK <= (int)LIBRARY_AT &&
               LIBRARY_AT % 16 == 0, "the library's state after the shell's frame");
static uint32_t lent;

static void lend_all(void)
{
    ++lent;
}

void *s3_app_library_memory(void)
{
#ifdef S3_CARD
    if (s3_portal()->state != USB_OFF)
        return NULL;
#endif
    return active || !page_back() ? NULL : page.bytes + LIBRARY_AT;
}

uint32_t s3_app_page_lent(void)
{
    return lent;
}
#else
static void lend_all(void)
{
}
#endif

#ifdef S3_BOOT_APPS
_Static_assert(OS_MEMORY_MAX <= sizeof page.bytes, "the state of an app in the page");

/* No launch gives an app a block yet. */
static bool usable(const os_app_t *app)
{
    os_asks_t asks;
    return app && app->api == SUMIOS_API && os_asks(app->memory, &asks) && !asks.block;
}

void *os_memory(size_t *size)
{
    if (size)
        *size = 0;
    return NULL;
}
#else
static bool usable(const os_app_t *app)
{
    return app && app->api == SUMIOS_API && app->memory <= sizeof page.bytes;
}
#endif

static void start(const os_app_t *app, int64_t now)
{
    lend_all();
    memset(page.bytes, 0, app->memory);
    active = app;
    page_lend(app->memory);
#ifdef S3_GUARD
    s3_crash_app(package->id, package->version);
#endif
    app->open(page.bytes, now);
}

#ifdef S3_LIBRARY
int s3_app_open(int k, int64_t now)
{
#ifdef S3_CARD
    if (s3_portal()->state != USB_OFF)
        return S3_APPS_GONE;
#endif
    if (blocks_lent())
        return S3_APPS_NO_CARD; /* The computer has it, and the drive's screen stays. */
    if (active || !page_back())
        return S3_APPS_GONE;
    /* The library works in the page before the app gets it. */
    const os_app_t *app;
    const os_package_t *p;
    s3_apps_open_t why = s3_apps_open(k, page.bytes, &app, &p);
    if (why != S3_APPS_READY)
        return why;
    if (!usable(app))
        return S3_APPS_GONE;
    if (s3_consent_due(app, p, now))
        return S3_APP_ASKS;
    s3_app_run(app, p, now);
    return S3_APPS_READY;
}

void s3_app_run(const os_app_t *app, const os_package_t *p, int64_t now)
{
    package = p;
    s3_notice_focus(p->id);
    start(app, now);
}
#else
int s3_app_open(int k, int64_t now)
{
    if (k || active || !usable(&app_qr))
        return 1;
    start(&app_qr, now);
    return 0;
}
#endif

void s3_app_close(void)
{
    if (active) {
        active->close(page.bytes);
#ifdef S3_SERVICES
        /* The open app's job and chat end with it, and give back their
         * part of the page before the recall below. */
        connect_end_app();
        chat_end_app();
        play_end_app();
#endif
#ifdef S3_BOOT_APPS
        s3_ir_close();
        s3_hid_close();
        s3_vault_close();
        s3_pcm_close();
        s3_notes_close();
        s3_play_forget();
        s3_files_release();
        s3_notice_focus(NULL);
#endif
        memset(page.bytes, 0, active->memory);
        page_back();
#ifdef S3_GUARD
        s3_crash_app(NULL, NULL);
#endif
    }
#ifdef S3_BOOT_APPS
    package = NULL;
#endif
    active = NULL;
    typing = tilted = false;
}

bool s3_app_event(const os_key_t *key, int64_t now, const os_tilt_t *sample)
{
    reading = sample;
    keyed = true;
    bool handled = active && active->key(page.bytes, key, now);
    keyed = false;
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
    int64_t next = active->draw(page.bytes, surface, now);
    reading = NULL;
    return next;
}

void s3_qr_reset(void)
{
    if (s3_storage() != S3_RAM)
        return;
    s3_app_close();
    if (!page_back())
        return;
    lend_all();
    memset(page.bytes, 0, sizeof page.bytes);
    for (unsigned key = S3_QR_FIRST; key <= S3_QR_PLACE; ++key)
        s3_save(key, NULL, 0);
}

#ifdef S3_BOOT_APPS
uint8_t *s3_app_buffer(unsigned size)
{
#ifdef S3_CARD
    if (s3_portal()->state != USB_OFF)
        return NULL;
#endif
    if (active || size > sizeof page.bytes || !page_back())
        return NULL;
    if (size > LIBRARY_AT)
        lend_all();
    return page.bytes;
}

uint8_t *s3_app_staging(unsigned size)
{
    return size <= LIBRARY_AT ? s3_app_buffer(size) : NULL;
}

#ifdef S3_CARD
s3_net_t *s3_net_memory(void)
{
    if (active || !page_back())
        return NULL;
    lend_all();
    return &page.portal;
}
#endif

s3_home_frame_t *s3_home_frame(void)
{
#ifdef S3_CARD
    if (s3_portal()->state != USB_OFF)
        return NULL;
#endif
    return active || !page_back() ? NULL : &page.home;
}
#endif
