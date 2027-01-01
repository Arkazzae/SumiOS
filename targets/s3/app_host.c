/* One active app owns the shared state and the mapped page until close. A
 * large one (OS_LARGE) has its state and its block in the arena instead. */
#include <string.h>
#include "app.h"
#include "g0.h"
#include "keys.h"
#include "store.h"
#include "preferences.h"
#include "gfx/assets.h"
#include "sumios/app.h"
#include "sumios/flash.h"
#include "sumios/system.h"
#ifdef S3_BOOT_APPS
#include "arena.h"
#include "card/blocks.h"
#include "large.h"
#include "send.h"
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
#include "net/portal.h"
#endif
#endif
#ifdef S3_BLE
#include "ble/words.h"
#endif
#ifdef S3_SERVICES
#include "svc/play.h"
#include "svc/room.h"
#include "svc/rules.h"
#include "../../components/system/src/direct/direct.h"
#include "system/services.h"
#endif

#ifdef S3_GUARD
#include "guard.h"
#endif
#ifdef S3_LIBRARY
#include "card/apps.h"
#include "../../apps/torch/light.h"
#include "account.h"
#include "consent.h"
#include "sideload.h"
#include "system/catalog.h"
#else
extern const os_app_t app_qr;
#endif
/* The app still has a 48 KiB limit. The shell and SD or USB staging can
 * each use the whole page after the app has closed. The cable Portal has
 * memory of its own and runs beside all of them but the staging. */
static union {
#ifdef S3_BOOT_APPS
    _Alignas(16) uint8_t bytes[OS_APP_PAGE];
    s3_home_frame_t home;
#else
    _Alignas(16) uint8_t bytes[8192];
#endif
} page;
#ifdef S3_BOOT_APPS
_Static_assert(sizeof page == OS_APP_PAGE, "desktop buffers exceed the shared page");
static const os_package_t *package; /* The open app, in the library's view. */
#endif
static const os_app_t *active;
static void *state; /* Its state: the page, or in the arena for a large app. */
#ifdef S3_LIBRARY
/* With no app open, a large one between the library's work and its first call,
 * while the arena is taken for it. The page is in the arena, and the library
 * keeps its state in the page. So every function here that lends either of
 * them gives nothing meanwhile: the shell and an install have no memory, and
 * the library lists nothing and moves no package. That keeps what `opening`
 * and `package` point to where it is.
 *
 * With an app open, the other table of its package that it has asked for with
 * os_become. Then that one is closed and this one waits, large or not, and
 * `state` has the closed one to go back to. Internal RAM is so full that a
 * pointer of its own for it would not fit. Meanwhile the package is still the
 * app's, and so are its id and the verdict on it. */
static const os_app_t *opening;
#endif
#ifdef S3_LIBRARY
/* The gate's verdict on the open app's package, for os_http, Toolkit and
 * Sushi and Torch. Set only as an app is started, also for a large one that waits for
 * its memory first, and false again after every refusal, cancelled wait and
 * close. It is safe to keep: Settings and the store never run beside an app
 * that is open or waits, and the Portal then refuses to change the apps, so
 * nothing replaces its package meanwhile. What the owner took back is not in
 * it: os_http reads that list each time. An app from outside that the owner
 * allowed to start comes here with false. */
static bool official;
#endif
static const os_tilt_t *reading;
static bool typing, tilted;
static enum __attribute__((packed)) { NO_CALL, IN_KEY, IN_DRAW } call; /* What the app is in. */
#ifdef S3_BOOT_APPS
static struct {
    bool closing : 1, lost : 1, denied : 1, torch : 1;
    uint8_t account : 2; /* An S3_APP_ACCOUNT. */
    uint8_t became : 2;  /* What os_became says to the open table. */
} flags;
#endif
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

#ifdef S3_LIBRARY
/* Whether nobody has the page. Asks a service for its part of it. */
static bool page_free(void)
{
    return !opening && !active && page_back();
}
#endif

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
void *s3_app_spare(size_t size)
{
#ifdef S3_SERVICES
    return active ? svc_room_scratch(size) : NULL;
#else
    (void)size;
    return NULL;
#endif
}

void s3_app_spare_back(void *spare)
{
#ifdef S3_SERVICES
    svc_room_return(spare);
#else
    (void)spare;
#endif
}

/* Whether an app is open, also while it changes its table. Whoever takes what
 * an open app keeps from others, such as the drive the card, asks for its id,
 * and must not find it gone for the moment of a change. */
static bool inside(void)
{
#ifdef S3_LIBRARY
    return active || flags.became != OS_BECAME_NOTHING;
#else
    return active;
#endif
}

const char *s3_app_id(void)
{
    return inside() ? package->id : "";
}

const char *s3_app_name(void)
{
    return inside() ? catalog_name(package, s3_preferences()->language) : "";
}

void s3_app_account(int says)
{
    flags.account = (uint8_t)(active ? says : S3_APP_ACCOUNT_FINE) & 3;
}

int s3_app_account_says(void)
{
    return flags.account;
}

bool s3_app_account_has(void)
{
#ifdef S3_SERVICES
    size_t room;
    const char *section = active ? s3_apps_network(package, &room) : NULL;
    return active && (direct_app(package->id) || (section && rules_section(section, room) && *section == 'f'));
#else
    return false;
#endif
}

/* An app may ask for the form of its account only as it handles a key, so
 * that the form never comes by itself. */
bool s3_app_account_ask(void)
{
    if (call != IN_KEY || !s3_app_account_has())
        return false;
    flags.account = S3_APP_ACCOUNT_ASKED;
    return true;
}

bool s3_app_keyed(void)
{
    return active && call == IN_KEY;
}

bool s3_app_game(void)
{
    return inside() && os_package_group(package) == OS_GROUP_GAMES;
}

bool s3_app_playing(void)
{
    return s3_app_game() || (inside() && os_package_group(package) == OS_GROUP_EMULATORS);
}

bool s3_app_sushi(void)
{
    return active && official && !strcmp(package->id, S3_SUSHI);
}

int s3_app_torch(void)
{
    if (!flags.torch)
        return -1;
    const torch_light_t *light = state;
    return light->version == TORCH_PWM && light->level <= TORCH_MAX ? light->level : -1;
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
 * have, or NULL, and the gate's verdict on the package. For svc/app_http.c,
 * which checks what is there. */
const char *app_network(size_t *room, bool *genuine)
{
    *genuine = official;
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
    if (!package)
        return false;
    bool resume = s3_g0_leave();
    bool fits = s3_app_save(package->id, name, data, size);
    if (resume)
        s3_g0_enter();
    flags.lost |= flags.closing && !fits;
    return fits && s3_storage() != S3_FAILED; /* Then it is gone with the next restart. */
#else
    return s3_save(s3_qr_key(name), data, size);
#endif
}

#ifdef S3_BOOT_APPS
bool s3_app_lost(void)
{
    bool was = flags.lost;
    flags.lost = false;
    return was;
}

void s3_app_deny(void)
{
#ifdef S3_CARD
    flags.denied |= s3_portal_on();
#endif
}
#endif

#ifdef S3_CARD
bool s3_app_denied(void)
{
    bool was = flags.denied;
    flags.denied = false;
    return was;
}
#endif

void os_forget(const char *name)
{
    os_save(name, NULL, 0);
}

bool os_tilt(os_tilt_t *out)
{
    if (!active || !out)
        return false;
    tilted = true;
    if (!reading && call == IN_KEY && s3_tilt_now)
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
    return page_free() ? page.bytes + LIBRARY_AT : NULL;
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

static bool usable(const os_app_t *app)
{
    os_asks_t asks;
    return app && app->api == SUMIOS_API && os_asks(app->memory, &asks);
}

bool os_frame_bgr555(unsigned y, const uint16_t *line)
{
    return s3_send_line(y, line);
}

bool os_frame_ready(void)
{
    return s3_send_ready();
}

void os_frame_acquire(void)
{
    s3_send_acquire();
}

void *os_memory(size_t *size)
{
    size_t room;
    void *block = s3_arena(&room); /* Only a large app has it taken. */
    if (size)
        *size = room;
    return block;
}

/* Data of the open app in the library's vacant pages (card/apps.h). */
size_t os_flash_room(size_t *longest)
{
    uint32_t most = 0, all = active ? s3_apps_data_room(&most) : 0;
    if (longest)
        *longest = most;
    return all;
}

bool os_flash_start(size_t size)
{
    if (!active || size >= S3_LIBRARY_BYTES)
        return false;
#ifdef S3_CARD
    s3_portal_yield(); /* An install that began before this app opened has such pages too. */
#endif
    return s3_apps_data_start((uint32_t)size);
}

const void *os_flash_add(const void *data, size_t size)
{
    bool resume = s3_g0_leave();
    const void *piece = active ? s3_apps_data_add(data, size > OS_FLASH_STEP ? 0 : (uint32_t)size) : NULL;
    if (resume)
        s3_g0_enter();
    return piece;
}
#else
static bool usable(const os_app_t *app)
{
    return app && app->api == SUMIOS_API && app->memory <= sizeof page.bytes;
}
#endif

/* The app gets its memory, all of it zero: the page, or the state of a large
 * app, whose block is zero too. Nothing of the app has run yet. */
static void hand_over(const os_app_t *app, void *memory)
{
    if (memory == page.bytes) {
        lend_all();
        memset(page.bytes, 0, app->memory);
        page_lend(app->memory);
    }
    state = memory;
    active = app;
#ifdef S3_GUARD
    s3_crash_app(package->id, package->version);
#endif
}

static void start(const os_app_t *app, void *memory, int64_t now)
{
    hand_over(app, memory);
    s3_g0_enter();
    app->open(state, now);
    s3_g0_leave();
#ifdef S3_LIBRARY
    if (official && memory == page.bytes && app->memory >= sizeof(torch_light_t) &&
        !strcmp(package->id, S3_TORCH)) {
        torch_light_t *light = memory;
        if (light->version == TORCH_V1) {
            light->version = TORCH_PWM;
            flags.torch = true;
        }
    }
#endif
}

#ifdef S3_LIBRARY
/* What a table keeps for the next one. Only between the two, as it may hold
 * somebody's cookies: whoever reads it clears it, and so does the end of the
 * app and the start of the system. */
typedef struct {
    uint32_t size;
    uint32_t words[OS_KEPT_MAX / 4];
} kept_t;
#ifdef __XTENSA__
/* In RTC slow memory, as neither the page nor the arena outlives the change. */
#define KEPT ((kept_t *)0x50000440)
#else
static kept_t kept_bytes;
#define KEPT (&kept_bytes)
#endif

void s3_app_forget_kept(void)
{
    memset(KEPT, 0, sizeof *KEPT);
}
#endif

/* Closes the open table: what it opened ends with it, and its memory goes back.
 * The package stays. */
static void end(void)
{
#ifdef S3_BOOT_APPS
    flags.closing = true;
    s3_g0_enter();
    active->close(state);
    s3_g0_leave();
    flags.closing = false;
#else
    active->close(state);
#endif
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
#ifdef S3_LIBRARY
    if (opening && KEPT->size)
        s3_files_release_named();
    else
#endif
        s3_files_release();
#endif
#ifdef S3_LIBRARY
    s3_apps_data_end();
#endif
    if (state == page.bytes) {
        memset(page.bytes, 0, active->memory);
        page_back();
    }
#ifdef S3_LIBRARY
    else {
        s3_send_close();
        s3_arena_give();
    }
#endif
#ifdef S3_GUARD
    s3_crash_app(NULL, NULL);
#endif
    active = NULL;
    typing = tilted = false;
#ifdef S3_BOOT_APPS
    flags.torch = false;
    flags.denied = false;
    flags.account = S3_APP_ACCOUNT_FINE;
#endif
}

#ifdef S3_LIBRARY
/* The arena of a large app lies over the Portal's memory. */
static bool portal_has_it(const os_app_t *app)
{
#ifdef S3_CARD
    os_asks_t asks;
    os_asks(app->memory, &asks);
    return asks.block && s3_portal_on();
#else
    (void)app;
    return false;
#endif
}

static int open_from(bool flash, int k, const uint8_t *only, int64_t now)
{
    if (blocks_lent())
        return S3_APPS_NO_CARD; /* The computer has it, and the drive's screen stays. */
    if (!page_free())
        return S3_APPS_GONE;
#ifdef S3_CARD
    s3_portal_yield(); /* The library may write where an install does. */
#endif
    /* The library works in the page before the app gets it. */
    const os_app_t *app;
    const os_package_t *p;
    s3_apps_open_t why = flash ? s3_apps_open_flash(k, page.bytes, &app, &p) : s3_apps_open(k, page.bytes, &app, &p);
    if (why == S3_APPS_ASKS)
        return s3_sideload_asks((const s3_apps_question_t *)(const void *)page.bytes, now) ? S3_APP_ALLOWS : S3_APPS_GONE;
    if (why != S3_APPS_READY)
        return why;
    if (only) {
        uint8_t sha[32];
        s3_apps_digest(p, sha);
        if (memcmp(sha, only, sizeof sha))
            return S3_APPS_FULL;
    }
    if (!usable(app))
        return S3_APPS_GONE;
    if (portal_has_it(app))
        return S3_APPS_PORTAL;
    bool genuine;
    if (s3_consent_due(app, p, &genuine, now))
        return S3_APP_ASKS;
    return s3_app_run(app, p, genuine, now);
}

int s3_app_open(int k, int64_t now)
{
    return open_from(false, k, NULL, now);
}

int s3_app_open_flash(int k, int64_t now)
{
    return open_from(true, k, NULL, now);
}

int s3_app_open_only(int k, const uint8_t sha256[32], int64_t now)
{
    return open_from(false, k, sha256, now);
}

int s3_app_run(const os_app_t *app, const os_package_t *p, bool genuine, int64_t now)
{
    opening = app;
    package = p;
    official = genuine;
    flags.became = OS_BECAME_NOTHING;
    return s3_app_opening(now);
}

bool os_become(const os_app_t *next)
{
    /* The library's check comes before anything reads the table. */
    if (call == NO_CALL || opening || !next || !s3_library_table(next) || !usable(next))
        return false;
    if (portal_has_it(next)) {
        s3_app_deny(); /* The owner can end it. */
        return false;
    }
    opening = next;
    if (KEPT->size) /* Nobody has read it. */
        s3_app_forget_kept();
    return true;
}

bool os_become_with(const os_app_t *next, const void *kept, size_t size)
{
    if (!kept || !size || size > OS_KEPT_MAX || !os_become(next))
        return false;
    memcpy(KEPT->words, kept, size);
    KEPT->size = (uint32_t)size;
    return true;
}

size_t os_kept(void *out, size_t room)
{
    size_t size = active && !opening ? KEPT->size : 0;
    if (!size || size > OS_KEPT_MAX || size > room || !out)
        return 0;
    memcpy(out, KEPT->words, size);
    s3_app_forget_kept();
    return size;
}

os_became_t os_became(void)
{
    return (os_became_t)flags.became;
}

bool s3_app_changes(void)
{
    return active && opening;
}

bool s3_app_changing(void)
{
    return !active && flags.became != OS_BECAME_NOTHING;
}

int s3_app_change(int64_t now)
{
    if (!s3_app_changes())
        return S3_APPS_GONE;
    const os_app_t *before = active;
    end();
    state = (void *)before;
    flags.became = OS_BECAME_THIS;
    return s3_app_opening(now);
}

/* `opening` does not get its memory. A launch ends with the reason. A change
 * goes back to the table that it has closed, and only when that one does not
 * get its memory either does the app end. */
static int refuse(int why)
{
    if (s3_app_change_back())
        return S3_APPS_WAIT;
    s3_app_close();
    return why;
}

bool s3_app_change_back(void)
{
    if (!s3_app_changing() || flags.became == OS_BECAME_BACK)
        return false;
    s3_arena_give();
    opening = state;
    flags.became = OS_BECAME_BACK;
    return true;
}

/* The one place where an app of the library starts: a small one at the first
 * call, a large one in the call that gets the arena, as it has to. */
int s3_app_opening(int64_t now)
{
    const os_app_t *app = opening;
    void *memory = page.bytes;
    os_asks_t asks;
    if (!app)
        return S3_APPS_GONE;
    if (blocks_lent()) {
        /* The USB drive got the card while the owner was asked or the app
         * waited. It does not look for an app that is not open yet, so it is
         * the launch that ends. Once the app is open, the drive waits. */
        s3_app_close();
        return S3_APPS_NO_CARD;
    }
    if (portal_has_it(app))
        return refuse(S3_APPS_PORTAL);
    opening = NULL; /* Also as the take asks for the page itself. */
    os_asks(app->memory, &asks);
    if (!asks.block && flags.became != OS_BECAME_NOTHING && !page_free()) {
        /* A launch has found the page free. In a change a service of the
         * table before may still hold a part of it, and either table needs
         * it, so this waits for as long as that takes. */
        opening = app;
        return S3_APPS_WAIT;
    }
    if (asks.block) {
        s3_arena_t arena = s3_arena_take((uint32_t)(now / 1000), asks.state);
        if (arena == S3_ARENA_WAIT) {
            opening = app;
            return S3_APPS_WAIT;
        }
        size_t room;
        if (arena == S3_ARENA_READY && (!s3_arena(&room) || room < asks.block)) {
            s3_arena_give(); /* A session's plan may have a smaller one. */
            arena = S3_ARENA_REFUSED;
        }
        if (arena == S3_ARENA_REFUSED)
            return refuse(S3_APPS_BUSY);
        s3_send_open(os_package_group(package) == OS_GROUP_EMULATORS);
        memory = s3_arena_state();
    }
    if (flags.became == OS_BECAME_NOTHING) /* A change leaves it, also when the lock has taken it. */
        s3_notice_focus(package->id);
    start(app, memory, now);
    return S3_APPS_READY;
}

const char *s3_app_waiting(void)
{
    return opening && !active ? catalog_name(package, s3_preferences()->language) : NULL;
}
#else
int s3_app_open(int k, int64_t now)
{
    if (k || active || !usable(&app_qr))
        return 1;
    start(&app_qr, page.bytes, now);
    return 0;
}
#endif

void s3_app_close(void)
{
#ifdef S3_LIBRARY
    bool changes = opening && !active;
    opening = NULL; /* Before the end, so that no file stays open for the next table. */
#endif
    if (active)
        end();
#ifdef S3_LIBRARY
    else if (changes) {
        s3_arena_give();
#ifdef S3_BOOT_APPS
        s3_files_release(); /* Those that stayed open for it. */
#endif
    }
    if (KEPT->size)
        s3_app_forget_kept();
    flags.became = OS_BECAME_NOTHING;
#endif
#ifdef S3_BOOT_APPS
    s3_notice_focus(NULL);
    package = NULL;
    official = false;
#endif
}

bool s3_app_event(const os_key_t *key, int64_t now, const os_tilt_t *sample)
{
#ifdef S3_BLE
    if (active && key->kind == OS_PRESS && s3_ble_says()) {
        s3_ble_read(); /* The message goes, the app stays as it was. */
        return true;
    }
#endif
#ifdef S3_LIBRARY
    if (s3_app_changes())
        return true; /* This table gets nothing any more. */
#endif
    reading = sample;
    call = IN_KEY;
    s3_g0_enter();
    bool handled = active && active->key(state, key, now);
    s3_g0_leave();
    call = NO_CALL;
    reading = NULL;
#ifdef S3_LIBRARY
    handled |= s3_app_changes(); /* An Esc that leads to the other table ends nothing. */
#endif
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
#ifdef S3_LIBRARY
    if (s3_app_changes())
        return OS_NEVER; /* The picture stays as it is. */
#endif
    reading = sample;
    call = IN_DRAW;
    s3_g0_enter();
    int64_t next = active->draw(state, surface, now);
    s3_g0_leave();
    call = NO_CALL;
    reading = NULL;
#ifdef S3_LIBRARY
    s3_account_cover(surface);
#endif
#ifdef S3_BLE
    s3_ble_cover(surface);
#endif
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
    if (size > sizeof page.bytes || !page_free())
        return NULL;
    if (size > LIBRARY_AT)
        lend_all();
    return page.bytes;
}

uint8_t *s3_app_staging(unsigned size)
{
    return size <= LIBRARY_AT ? s3_app_buffer(size) : NULL;
}

s3_home_frame_t *s3_home_frame(void)
{
    return page_free() ? &page.home : NULL;
}
#endif
