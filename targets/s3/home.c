/* Adapter between the same shell as the release firmware and the
 * single-threaded native desktop. No package is mapped while drawing
 * the shell. Return all drawing buffers to the next app on launch. */
#include "home.h"
#include "app.h"
#include "account.h"
#include "consent.h"
#include "sideload.h"
#include "card/files.h"
#include "civil.h"
#include "played.h"
#include "preferences.h"
#ifdef S3_CARD
#include "playback.h"
#include "drive.h"
#include "net/portal.h"
#include "transfer.h"
#endif
#include "crash.h"
#ifdef S3_CARD
#include "lock.h"
#endif
#include "layout.h"
#include "notify.h"
#include "s3_version.h"
#include "store.h"
#include "card/apps.h"
#include "guest/choose.h"
#ifdef S3_GUARD
#include "card/storage.h"
#include "shot.h"
#include "guest/page.h"
#include "guest/system.h"
#endif
#include "ui/boot.h"
#include "ui/track.h"
#ifdef S3_WIFI
#include "wifi/system.h"
#endif
#ifdef S3_BLE
#include "ble/words.h"
#endif
/* The Store needs a radio that sends, and the card's code. */
#if defined S3_WIFI_SHOWN && defined S3_CARD
#define HOME_STORE
#include "svc/app_store.h"
#endif
#include "gfx/assets.h"
#include "gfx/text.h"
#include "ui/status.h"
#include <string.h>

static uint32_t s3_home_time(int index);
static void restore(desktop_t *d);
static bool s3_home_crash(char id[LIVE_ID], char report[SHELL_REPORT]);
static shell_t shell;
static gfx_scene_t scene; /* Of the picture that is being shown. */
static link_t links;
static bool resume;
#ifdef S3_GUARD
static uint8_t chosen; /* The page waiting for the PIN. START_SYSTEM means none. */
#endif
#ifdef S3_WIFI
static bool wifi_runs;
static uint8_t bars; /* What the status bar shows, 1 to 3, 0 without a network. */
#endif
static shell_config_t config = {
    .app = s3_home_app, .version = S3_VERSION, .link = &links, .cover = s3_home_cover,
    .played = s3_home_time, .error = s3_home_crash,
#ifdef S3_WIFI_SHOWN
    .wifi = true,
#endif
#if defined S3_WIFI_SHOWN && defined S3_CARD
    .portal = true,
#endif
#ifdef HOME_STORE
    .store = true,
#endif
#ifdef S3_BLE_SHOWN
    .bluetooth = true,
#endif
};
_Static_assert(SHELL_COVER_BYTES <= sizeof ((s3_home_frame_t *)0)->pictures,
               "game cover exceeds shell picture memory");
#ifdef HOME_STORE
_Static_assert((int)SVC_STORE_ROOM <= (int)sizeof ((s3_home_frame_t *)0)->pictures,
               "the Store works where the shell's pictures are");
#endif

#ifdef S3_GUARD
/* The choice of system works where the shell's pictures are, which its page
 * does not show. NULL while it is closed. */
static guest_page_t *guest;
_Static_assert(sizeof *guest <= sizeof ((s3_home_frame_t *)0)->pictures, "the choice of system");

static void s3_home_guest_close(void)
{
    if (!guest)
        return;
    guest_page_close(guest);
    guest = NULL;
    links.guest = NULL;
    s3_files_release();
    resume = true; /* The apps may be fewer. */
}
#endif

/* The page is about to go to something else. False while a job of the Store
 * is still in it, which is not longer than its last piece takes, or while the
 * other system is read or written. */
static bool s3_home_give(void)
{
#ifdef S3_GUARD
    if (s3_home_storage_busy())
        return false;
    s3_home_guest_close();
#endif
#ifdef HOME_STORE
    if (!svc_store_close())
        return false;
#endif
    shell_lend(&shell, NULL, 0);
    return true;
}

static uint32_t listed; /* The library's generation the shell lists. */
static int64_t looked;  /* When the card was last read, 0 for never. */
static bool card_seen;

/* The library's apps, as many as the shell takes. */
static void s3_home_list(bool tell)
{
    int n = s3_apps_count();
    if (n > SHELL_APPS_MAX)
        n = SHELL_APPS_MAX;
    listed = s3_apps_generation();
    config.count = (uint8_t)n;
    if (tell)
        shell_apps(&shell, config.count);
}

/* As the launcher or search slides in: at most once a minute with a card,
 * every 10 s without one, and at once after a package on the card changed.
 * The work borrows the page of the shell's frame,
 * so the shell draws everything again. */
static void s3_home_look(desktop_t *d)
{
    int64_t wait = card_seen ? INT64_C(60000000) : INT64_C(10000000);
#ifdef S3_CARD
    if (s3_files_packages())
        looked = 0;
#endif
    if (looked && d->now - looked < wait)
        return;
#ifdef S3_CARD
    if (s3_drive_pending() || s3_portal_writes())
        return;
#endif
    if (!s3_home_give())
        return;
    uint8_t *work = s3_app_buffer(S3_APPS_WORK);
    if (!work)
        return;
    looked = d->now ? d->now : 1;
#ifdef S3_CARD
    /* The card's list of official apps is read on the player's stream. */
    bool offer = !s3_play->count;
#else
    bool offer = true;
#endif
    card_seen = s3_apps_look(work, offer);
    if (card_seen)
        guest_note_card();
    if (s3_apps_generation() != listed)
        s3_home_list(true);
    shell_redraw(&shell);
}

static void display(shell_settings_t *s)
{
    const s3_preferences_t *p = s3_preferences();
    memcpy(s->language, p->language, sizeof s->language);
    s->brightness = p->brightness;
    s->screen_off = p->off;
    s->volume = p->volume;
    s->city = p->city;
}

/* Without this record the first start was never finished. An image that has
 * the small launcher opens that until then. */
enum { ENABLED, DONE, CLOCK_24, FACE, ALWAYS_ON, ICON_STYLE, FIELDS };
_Static_assert((int)FIELDS == S3_HOME_BYTES, "home record");
void s3_home_start(desktop_t *d, bool requested)
{
    uint8_t v[FIELDS];
    shell_settings_t s = {.clock_24 = true, .automatic = s3_wall_automatic()};
    display(&s);
    size_t stored = s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, v, sizeof v);
    bool valid = stored == sizeof v &&
                 v[ENABLED] <= 1 && v[DONE] <= 1 && v[CLOCK_24] <= 1 &&
                 v[FACE] < SHELL_LOOKS && v[ALWAYS_ON] <= 1 && v[ICON_STYLE] < SHELL_ICON_STYLES;
    if (!valid && stored && d->no_launcher) {
        /* Damaged. Somebody finished the first start, so do not ask again:
         * a whole record with the first looks takes its place. */
        memcpy(v, (uint8_t[FIELDS]){[ENABLED] = 1, [DONE] = 1, [CLOCK_24] = 1}, sizeof v);
        valid = true;
    }
    if (valid) {
        s.done = v[DONE];
        s.clock_24 = v[CLOCK_24];
        s.face = v[FACE] == SHELL_WEATHER ? 0 : v[FACE];
        s.always_on = v[ALWAYS_ON];
        s.icon_style = v[ICON_STYLE];
    }
    /* A factory reset asks for the first start until somebody ends it. */
    d->shell = requested || d->no_launcher || (valid && v[ENABLED] && s.done) ||
               s3_app_load(S3_SYSTEM_ID, S3_FRESH_KEY, NULL, 0);
    if (!d->shell)
        return;
#ifdef S3_WIFI
    if (wifi_runs) /* The shell replaces the small launcher later. */
        s.wifi = links.wifi.on;
    else
#endif
    links.wifi.connected = -1;
    links.bluetooth.connected = links.bluetooth.code = -1;
    links.card_free = LINK_NO_CARD;
    links.fixed_firmware = true;
    links.no_weather = true;
    s3_home_list(false);
    links.internet = s3_consent_listed();
    links.accounts = s3_account_listed();
    links.outside = s3_sideload_listed();
#ifdef S3_CARD
    links.lock = (link_lock_t){true, s3_lock_set(), (uint8_t)s3_lock_when()};
    links.drive.available = links.card_update = links.usb_portal = true;
#ifdef S3_GUARD
    links.guest_page = true;
    links.guest_here = s3_guest_here();
    storage_init(&links.memory);
    _Static_assert(OS_APP_PAGE == 64 * 1024, "flash pages in Settings");
    links.memory.flash_pages = S3_END / OS_APP_PAGE;
    links.memory.library_pages = S3_LIBRARY_PAGES;
    links.memory.slot_pages = (RESCUE - PRIMARY) / OS_APP_PAGE;
#endif
    config.play = s3_play;
#endif
    config.inbox = s3_notify_inbox();
    shell_start(&shell, &config, &s);
    shell_time(&shell, s3_wall_utc(), d->now);
    resume = true;
    if ((requested || d->no_launcher) && s.done) {
        v[ENABLED] = 1;
        d->unsaved = !s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, v, sizeof v);
    }
}

static void save(desktop_t *d)
{
    const shell_settings_t *s = &shell.settings;
    s3_preferences_t p = {.brightness = s->brightness, .volume = s->volume,
                          .off = s->screen_off, .city = s->city};
    memcpy(p.language, s->language, sizeof p.language);
    const uint8_t v[FIELDS] = {
        d->shell, s->done, s->clock_24, s->face, s->always_on, s->icon_style,
    };
    d->unsaved = !s3_preferences_apply(p) ||
                 !s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, v, sizeof v) ||
                 !s3_wall_set_automatic(s->automatic);
    if (s->done)
        s3_app_save(S3_SYSTEM_ID, S3_FRESH_KEY, NULL, 0);
}

/* The Portal's window has four of them, once the first start is done. */
const shell_settings_t *s3_home_settings(void)
{
    return shell.config && shell.settings.done ? &shell.settings : NULL;
}

/* The clock look, its format, the always-on clock and the icons, in the
 * record of save. Nothing changes when they are wrong or cannot be saved. */
bool s3_home_change(const shell_settings_t *next)
{
    uint8_t v[FIELDS];
    if (!s3_home_settings() || next->face >= SHELL_LOOKS || next->face == SHELL_WEATHER ||
        next->icon_style >= SHELL_ICON_STYLES ||
        s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, v, sizeof v) != sizeof v)
        return false;
    v[CLOCK_24] = next->clock_24;
    v[FACE] = next->face;
    v[ALWAYS_ON] = next->always_on;
    v[ICON_STYLE] = next->icon_style;
    if (!s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, v, sizeof v))
        return false;
    shell.settings.clock_24 = next->clock_24;
    shell.settings.face = next->face;
    shell.settings.always_on = next->always_on;
    shell.settings.icon_style = next->icon_style;
    return true;
}

static void s3_home_tell(const char *title, text_t body)
{
    shell_refuse(&shell, &(ui_dialog_t){.title = title, .body = s3_text(body), .choices = {"OK"}});
}

#ifdef S3_WIFI
void s3_home_wifi(uint32_t now)
{
    s3_wifi_system_start(NULL, &links, now);
    wifi_runs = true;
    shell.settings.wifi = links.wifi.on;
}

/* The signal of this moment, with the steps of the search's list. A step down
 * takes 3 dB more, so that a signal on an edge does not redraw the screen. */
static uint8_t strength(void)
{
    s3_wifi_net_t net;
    if (!s3_wifi_joined(&net))
        return 0;
    return net.rssi >= (bars == 3 ? -63 : -60) ? 3 : net.rssi >= (bars >= 2 ? -78 : -75) ? 2 : 1;
}

uint8_t s3_home_bars(void)
{
    return bars;
}

bool s3_home_wifi_step(int64_t now)
{
    bool draw = s3_wifi_changed(), refused = s3_wifi_refused(), unsaved = s3_wifi_unsaved();
    if (!shell.config) /* The small launcher runs without the shell. */
        return false;
    if (draw) {
        shell_link(&shell);
        shell_time(&shell, s3_wall_utc(), now); /* The network may have said it. */
    }
    uint8_t was = bars;
    bars = strength();
    draw |= bars != was;
    if (refused)
        s3_home_tell("Wi-Fi", TEXT_NETWORK_REFUSED);
    else if (unsaved)
        s3_home_tell(s3_text(TEXT_UNSAVED), TEXT_RAM_ONLY);
    return draw || refused || unsaved;
}
#endif

#ifdef S3_BLE
void s3_home_ble(void)
{
    s3_ble_system_start(&links);
}

bool s3_home_ble_step(bool front)
{
    bool draw = s3_ble_changed();
    s3_ble_says_t what = front ? s3_ble_says() : S3_BLE_SAYS_NOTHING;
    if (!shell.config)
        return false;
    if (draw)
        shell_link(&shell); /* First: a pairing that ended leaves its page. */
    if (what) {
        shell_refuse(&shell, &(ui_dialog_t){.title = "Bluetooth", .body = s3_ble_words(what), .choices = {"OK"}});
        s3_ble_read();
    }
    return draw || what;
}
#endif

const char *s3_home_name(const char *id)
{
    if (!id[0])
        return "SumiOS";
    int k = s3_apps_find(id);
    return k < 0 ? id : s3_apps_app(k, s3_preferences()->language).name;
}

void s3_home_stopped(desktop_t *d, const char *app)
{
    memset(d->stopped_app, 0, sizeof d->stopped_app);
    memcpy(d->stopped_app, app, strnlen(app, sizeof d->stopped_app - 1));
    if (app[0])
        s3_notify(S3_NOTIFY_STOPPED, s3_home_name(d->stopped_app));
    if (d->shell)
        s3_home_tell(s3_home_name(d->stopped_app), app[0] ? TEXT_CARD_STOPPED : TEXT_CARD_RESTARTED);
    else
        d->stopped = true;
}

/* Behind anything but itself the shell keeps its own state until that closes,
 * so only the clock moves. */
void s3_home_quiet_facts(desktop_t *d)
{
    if (!shell.config)
        return;
    if (d->view == HOME && d->shell)
        restore(d);
    shell_time(&shell, s3_wall_utc(), d->now);
#ifdef S3_WIFI
    shell_status(&shell, d->battery < 0 ? UINT8_MAX : d->battery, bars);
#else
    shell_status(&shell, d->battery < 0 ? UINT8_MAX : d->battery, 0);
#endif
}

void s3_home_quiet(gfx_surface_t *s, int64_t now)
{
    if (shell.config) {
        shell_locked(&shell, s, now);
        return;
    }
    /* Behind the small launcher the shell has not started. */
    os_time_t local;
    char time[] = "--:--";
    if (s3_wall_local(s3_preferences()->city, &local)) {
        time[0] = '0' + local.hour / 10;
        time[1] = '0' + local.hour % 10;
        time[3] = '0' + local.minute / 10;
        time[4] = '0' + local.minute % 10;
    }
    gfx_clear(s, 0);
    ui_status(s, &(ui_status_t){.battery = UINT8_MAX, .locked = true});
    gfx_style_t style = {&gfx_font_clock_44, GFX_CENTER, 0, {15, 255}};
    gfx_text(s, GFX_W / 2, 83, time, sizeof time - 1, &style);
}

const char *s3_home_hour(char out[9], int64_t now)
{
    return shell.config ? shell_clock(&shell, out, now) : NULL;
}

void s3_home_acked(void)
{
    resume = true;
}

void s3_home_erase_failed(void)
{
    s3_home_tell(s3_text(TEXT_SYSTEM), TEXT_CARD_STORAGE);
}

void s3_home_refuse(const desktop_t *d)
{
    static const text_t reasons[] = {
        [S3_APPS_NO_CARD] = TEXT_CARD_APP_CARD, [S3_APPS_GONE] = TEXT_CARD_MISSING,
        [S3_APPS_FULL] = TEXT_FULL, [S3_APPS_TOO_NEW] = TEXT_CARD_APP_NEWER,
        [S3_APPS_TOO_OLD] = TEXT_CARD_APP_OLDER, [S3_APPS_FOREIGN] = TEXT_CARD_APP_FOREIGN,
        [S3_APPS_OFF] = TEXT_CARD_OUT_OFF, [S3_APPS_RESERVED] = TEXT_CARD_OUT_RESERVED,
        [S3_APPS_UNLISTED] = TEXT_CARD_OUT_UNLISTED,
        [S3_APPS_BUSY] = TEXT_CARD_APP_BUSY, [S3_APPS_PORTAL] = TEXT_CARD_NET_FIRST,
    };
    _Static_assert(sizeof reasons / sizeof *reasons == S3_APPS_WAIT, "waiting is no reason");
    text_t why = TEXT_UNAVAILABLE;
    if (d->refused > S3_APPS_READY && d->refused < (int)(sizeof reasons / sizeof *reasons))
        why = d->refused == S3_APPS_NO_CARD && s3_card_foreign() ? TEXT_CARD_APP_FORMAT :
#ifdef S3_CARD
              d->refused == S3_APPS_PORTAL ? s3_home_end_first() :
#endif
              reasons[d->refused];
    /* The library may have changed while it tried, and the app gone. */
    if (s3_apps_generation() != listed)
        s3_home_list(true);
    int k = s3_apps_find(d->app);
    const char *name = k < 0 ? d->app : s3_apps_app(k, shell.settings.language).name;
    shell_refuse(&shell, &(ui_dialog_t){
        .title = name, .body = s3_text(why), .choices = {"OK"},
    });
}

/* The Portal changed settings or the apps while the shell was in front. The
 * shell takes them over before its next key or picture, or its next save
 * would put the old ones back. */
void s3_home_changed(void)
{
    if (!shell.config)
        return;
    shell_settings_t now = shell.settings;
    display(&now);
    resume |= memcmp(&now, &shell.settings, sizeof now) != 0 || s3_apps_generation() != listed;
    shell_redraw(&shell);
}

void s3_home_boot(ui_frac_t progress, bool choice)
{
    s3_home_frame_t *frame = s3_home_frame();
    s3_prepare_scene(NULL);
    if (!frame)
        return;
    gfx_surface_t layer;
    gfx_surface_init(&layer, frame->white, GFX_W, GFX_H, GFX_WHITE4);
    gfx_clear(&layer, 0);
    ui_boot(&layer, progress);
    if (choice)
        ui_boot_key(&layer, "Esc", s3_text(TEXT_BOOT_CHOICE));
    scene = (gfx_scene_t){.white = frame->white};
    s3_prepare_scene(&scene);
    shell_redraw(&shell);
}

static uint32_t s3_home_time(int index)
{
    shell_app_t a;
    s3_home_app(index, "en", &a);
    return a.id ? s3_played_seconds(a.id) : 0;
}

static void restore(desktop_t *d)
{
    if (!resume)
        return;
    resume = false;
    shell_over(&shell, -1); /* A game that closed was played longer. */
    bool reorder = memcmp(shell.settings.language, s3_preferences()->language, 3) != 0;
    display(&shell.settings);
    if (s3_apps_generation() != listed) {
        s3_home_list(false);
        reorder = true;
    }
    if (reorder)
        shell_apps(&shell, config.count);
    shell_time(&shell, s3_wall_utc(), d->now);
    for (unsigned i = 0; i < S3_NOTICES; ++i) {
        const s3_notice_t *n = s3_notice_at(i);
        const char *id = s3_notice_owner(i);
        if (!id[0])
            continue;
        os_card_t card = {
            .title = n->title, .line = n->line, .alert = n->alert, .colour = n->colour,
            .start = n->start, .end = n->end == INT64_MAX ? 0 : n->end,
        };
        shell_card(&shell, id, n->active || n->expired ? &card : NULL, d->now);
    }
    s3_home_played();
    /* A package or a transfer may have replaced every pixel. */
    shell_redraw(&shell);
}

bool s3_home_drive(void)
{
#ifdef S3_CARD
    link_drive_t now = *s3_drive();
    now.available = true;
    now.music = s3_play->count != 0 || s3_play_scanning();
    link_drive_t *old = &links.drive;
    if (now.state == old->state && now.why == old->why && now.music == old->music &&
        now.writing == old->writing && now.used == old->used && now.written == old->written)
        return false;
    if (now.state == LINK_DRIVE_BACK && old->state != LINK_DRIVE_BACK)
        looked = 0; /* The computer may have changed the apps. */
    *old = now;
    shell_link(&shell);
    return true;
#else
    return false;
#endif
}

void s3_home_played(void)
{
#ifdef S3_CARD
    s3_home_drive();
    shell_played(&shell);
#endif
}

/* Civil time owns the single wake-up and sound even inside an app.
 * Mirror dismissals so an alert cannot reappear when leaving the shell. */
static void dismissed(void)
{
    for (unsigned i = 0; i < S3_NOTICES; ++i) {
        if (!s3_notice_at(i)->expired)
            continue;
        const char *id = s3_notice_owner(i);
        unsigned j = 0;
        while (j < SHELL_CARDS && memcmp(shell.cards[j].id, id, LIVE_ID))
            ++j;
        if (j == SHELL_CARDS)
            s3_notice_dismiss(i);
    }
}

void s3_home_leave(void)
{
    if (shell.config)
        shell_go_home(&shell);
}

/* What each app may contact, its account, or the apps from outside. The view
 * borrows the page of the shell's frame, and the shell stays on its row. */
static void s3_home_view(desktop_t *d, bool (*list)(desktop_t *))
{
#ifdef S3_CARD
    if (s3_drive_pending())
        return;
#endif
    if (!s3_home_give())
        return;
    list(d);
    resume = true;
}

/* The last error for Settings. */
_Static_assert((int)SHELL_REPORT == (int)S3_CRASH_TEXT && sizeof ((s3_crash_t *)0)->app == LIVE_ID, "report");
static bool s3_home_crash(char id[LIVE_ID], char report[SHELL_REPORT])
{
    s3_crash_t crash;
    if (!s3_crash_last(&crash))
        return false;
    memcpy(id, crash.app, LIVE_ID);
    s3_crash_text(&crash, report);
    return true;
}

bool s3_home_error(void)
{
    return shell.config && shell_error_shown(&shell);
}

#ifdef S3_CARD
const char *s3_home_portal(void)
{
    return shell_portal_title(s3_preferences()->language, s3_portal()->wifi);
}

text_t s3_home_end_first(void)
{
    return s3_portal()->wifi ? TEXT_CARD_AIR_FIRST : TEXT_CARD_NET_FIRST;
}

/* An update and a transfer have to wait for the Portal's end (tools/ram). */
static bool s3_home_wait(void)
{
    if (!s3_portal_on())
        return false;
    shell_refuse(&shell, &(ui_dialog_t){.title = s3_home_portal(), .body = s3_text(s3_home_end_first()),
                                       .choices = {"OK"}});
    return true;
}

/* The Portal's page and the transfer are views of the system. They end back
 * on their row, see dispatch_event. */
static void s3_home_usb(desktop_t *d, bool portal)
{
    if (s3_drive_pending() || (!portal && s3_home_wait()) || !s3_home_give())
        return;
    s3_play_stop();
    s3_files_release();
    resume = true;
    d->row = 0;
    d->view = SYSTEM;
    if (portal) {
        s3_portal_open(); /* Or it goes on, with the same code. */
        d->portal = s3_portal()->state != USB_OFF;
    } else {
        s3_transfer_open(d->now / 1000);
    }
}

/* The switch of the one over Wi-Fi, which stays behind the shell and apps. */
static void s3_home_air(const desktop_t *d, bool on)
{
    if (on)
        s3_portal_open_wifi(!s3_drive_pending() && d->card == CARD_CLOSED);
    else if (s3_portal()->wifi)
        s3_portal_close();
}

/* The card's reader is the runtime's, which follows d->card. */
static void s3_home_update(desktop_t *d, link_ask_t what)
{
    switch (what) {
    case LINK_UPDATE_LOOK:
        if (s3_home_wait())
            break;
        s3_play_stop();
        s3_files_release();
        d->package = S3_CARD_NATIVE;
        d->installing = false;
        d->card = CARD_BUSY;
        break;
    case LINK_UPDATE_INSTALL:
        if (d->card == CARD_APPROVE) {
            d->installing = d->battery >= 20;
            d->progress = 0;
            d->card = d->installing ? CARD_BUSY : CARD_POWER;
        }
        break;
    case LINK_UPDATE_STOP:
        d->installing = false;
        d->card = CARD_CLOSED;
        links.update.state = LINK_UPDATE_FAILED;
        links.update.why = LINK_UPDATE_STOPPED;
        shell_link(&shell);
        break;
    default:
        break;
    }
}
#endif

#ifdef S3_GUARD
bool s3_guest_locked(void)
{
#ifdef S3_CARD
    return s3_locked();
#else
    return false;
#endif
}

bool s3_home_storage_busy(void)
{
    return s3_home_formatting() || (guest && guest_page_pending(guest));
}

bool s3_home_formatting(void)
{
    return links.memory.state == LINK_SD_FORMATTING;
}

bool s3_home_storage_pending(void)
{
    return s3_home_storage_busy() || links.memory.state == LINK_SD_COUNTING;
}

static void memory_request(const desktop_t *d, bool format)
{
    link_memory_t *m = &links.memory;
    if (!shell_memory_shown(&shell) || s3_home_formatting())
        return;
    storage_cancel_count(m);
    if (!format && !s3_apps_pages(&m->used_pages, &m->guest_pages, &m->index_pages))
        m->used_pages = UINT8_MAX;
    if (s3_guest_locked() || d->card != CARD_CLOSED || !guest_page_free() || s3_shot_busy() ||
        s3_play->count || s3_play_scanning() || !s3_home_give()) {
        m->state = LINK_SD_BUSY;
    } else if (format) {
        storage_format(m, (uint32_t)(d->now / 1000));
    } else {
        storage_look(m);
    }
    shell_link(&shell);
}

static void s3_home_guest_open(desktop_t *d, unsigned why)
{
    s3_home_frame_t *frame = s3_home_frame();
    bool net = s3_portal_on();
    if (!s3_home_storage_busy())
        s3_home_guest_close();
    if (net || !frame || s3_guest_locked() || d->card != CARD_CLOSED || !guest_page_free() || !s3_home_give()) {
        shell_refuse_guest(&shell, &(ui_dialog_t){
            .title = net ? s3_home_portal() : s3_text(TEXT_BOOT_TITLE),
            .body = s3_text(net ? s3_home_end_first() : TEXT_BOOT_BUSY),
            .choices = {"OK"},
        });
        return;
    }
    guest = (guest_page_t *)(void *)frame->pictures;
    guest_page_open(guest, why == LINK_GUEST_CAME_BACK ? GUEST_PAGE_BACK :
                           why == LINK_GUEST_FOR_UPDATE ? GUEST_PAGE_UPDATE : GUEST_PAGE_LIST);
    links.guest = &guest->view;
}

static void s3_home_guest(desktop_t *d, const link_request_t *q)
{
    if (q->ask == LINK_GUEST_OPEN)
        s3_home_guest_open(d, q->app);
    else if (q->ask == LINK_GUEST_CLOSE)
        s3_home_guest_close();
    if (!guest)
        return;
    switch (q->ask) {
    case LINK_GUEST_READ: guest_page_read(guest, q->app); break;
    case LINK_GUEST_WRITE: guest_page_write(guest, q->on); break;
    case LINK_GUEST_MOVE: guest_page_move(guest); break;
    case LINK_GUEST_STOP: guest_page_stop(guest); break;
    case LINK_GUEST_START: guest_page_start(guest); break;
    case LINK_GUEST_REMOVE: guest_page_remove(guest); break;
    case LINK_GUEST_AGAIN: guest_page_list(guest); break;
    default: break;
    }
    shell_link(&shell);
}

static void s3_home_asked(desktop_t *d);
bool s3_home_storage_step(desktop_t *d, uint32_t now)
{
    link_memory_t *m = &links.memory;
    if (m->state == LINK_SD_COUNTING && !shell_memory_shown(&shell))
        storage_cancel_count(m);
    if (m->state == LINK_SD_COUNTING || s3_home_formatting()) {
        bool formatting = s3_home_formatting();
        if (!storage_step(m, now))
            return false;
        if (formatting && !s3_home_formatting()) {
            looked = 0; /* Rebuild the index from the card on the next visit. */
            if (m->state == LINK_SD_DONE)
                guest_note_set(GUEST_NOTE_FILES, false);
        }
        shell_link(&shell);
        return true;
    }
    if (!guest || !guest_page_step(guest, now))
        return false;
    links.guest_here = s3_guest_here();
    shell_link(&shell);
    s3_home_asked(d);
    return true;
}

void s3_home_route(desktop_t *d, s3_next_t next)
{
    chosen = s3_guest_locked() ? next : START_SYSTEM;
    if (chosen != START_SYSTEM)
        return;
    switch (next) {
    case START_CHOICE: case START_BACK:
        shell_choose(&shell, next == START_BACK, d->now);
        break;
    case START_MENU: shell_boot(&shell, SHELL_BOOT_MENU, d->now); break;
    case START_FILES: shell_boot(&shell, SHELL_BOOT_FILES, d->now); break;
    case START_SETTINGS: shell_boot(&shell, SHELL_BOOT_SETTINGS, d->now); break;
    default: return;
    }
    s3_home_asked(d);
}

void s3_home_choose(desktop_t *d, bool back)
{
    s3_home_route(d, back ? START_BACK : START_CHOICE);
}

/* The PIN was right. What was chosen before it opens now, or once a message
 * over the home screen has been read. */
static void s3_home_chosen(desktop_t *d)
{
    if (!chosen || s3_guest_locked() || shell.dialog_open)
        return;
    if (shell.screen == SHELL_HOME)
        s3_home_route(d, chosen);
    chosen = START_SYSTEM;
}

void s3_home_moved(desktop_t *d)
{
    guest_note_t note;
    guest_note_load(&note);
    if (note.flags & GUEST_NOTE_MOVE && d->shell && d->view == HOME && shell.screen == SHELL_HOME &&
        !shell.dialog_open)
        s3_home_choose(d, false);
}
#endif

#ifdef HOME_STORE
/* Its screen shows no pictures, so it works in their part of the frame. An
 * install or a removal does not begin beside anything else that writes to the
 * card or the apps' flash. */
static void s3_home_shop(const desktop_t *d, const link_request_t *q)
{
    s3_home_frame_t *frame;
    bool busy = false;
    switch (q->ask) {
    case LINK_STORE_LOOK:
    case LINK_STORE_PAGE:
        frame = s3_home_frame();
        if (!frame || shell.screen != SHELL_STORE)
            break;
        shell_lend(&shell, NULL, 0);
        svc_store_look(frame->pictures, shell.settings.language, q->ask == LINK_STORE_PAGE ? q->store.page : 0,
                       q->ask == LINK_STORE_LOOK);
        break;
    case LINK_STORE_INSTALL:
    case LINK_STORE_REMOVE:
        busy = s3_drive_pending() || d->card != CARD_CLOSED || s3_home_wait();
        if (busy)
            svc_store_refuse();
        else if (q->ask == LINK_STORE_INSTALL)
            svc_store_install(q->app, q->store.token);
        else
            svc_store_remove(q->app, q->store.token);
        break;
    case LINK_STORE_STOP:
        svc_store_stop();
        break;
    default:
        svc_store_close();
        break;
    }
}
#endif

/* What the pages of Settings show of the runtime's state. */
static void s3_home_facts(const desktop_t *d)
{
    link_device_t now = {
        .mhz = (uint16_t)d->mhz, .screen = d->panel, .keyboard = d->keyboard,
        .motion = d->motion == MOTION_READING ? LINK_MOTION_ON :
                  d->motion == MOTION_FAILED ? LINK_MOTION_FAILED :
                  d->motion == MOTION_LOADING ? LINK_MOTION_STARTING : LINK_MOTION_OFF,
    };
    if (d->motion == MOTION_READING) {
        now.tilt[0] = (int16_t)d->tilt.x;
        now.tilt[1] = (int16_t)d->tilt.y;
        now.tilt[2] = (int16_t)d->tilt.z;
    }
    bool changed = memcmp(&now, &links.device, sizeof now) != 0;
    links.device = now;
#ifdef S3_CARD
    link_lock_t lock = {true, s3_lock_set(), (uint8_t)s3_lock_when()};
    changed |= links.lock.pin != lock.pin || links.lock.when != lock.when;
    links.lock = lock;
    const s3_portal_view_t *p = s3_portal();
    link_portal_t portal;
    memset(&portal, 0, sizeof portal); /* Its gaps are compared too. */
    portal.state = p->ended ? LINK_PORTAL_FAILED : !s3_portal_on() ? LINK_PORTAL_OFF :
                   p->wifi && p->state != USB_LISTEN ? LINK_PORTAL_STARTING : LINK_PORTAL_ON;
    portal.why = p->why;
    portal.usb = portal.state == LINK_PORTAL_ON && !p->wifi; /* Its code is on its own page. */
    if (portal.state == LINK_PORTAL_ON && p->wifi) {
        portal.address = p->address;
        memcpy(portal.code, p->code, sizeof portal.code);
        memcpy(portal.host, p->host, strnlen(p->host, sizeof portal.host - 1));
    }
    changed |= memcmp(&portal, &links.portal, sizeof portal) != 0;
    memcpy(&links.portal, &portal, sizeof portal);
    static const struct {
        uint8_t state, why;
    } says[] = {
        [CARD_UNAVAILABLE] = {LINK_UPDATE_FAILED, LINK_UPDATE_NO_CARD},
        [CARD_FORMAT] = {LINK_UPDATE_FAILED, LINK_UPDATE_CARD_FORMAT},
        [CARD_STORAGE] = {LINK_UPDATE_FAILED, LINK_UPDATE_FLASH},
        [CARD_REJECTED] = {LINK_UPDATE_FAILED, LINK_UPDATE_INVALID},
        [CARD_NO_NATIVE] = {LINK_UPDATE_FAILED, LINK_UPDATE_NO_FILE},
        [CARD_APPROVE] = {LINK_UPDATE_FOUND, 0},
        [CARD_STAGED] = {LINK_UPDATE_RESTARTING, 0},
        [CARD_POWER] = {LINK_UPDATE_FAILED, LINK_UPDATE_BATTERY},
    };
    if (d->card != CARD_CLOSED) {
        link_update_t *u = &links.update;
        uint8_t state = d->card != CARD_BUSY ? says[d->card].state :
                        d->installing ? LINK_UPDATE_INSTALLING : LINK_UPDATE_LOOKING;
        uint8_t why = d->card != CARD_BUSY ? says[d->card].why : 0;
        uint8_t percent = d->installing ? (uint8_t)(d->progress * 5) : 0;
        changed |= u->state != state || u->why != why || u->percent != percent;
        u->state = state;
        u->why = why;
        u->percent = percent;
        u->card = true;
        if (state == LINK_UPDATE_FOUND) {
            memcpy(u->version, d->checked, sizeof u->version - 1);
            u->version[sizeof u->version - 1] = 0;
        }
    }
#endif
#ifdef S3_GUARD
    changed |= links.guest_here != s3_guest_here();
    links.guest_here = s3_guest_here();
#endif
    if (changed)
        shell_link(&shell);
}

/* The sensor runs and the card is read only while their pages show. */
static void s3_home_left(desktop_t *d)
{
    bool motion = shell_motion_shown(&shell);
    if (motion && d->motion == MOTION_IDLE)
        d->motion = MOTION_LOADING;
    else if (!motion && d->motion >= MOTION_LOADING)
        d->motion = MOTION_IDLE;
#ifdef S3_CARD
    if (shell_update_shown(&shell))
        return;
    d->card = CARD_CLOSED;
    d->installing = false;
    links.update.state = LINK_UPDATE_IDLE;
#endif
}

unsigned s3_home_place(void)
{
    unsigned text = shell_text(&shell);
    return text >= SHELL_TEXT_FIELD ? S3_PLACE_FIELDS + text - SHELL_TEXT_FIELD :
           text != SHELL_TEXT_NONE ? S3_PLACE_SEARCH : S3_PLACE_NONE;
}

/* In search the arrows are keys of their own, but in Cyrillic they are letters
 * that a name can need. Fn gives the arrows then, as in a field. */
bool s3_home_typing(bool cyrillic)
{
    return shell_typing(&shell) || (cyrillic && shell_text(&shell) == SHELL_TEXT_SEARCH);
}

bool s3_home_secret(void)
{
    return shell_secret(&shell);
}

bool s3_home_editing(void)
{
    return shell.screen == SHELL_SETUP || shell.screen == SHELL_SETTINGS;
}

static void s3_home_asked(desktop_t *d)
{
    link_request_t request;
    while (shell_request(&shell, &request))
        if (request.ask == LINK_CLOCK)
            s3_wall_set_utc(request.utc);
        else if (request.ask == LINK_ERASE)
            d->erase = true;
        else if (request.ask == LINK_INTERNET)
            s3_home_view(d, s3_consent_list);
        else if (request.ask == LINK_ACCOUNTS)
            s3_home_view(d, s3_account_list);
        else if (request.ask == LINK_OUTSIDE)
            s3_home_view(d, s3_sideload_list);
#ifdef S3_CARD
        else if (request.ask == LINK_DRIVE && request.on && s3_portal_on())
            shell_refuse_drive(&shell, &(ui_dialog_t){.title = "USB", .body = s3_text(s3_home_end_first()),
                                                     .choices = {"OK"}});
        else if (request.ask == LINK_DRIVE && request.on)
            s3_drive_give();
        else if (request.ask == LINK_DRIVE)
            s3_drive_take();
        else if (request.ask == LINK_DRIVE_CLOSE)
            s3_drive_close();
        else if (request.ask == LINK_PORTAL)
            s3_home_air(d, request.on);
        else if (request.ask == LINK_PORTAL_VIEW || request.ask == LINK_SCRIPT)
            s3_home_usb(d, request.ask == LINK_PORTAL_VIEW);
        else if (request.ask >= LINK_PIN_SET && request.ask <= LINK_PIN_OFF)
            s3_lock_ask(request.ask - LINK_PIN_SET, d->now);
        else if (request.ask == LINK_LOCK_WHEN)
            d->unsaved = !s3_lock_choose(request.device);
        else if (request.ask >= LINK_UPDATE_LOOK && request.ask <= LINK_UPDATE_STOP)
            s3_home_update(d, request.ask);
#endif
#ifdef S3_GUARD
        else if (request.ask >= LINK_GUEST_OPEN && request.ask <= LINK_GUEST_CLOSE)
            s3_home_guest(d, &request);
        else if (request.ask == LINK_MEMORY_LOOK || request.ask == LINK_MEMORY_FORMAT)
            memory_request(d, request.ask == LINK_MEMORY_FORMAT);
#endif
#ifdef HOME_STORE
        else if (request.ask >= LINK_STORE_LOOK && request.ask <= LINK_STORE_CLOSE)
            s3_home_shop(d, &request);
#endif
#ifdef S3_WIFI
        else if (s3_wifi_system_ask(&request)) {
            /* The shell reads the failure before this, or the new state. */
            shell.settings.wifi = links.wifi.on;
            shell_link(&shell);
        }
#endif
#ifdef S3_BLE
        else if (s3_ble_system_ask(&request))
            shell_link(&shell);
#endif
}

bool s3_home_store(desktop_t *d)
{
#ifdef HOME_STORE
    if (!shell.config)
        return false;
    /* However the shell left it. */
    if (shell.screen != SHELL_STORE && svc_store_open())
        svc_store_close();
    bool draw = false;
    while (svc_store_facts(&links.store)) {
        /* An app that is new has to be in the launcher before Open. */
        if (s3_apps_generation() != listed)
            s3_home_list(true);
        shell_link(&shell);
        /* The next of all updates, or the first page again. */
        s3_home_asked(d);
        draw = true;
    }
    return draw;
#else
    (void)d;
    return false;
#endif
}

/* What a key in the shell asked for. `device` is whether the page about the
 * device was open before it. */
static void after(desktop_t *d, bool device)
{
#ifdef S3_GUARD
    if (!shell_memory_shown(&shell))
        storage_cancel_count(&links.memory);
#endif
    dismissed();
    s3_home_asked(d);
    s3_home_store(d);
    s3_home_left(d);
    s3_home_facts(d);
    s3_home_drive();
    if (shell_changed(&shell)) {
        save(d);
#ifdef S3_WIFI
        s3_wifi_system_clock(shell.settings.automatic);
#endif
    }
    if (!device && shell_device_shown(&shell)) {
        uint32_t kb, total;
        links.flash_free = s3_store_free() / 1024;
        links.card_free = os_space(&kb, &total) && kb <= INT32_MAX ? (int32_t)kb :
                          s3_card_foreign() ? LINK_CARD_FOREIGN : LINK_NO_CARD;
        s3_files_release();
        shell_link(&shell);
    }
}

/* Return true only when the caller should transfer control to a tool
 * or package. Release any borrowed memory before that handoff. */
bool s3_home_key(desktop_t *d, os_key_t key)
{
    restore(d);
    bool device = shell_device_shown(&shell);
    if (key.code == GO_HOME && key.kind == OS_PRESS) {
        if (!d->no_launcher &&
            ((shell.screen == SHELL_HOME && !shell.dialog_open && !shell.controls) ||
             shell.screen == SHELL_SETUP)) {
            if (!s3_home_give())
                return false;
            d->shell = false;
            if (shell.settings.done)
                save(d);
            return false;
        }
        shell_go_home(&shell);
    } else {
        uint8_t before = shell.screen;
        shell_key(&shell, key, d->now);
        if (shell.screen != before && (shell.screen == SHELL_LAUNCHER || shell.screen == SHELL_SEARCH))
            s3_home_look(d);
    }
    after(d, device);
    int open = shell_open(&shell);
    if (open < 0 || open >= config.count)
        return false;
    if (!s3_home_give())
        return false;
    s3_select(d, APPS + (unsigned)open);
    /* The launcher holds the app's tile and its group for Esc. */
    if (shell.screen != SHELL_LAUNCHER)
        shell_go_home(&shell);
    resume = true;
    return true;
}

void s3_home_open_notices(desktop_t *d)
{
    restore(d);
    bool device = shell_device_shown(&shell);
    shell_open_notices(&shell);
    after(d, device);
}

void s3_home_open_store(desktop_t *d, const char *id)
{
    restore(d);
#ifdef HOME_STORE
    bool device = shell_device_shown(&shell);
    shell_open_store(&shell, id);
    after(d, device);
#else
    s3_select(d, SYSTEM);
    memcpy(d->app, id, strnlen(id, sizeof d->app - 1));
    d->refused = S3_APPS_GONE;
    s3_home_refuse(d);
#endif
}

bool s3_home_notices_shown(void)
{
    return shell.config && shell_notices_shown(&shell);
}

void s3_home_notices(void)
{
    if (shell.config)
        shell_notices(&shell);
}

void s3_home_render(desktop_t *d)
{
#ifdef HOME_STORE
    /* The display retains the last shelf until the local page is ready.
     * A cache miss will request another draw with the network status. */
    if (shell.screen == SHELL_STORE && links.store.state == LINK_STORE_READING) {
        d->next_draw = INT64_MAX;
        return;
    }
#endif
    s3_home_frame_t *frame = s3_home_frame();
    if (!frame)
        return;
#ifdef S3_GUARD
    s3_home_chosen(d);
    if (shell_choice_over(&shell, d->now))
        s3_home_asked(d);
#endif
    restore(d);
    s3_home_facts(d);
#ifdef S3_WIFI
    shell_status(&shell, d->battery < 0 ? UINT8_MAX : d->battery, bars);
#else
    shell_status(&shell, d->battery < 0 ? UINT8_MAX : d->battery, 0);
#endif
    if ((d->unsaved || s3_storage() == S3_FAILED) && !shell.dialog_open) {
        /* Once, and once more when it was only the settings before. */
        static uint8_t warned;
        uint8_t why = s3_storage() == S3_FAILED ? 2 : 1;
        if (warned < why) {
            s3_home_tell(s3_text(TEXT_UNSAVED), TEXT_RAM_ONLY);
            warned = why;
        }
    }
    if (d->lost && !shell.dialog_open) {
        s3_home_tell(s3_text(TEXT_UNSAVED), TEXT_CARD_VALUES_LOST);
        d->lost = false;
    }
    size_t want = shell_wants(&shell);
#ifdef HOME_STORE
    if (svc_store_open())
        want = 0;
#endif
    if (want != shell.lent_size) {
        size_t capacity = sizeof frame->pictures / sizeof *frame->pictures;
        shell_lend(&shell, want && want <= capacity ? frame->pictures : NULL, want);
    }
    gfx_surface_t layer;
    gfx_surface_init(&layer, frame->white, GFX_W, GFX_H, GFX_WHITE4);
    shell_draw(&shell, &layer, &scene, d->now);
    s3_prepare_scene(&scene);
    shell_told_t told;
    while (shell_told(&shell, &told)) {
        /* The timer task already owns SHELL_ALERT. */
#ifdef S3_CARD
        if (told == SHELL_PAUSE || told == SHELL_RESUME)
            s3_play_pause(told == SHELL_PAUSE);
        if (told == SHELL_PREVIOUS || told == SHELL_NEXT)
            s3_play_move(told == SHELL_NEXT ? 1 : -1);
#endif
    }
    d->next_draw = shell_due(&shell);
}

bool s3_home_idle(const desktop_t *d)
{
    return d->shell && d->view == HOME && shell.settings.always_on && shell.clock_known;
}

int64_t s3_home_clock(int64_t now)
{
    s3_home_frame_t *frame = s3_home_frame();
    if (!frame) {
        s3_prepare_scene(NULL);
        return INT64_MAX;
    }
    gfx_surface_t layer;
    gfx_surface_init(&layer, frame->white, GFX_W, GFX_H, GFX_WHITE4);
    int64_t next = shell_idle_clock(&shell, &layer, now);
    scene = (gfx_scene_t){.white = frame->white};
    s3_prepare_scene(&scene);
    shell_redraw(&shell);
    return next;
}
