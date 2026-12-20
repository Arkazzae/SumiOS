/* Adapter between the same shell as the release firmware and the
 * single-threaded native desktop. No package is mapped while drawing
 * the shell. Return all drawing buffers to the next app on launch. */
#include "home.h"
#include "app.h"
#include "card/files.h"
#include "civil.h"
#include "preferences.h"
#ifdef S3_CARD
#include "playback.h"
#endif
#include "store.h"
#include <string.h>

static shell_t shell;
static link_t links;
static bool resume;
static shell_config_t config = {
    .app = s3_home_app, .count = VIEW_END - COUNTDOWN,
    .version = "SumiOS S3", .link = &links, .cover = s3_home_cover,
};
_Static_assert(SHELL_COVER_BYTES <= sizeof ((s3_home_frame_t *)0)->pictures,
               "game cover exceeds shell picture memory");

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
    d->shell = requested || (valid && v[ENABLED] && s.done);
    if (!d->shell)
        return;
    links.wifi.connected = -1;
    links.bluetooth.connected = links.bluetooth.code = -1;
    links.card_free = LINK_NO_CARD;
    links.fixed_firmware = true;
    links.no_weather = true;
#ifdef S3_CARD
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
}

void s3_home_refuse(unsigned view)
{
    shell_app_t a;
    s3_home_app(view - COUNTDOWN, shell.settings.language, &a);
    shell_refuse(&shell, &(ui_dialog_t){
        .title = a.name, .body = s3_text(TEXT_UNAVAILABLE), .choices = {"OK"},
    });
}

static const char *identity(unsigned i)
{
    shell_app_t a;
    s3_home_app(s3_app_view(i) - COUNTDOWN, "en", &a);
    return a.id;
}

static void restore(desktop_t *d)
{
    if (!resume)
        return;
    resume = false;
    bool reorder = memcmp(shell.settings.language, s3_preferences()->language, 3) != 0;
    display(&shell.settings);
    if (reorder)
        shell_apps(&shell, config.count);
    shell_time(&shell, s3_wall_utc(), d->now);
    for (unsigned i = 0; i < S3_APP_COUNT; ++i) {
        const s3_notice_t *n = s3_notice_at(i);
        os_card_t card = {
            .title = n->title, .line = n->line, .alert = n->alert, .colour = n->colour,
            .start = n->start, .end = n->end == INT64_MAX ? 0 : n->end,
        };
        shell_card(&shell, identity(i), n->active || n->expired ? &card : NULL, d->now);
    }
    s3_home_played();
    /* A package or a transfer may have replaced every pixel. */
    shell_redraw(&shell);
}

void s3_home_played(void)
{
#ifdef S3_CARD
    shell_played(&shell);
#endif
}

/* Civil time owns the single wake-up and sound even inside an app.
 * Mirror dismissals so an alert cannot reappear when leaving the shell. */
static void dismissed(void)
{
    for (unsigned i = 0; i < S3_APP_COUNT; ++i) {
        if (!s3_notice_at(i)->expired)
            continue;
        const char *id = identity(i);
        unsigned j = 0;
        while (j < SHELL_CARDS && memcmp(shell.cards[j].id, id, LIVE_ID))
            ++j;
        if (j == SHELL_CARDS)
            s3_notice_dismiss(i);
    }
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
        shell_key(&shell, key, d->now);
    }
    dismissed();
    link_request_t request;
    while (shell_request(&shell, &request))
        if (request.ask == LINK_CLOCK)
            s3_wall_set_utc(request.utc);
    if (shell_changed(&shell))
        save(d);
    if (!device && shell_device_shown(&shell)) {
        uint32_t kb, total;
        links.flash_free = s3_store_free() / 1024;
        links.card_free = os_space(&kb, &total) && kb <= INT32_MAX ? (int32_t)kb : LINK_NO_CARD;
        s3_files_release();
        shell_link(&shell);
    }
    int open = shell_open(&shell);
    if (open < 0 || open >= config.count)
        return false;
    d->selection = COUNTDOWN + open;
    shell_go_home(&shell);
    shell_lend(&shell, NULL, 0);
    resume = true;
    return true;
}

static void composite(const gfx_scene_t *scene, uint16_t *columns)
{
    for (int x = 0; x < GFX_W; x += 8) {
        gfx_stream(scene, x, 8, columns);
        for (int y = 0; y < GFX_H; ++y)
            for (int i = 0; i < 8; ++i)
                pixels[y * GFX_W + x + i] = columns[i * GFX_ROWS + y];
    }
}

void s3_home_render(desktop_t *d)
{
    s3_home_frame_t *frame = s3_home_frame();
    if (!frame)
        return;
    restore(d);
    shell_status(&shell, d->battery < 0 ? UINT8_MAX : d->battery, 0);
    if ((d->unsaved || s3_storage() == S3_FAILED) && !shell.dialog_open) {
        static bool warned;
        if (!warned) {
            shell_refuse(&shell, &(ui_dialog_t){
                .title = s3_text(TEXT_UNSAVED), .body = s3_text(TEXT_RAM_ONLY), .choices = {"OK"},
            });
            warned = true;
        }
    }
    size_t want = shell_wants(&shell);
    if (want != shell.lent_size) {
        size_t capacity = sizeof frame->pictures / sizeof *frame->pictures;
        shell_lend(&shell, want && want <= capacity ? frame->pictures : NULL, want);
    }
    gfx_surface_t layer;
    gfx_surface_init(&layer, frame->white, GFX_W, GFX_H, GFX_WHITE4);
    gfx_scene_t scene;
    shell_draw(&shell, &layer, &scene, d->now);
    composite(&scene, frame->columns);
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
    if (!frame)
        return INT64_MAX;
    gfx_surface_t layer;
    gfx_surface_init(&layer, frame->white, GFX_W, GFX_H, GFX_WHITE4);
    int64_t next = shell_idle_clock(&shell, &layer, now);
    composite(&(gfx_scene_t){.white = frame->white}, frame->columns);
    shell_redraw(&shell);
    return next;
}
