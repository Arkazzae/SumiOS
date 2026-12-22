/* Adapter between the same shell as the release firmware and the
 * single-threaded native desktop. No package is mapped while drawing
 * the shell. Return all drawing buffers to the next app on launch. */
#include "home.h"
#include "app.h"
#include "consent.h"
#include "card/files.h"
#include "civil.h"
#include "played.h"
#include "preferences.h"
#ifdef S3_CARD
#include "playback.h"
#include "drive.h"
#include "net/portal.h"
#endif
#include "store.h"
#include "card/apps.h"
#ifdef S3_WIFI
#include "wifi/system.h"
#endif
#include <string.h>

static uint32_t s3_home_time(int index);
static shell_t shell;
static gfx_scene_t scene; /* Of the picture that is being shown. */
static link_t links;
static bool resume;
#ifdef S3_WIFI
static bool wifi_runs;
#endif
static shell_config_t config = {
    .app = s3_home_app, .count = APPS - COUNTDOWN,
    .version = "SumiOS S3", .link = &links, .cover = s3_home_cover, .played = s3_home_time,
#ifdef S3_WIFI_SHOWN /* Also shows the store, Bluetooth and the Portal: for the lab. */
    .radios = true,
#endif
};
_Static_assert(SHELL_COVER_BYTES <= sizeof ((s3_home_frame_t *)0)->pictures,
               "game cover exceeds shell picture memory");

enum { BUILT_IN = APPS - COUNTDOWN };
static uint32_t listed; /* The library's generation the shell lists. */
static int64_t looked;  /* When the card was last read, 0 for never. */
static bool card_seen;

/* The built-in views, then the library's apps, as many as the shell takes. */
static void s3_home_list(bool tell)
{
    int n = s3_apps_count();
    if (n > SHELL_APPS_MAX - BUILT_IN)
        n = SHELL_APPS_MAX - BUILT_IN;
    listed = s3_apps_generation();
    config.count = BUILT_IN + n;
    if (tell)
        shell_apps(&shell, config.count);
}

/* As the launcher or search slides in: at most once a minute with a card,
 * every 10 s without one. The work borrows the page of the shell's frame,
 * so the shell draws everything again. */
static void s3_home_look(desktop_t *d)
{
    int64_t wait = card_seen ? INT64_C(60000000) : INT64_C(10000000);
    if (looked && d->now - looked < wait)
        return;
#ifdef S3_CARD
    if (s3_drive_pending() || s3_portal_writes())
        return;
#endif
    shell_lend(&shell, NULL, 0);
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

/* This record is optional. Old snapshots continue to open the small
 * launcher until first start is finished on the new home. */
enum { ENABLED, DONE, CLOCK_24, FACE, ALWAYS_ON, ICON_STYLE, FIELDS };
_Static_assert((int)FIELDS == S3_HOME_BYTES, "home record");
void s3_home_start(desktop_t *d, bool requested)
{
    uint8_t v[FIELDS];
    shell_settings_t s = {.clock_24 = true};
    display(&s);
    bool valid = s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, v, sizeof v) == sizeof v &&
                 v[ENABLED] <= 1 && v[DONE] <= 1 && v[CLOCK_24] <= 1 &&
                 v[FACE] < SHELL_LOOKS && v[ALWAYS_ON] <= 1 && v[ICON_STYLE] < SHELL_ICON_STYLES;
    if (valid) {
        s.done = v[DONE];
        s.clock_24 = v[CLOCK_24];
        s.face = v[FACE] == SHELL_WEATHER ? 0 : v[FACE];
        s.always_on = v[ALWAYS_ON];
        s.icon_style = v[ICON_STYLE];
    }
    /* A factory reset asks for the first start until somebody ends it. */
    d->shell = requested || (valid && v[ENABLED] && s.done) ||
               s3_app_load(S3_SYSTEM_ID, S3_FRESH_KEY, NULL, 0);
    if (!d->shell)
        return;
#ifdef S3_WIFI
    if (wifi_runs) { /* The shell replaces the small launcher later. */
        s.wifi = links.wifi.on;
        s.automatic = s3_wifi_automatic();
    } else
#endif
    links.wifi.connected = -1;
    links.bluetooth.connected = links.bluetooth.code = -1;
    links.card_free = LINK_NO_CARD;
    links.fixed_firmware = true;
    links.no_weather = true;
    s3_home_list(false);
    links.internet = s3_consent_listed();
#ifdef S3_CARD
    links.drive.available = true;
    config.play = s3_play;
#endif
    shell_start(&shell, &config, &s);
    shell_time(&shell, s3_wall_utc(), d->now);
    resume = true;
    if (requested && s.done) {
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
                 !s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, v, sizeof v);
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
    shell.settings.automatic = s3_wifi_automatic();
}

bool s3_home_wifi_step(void)
{
    static uint8_t bars;
    bool draw = s3_wifi_changed(), refused = s3_wifi_refused(), unsaved = s3_wifi_unsaved();
    if (!shell.config) /* The small launcher runs without the shell. */
        return false;
    if (draw)
        shell_link(&shell);
    if (bars != s3_wifi_bars()) {
        bars = s3_wifi_bars();
        draw = true;
    }
    if (refused)
        s3_home_tell("Wi-Fi", TEXT_NETWORK_REFUSED);
    else if (unsaved)
        s3_home_tell(s3_text(TEXT_UNSAVED), TEXT_RAM_ONLY);
    return draw || refused || unsaved;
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
    if (d->shell)
        s3_home_tell(s3_home_name(d->stopped_app), app[0] ? TEXT_CARD_STOPPED : TEXT_CARD_RESTARTED);
    else
        d->stopped = true;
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
        [S3_APPS_BUSY] = TEXT_CARD_APP_BUSY, [S3_APPS_PORTAL] = TEXT_CARD_NET_FIRST,
    };
    _Static_assert(sizeof reasons / sizeof *reasons == S3_APPS_WAIT, "waiting is no reason");
    text_t why = TEXT_UNAVAILABLE;
    if (d->refused > S3_APPS_READY && d->refused < (int)(sizeof reasons / sizeof *reasons))
        why = d->refused == S3_APPS_NO_CARD && s3_card_foreign() ? TEXT_CARD_APP_FORMAT :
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

/* What each app may contact. The view borrows the page of the shell's
 * frame, and the shell stays on its row. */
static void s3_home_internet(desktop_t *d)
{
#ifdef S3_CARD
    if (s3_drive_pending())
        return;
#endif
    shell_lend(&shell, NULL, 0);
    s3_consent_list(d);
    resume = true;
}

bool s3_home_typing(void)
{
    return shell_typing(&shell);
}

bool s3_home_editing(void)
{
    return shell.screen == SHELL_SETUP || shell.screen == SHELL_SETTINGS;
}

/* Return true only when the caller should transfer control to a tool
 * or package. Release any borrowed memory before that handoff. */
bool s3_home_key(desktop_t *d, os_key_t key)
{
    restore(d);
    bool device = shell_device_shown(&shell);
    if (key.code == GO_HOME && key.kind == OS_PRESS) {
        if ((shell.screen == SHELL_HOME && !shell.dialog_open && !shell.controls) ||
            shell.screen == SHELL_SETUP) {
            shell_lend(&shell, NULL, 0);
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
    dismissed();
    link_request_t request;
    while (shell_request(&shell, &request))
        if (request.ask == LINK_CLOCK)
            s3_wall_set_utc(request.utc);
        else if (request.ask == LINK_ERASE)
            d->erase = true;
        else if (request.ask == LINK_INTERNET)
            s3_home_internet(d);
#ifdef S3_CARD
        else if (request.ask == LINK_DRIVE && request.on && s3_portal_on())
            shell_refuse_drive(&shell, &(ui_dialog_t){.title = "USB", .body = s3_text(TEXT_CARD_NET_FIRST),
                                                     .choices = {"OK"}});
        else if (request.ask == LINK_DRIVE && request.on)
            s3_drive_give();
        else if (request.ask == LINK_DRIVE)
            s3_drive_take();
        else if (request.ask == LINK_DRIVE_CLOSE)
            s3_drive_close();
#endif
#ifdef S3_WIFI
        else if (s3_wifi_system_ask(&request)) {
            /* The shell reads the failure before this, or the new state. */
            shell.settings.wifi = links.wifi.on;
            shell_link(&shell);
        }
#endif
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
    int open = shell_open(&shell);
    if (open < 0 || open >= config.count)
        return false;
    s3_select(d, COUNTDOWN + open);
    shell_go_home(&shell);
    shell_lend(&shell, NULL, 0);
    resume = true;
    return true;
}

void s3_home_render(desktop_t *d)
{
    s3_home_frame_t *frame = s3_home_frame();
    if (!frame)
        return;
    restore(d);
#ifdef S3_WIFI
    shell_status(&shell, d->battery < 0 ? UINT8_MAX : d->battery, s3_wifi_bars());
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
