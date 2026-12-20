#include "system/screen.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/lock.h>
#include <sys/time.h>

#include "board/audio.h"
#include "board/battery.h"
#include "board/button.h"
#include "board/keyboard.h"
#include "board/panel.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "files.h"
#include "direct/direct.h"
#include "link.h"
#include "portal/device.h"
#include "portal/live.h"
#include "vpn/vpn.h"
#include "radio/radio.h"
#include "shell/cities.h"
#include "system/apps.h"
#include "system/awake.h"
#include "system/keymap.h"
#include "system/play.h"
#include "system/run.h"
#include "system/services.h"
#include "system/settings.h"
#include "system/slots.h"
#include "system/store.h"
#include "system/update.h"
#include "system/web_store.h"
#include "text.h"
#include "ui/boot.h"
#include "values.h"

#define BATTERY_US (10 * 1000 * 1000LL)
#define HOLD_US    (500 * 1000LL)  /* G0 held this long goes home. */
#define BOUNCE_US  (20 * 1000LL)   /* A shorter press of G0 is the contact bouncing. */
#define SEEN_US    16812LL         /* A frame is seen about one refresh after it is drawn. */
#define CALL_US    (3000 * 1000LL) /* An app may take this long for a call, */
#define CLOSE_US   (1000 * 1000LL) /* and this long to close. */
#define QUIET_US   (100 * 1000LL)  /* Saved values are written when the app will not draw sooner. */
#define WATCH_US   (2000 * 1000LL) /* The watchdog hears from this task at least this often. */
#define FIRST_DAY  1767225600LL    /* Before 1 January 2026 the clock has not been set. */

enum { STACK = 8192, PRIORITY = 5, CORE = 1, QUEUE = 8 };

static const char TAG[] = "apps";
static __attribute__((aligned(4))) uint8_t white[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];
static shell_t shell;
static keymap_t keys;
static settings_t stored;
static link_t link = {.wifi.connected = -1, .bluetooth.connected = -1, .card_free = LINK_NO_CARD};
static QueueHandle_t typed;
static char reopen[16]; /* The id of the app that stopped working, while its dialog is open. */
static awake_t awake;
static uint8_t shown; /* The awake_state_t the backlight shows. */
static bool idle_clock, restore_screen;
static int64_t idle_due;
static int then = -1; /* The app to open once the one in front has closed. */
static bool retell;   /* What the web portal shows as the status changed. */

/* The list that plays, as the shell sees it, and the facts it is copied from. */
static live_play_t played;
static play_facts_t facts;
_Static_assert((int)LIVE_TEXT_MAX == (int)PLAY_TEXT_MAX, "the texts of the list are copied whole");

/* Picture memory for the shell, only while it wants some. */
static uint16_t *lent;
static size_t lent_size;
/* What the shell draws over the app: the strip and the volume, or nothing. */
static gfx_scene_t over;

/* An app whose flash is about to change, from another task, until this one has let go of it. */
static TaskHandle_t task;
static _lock_t forget_lock;
static SemaphoreHandle_t forgotten;
static char forgetting[16];
static atomic_bool to_forget;
/* The password vault is local, even with a paired browser open. */
static atomic_bool private_screen;

/* The app in front. The screen task asks it for one call at a time and stays with the keys and
 * G0 meanwhile. */
typedef struct {
    int index;        /* In the catalog, -1 when no app is open. */
    int shown;        /* Its place in what the shell lists. */
    const char *name; /* In the language of the screens. The log keeps the English one. */
    const char *english;
    run_call_t call;
    bool calling, leaving, asking, first;
    os_key_t key, keys[QUEUE]; /* The key of the call, and those that wait. */
    uint8_t waiting;
    int64_t deadline, draw_at;
    int64_t chosen;   /* For the log: when Enter was pressed, */
    uint32_t started; /* how long the start took, */
    uint32_t frames;  /* and how many pictures it sent. */
    ui_dialog_t dialog;
    gfx_round_t sheet;
} front_t;

static front_t app = {.index = -1};

static int64_t earliest(int64_t a, int64_t b)
{
    return a < b ? a : b;
}

static void transmit(const gfx_scene_t *scene, int x0, int x1)
{
    panel_window(x0, x1 - x0);
    for (int x = x0; x < x1; x += GFX_STREAM_COLUMNS) {
        int n = x1 - x < GFX_STREAM_COLUMNS ? x1 - x : GFX_STREAM_COLUMNS;
        gfx_stream(scene, x, n, panel_buffer());
        /* The web portal's live screen reads the group before the panel takes it. */
        if (!private_screen && portal_watched())
            portal_live_group(x, n, panel_buffer(), x + n >= x1);
        panel_send(n);
    }
}

static void send(const gfx_scene_t *scene, int x0, int x1)
{
    if (!idle_clock)
        transmit(scene, x0, x1);
}

/* The clock of the system holds UTC and goes on through a restart. A loss of power sends it back
 * to 1970, which says that nobody has set it. */
static int64_t clock_utc(void)
{
    struct timeval now;
    gettimeofday(&now, NULL);
    return now.tv_sec < FIRST_DAY ? SHELL_TIME_UNKNOWN
                                  : (int64_t)now.tv_sec * 1000000 + now.tv_usec;
}

/* --- The app in front --- */

static void carry_with_layer(int64_t now, void **layer);

static void carry_out(int64_t now)
{
    carry_with_layer(now, NULL);
}

static void send_app(int x0, int x1)
{
    gfx_scene_t scene = over;
    scene.app = run_scene_layer();
    if (app.asking)
        scene = (gfx_scene_t){.app = scene.app, .dim = UI_DIM, .sheet = &app.sheet, .white = white};
    send(&scene, x0, x1);
}

/* The question over the app, or nothing. It takes the white layer from the shell, which draws its
 * part again after it. */
static void paint(void)
{
    gfx_surface_t s;
    gfx_surface_init(&s, white, GFX_W, GFX_H, GFX_WHITE4);
    gfx_clear(&s, 0);
    over = (gfx_scene_t){0};
    if (app.asking) {
        ui_dialog(&s, &app.dialog);
        app.sheet = ui_dialog_sheet(&app.dialog);
    }
    send_app(0, GFX_W);
    shell_redraw(&shell);
}

/* Gives the shell the picture memory it wants now. When there is none, it draws no pictures, and
 * asks again only when it wants another size. */
static void lend(void)
{
    size_t want = shell_wants(&shell);
    if (want == lent_size)
        return;
    shell_lend(&shell, NULL, 0);
    heap_caps_free(lent);
    lent_size = want;
    lent =
        want ? heap_caps_malloc(want * sizeof *lent, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) : NULL;
    if (lent)
        shell_lend(&shell, lent, want);
}

/* The strip and the volume over the app, while the app is between calls. */
static void overlay(int64_t now)
{
    gfx_surface_t s;
    gfx_surface_init(&s, white, GFX_W, GFX_H, GFX_WHITE4);
    lend();
    shell_draw(&shell, &s, &over, now + SEEN_US);
    if (s.dirty_x0 < s.dirty_x1 && !app.first) /* The first picture of the app is sent whole. */
        send_app(s.dirty_x0, s.dirty_x1);
}

static void ask(void)
{
    static char title[64];
    const char *l = stored.language;
    app.dialog = (ui_dialog_t){text_not_answering(l, title, sizeof title, app.name),
                               text_in(l, TEXT_NOT_ANSWERING_BODY),
                               {text_in(l, TEXT_WAIT), text_in(l, TEXT_CLOSE)},
                               1,
                               false};
    app.asking = true;
    ESP_LOGW(TAG, "%s does not answer", app.english);
    paint();
}

static void end(void **layer)
{
    int64_t open_us = esp_timer_get_time() - app.chosen;
    run_end_to(layer);
    private_screen = false;
    ESP_LOGI(TAG, "%s: closed, %lu pictures in %lld ms, heap %u free, largest block %u",
             app.english, (unsigned long)app.frames, open_us / 1000,
             heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    apps_keep();
    app.index = -1;
    retell = true;
    app.asking = false;
    keys.typing = false;
    over = (gfx_scene_t){0};
    shell_over(&shell, -1);
}

static void refuse(const os_package_t *p, run_start_t why)
{
    static char title[64], body[112];
    const char *l = stored.language, *name = catalog_name(p, l);
    if (why == RUN_TOO_NEW) {
        snprintf(title, sizeof title, "%s", text_in(l, TEXT_TOO_NEW));
        text_too_new_body(l, body, sizeof body, name);
    } else if (why == RUN_TOO_OLD) {
        snprintf(title, sizeof title, "%s", text_in(l, TEXT_TOO_OLD));
        text_too_old_body(l, body, sizeof body, name);
    } else {
        enum { CAPS = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT };
        uint32_t need = run_need(p);
        size_t largest = heap_caps_get_largest_free_block(CAPS);
        text_no_room(l, title, sizeof title, name);
        if (need)
            text_no_room_body(l, body, sizeof body, (int)((need + 1023) / 1024),
                              (int)(largest / 1024));
        else
            snprintf(body, sizeof body, "%s", text_in(l, TEXT_APP_MEMORY_LIMIT));
        ESP_LOGW(TAG, "%s: %s, need %lu, heap %u free, largest block %u", p->name,
                 need ? "does not fit" : "app memory limit exceeded", (unsigned long)need,
                 heap_caps_get_free_size(CAPS), largest);
    }
    if (why != RUN_NO_MEMORY)
        ESP_LOGW(TAG, "%s %s", p->name,
                 why == RUN_TOO_NEW ? "needs a newer SumiOS" : "needs an older SumiOS");
    shell_refuse(&shell, &(ui_dialog_t){title, body, {text_in(l, TEXT_OK), NULL}, 0, false});
}

static void begin(run_call_t call, int64_t now)
{
    app.call = call;
    app.calling = true;
    app.deadline = now + (call == RUN_CLOSE ? CLOSE_US : CALL_US);
    if (call == RUN_OPEN)
        run_open(now);
    else if (call == RUN_KEY)
        run_key(&app.key, now);
    else if (call == RUN_DRAW)
        run_draw(now + SEEN_US);
    else
        run_close();
}

/* --- Apps on the card --- */

static bool card_seen;   /* The last look at the folder found a card. */
static bool refresh_due; /* The folder is read once no app is open and the store is idle. */
static bool copying;     /* An app the user chose is being copied, so the screen shows it. */
static int64_t copy_drawn, refreshed;
static atomic_bool card_asked; /* See screen_card. */
static bool cover_waits;       /* Only the most recent choice needs a read. */

/* No pin says when a card goes in or what was put on it, so the folder is read again when the
 * apps are looked for, once the launcher stands still. Each look mounts the card or tries to, so it
 * comes every 10 s at most while no card was there, and every minute with one. */
enum {
    WAIT_FOR_CARD = -1,
    COPY_FRAME_US = 100 * 1000,
    NO_CARD_US = 10 * 1000 * 1000,
    REFRESH_US = 60 * 1000 * 1000,
};

/* What the shell lists, by place: every app in flash first, then those on the card as far as there
 * is room. Entries of the library. */
static uint16_t listed[SHELL_APPS_MAX];
static int listed_count;

static int relist(void)
{
    const library_t *l = apps_library();
    int n = 0;
    for (int installed = 1; installed >= 0; installed--)
        for (int i = 0; i < library_count(l) && n < SHELL_APPS_MAX; i++)
            if (library_app(l, i, "en").installed == installed)
                listed[n++] = (uint16_t)i;
    return listed_count = n;
}

/* The place of entry `i` of the library in what the shell lists, or -1. */
static int place_of(int i)
{
    for (int k = 0; k < listed_count; k++)
        if (listed[k] == i)
            return k;
    return -1;
}

/* The library changed: the shell lists it again, and an app to open next goes. */
static void reshow(void)
{
    relist();
    then = -1;
    shell_apps(&shell, listed_count);
}

/* Nothing else uses the card's apps folder or the free pages of flash: no update reads the card,
 * and the store neither installs nor waits to keep what it wrote. */
static bool card_free(void)
{
    return !store_writing() && !update_busy();
}

static void app_of(int i, const char *language, shell_app_t *out)
{
    library_app_t a = library_app(apps_library(), listed[i], language);
    *out =
        (shell_app_t){a.name, a.english, a.icon, a.group == OS_GROUP_GAMES ? SHELL_GAMES : 0, a.id};
}

/* A frame takes only covers in flash. For the chosen game the icon stands in until a cover
 * arrives from the card. Small covers alone never start a read. */
static const uint8_t *cover_of(int i, uint8_t *room)
{
    _Static_assert((int)SHELL_COVER_BYTES == (int)OS_COVER_BYTES,
                   "the shell takes covers as they are");
    const uint8_t *cover = library_cover(apps_library(), listed[i]);
    if (room)
        cover_waits = !cover;
    return cover;
}

static void show_cover(int i, const uint8_t *cover)
{
    shell_cover_ready(&shell, place_of(i), cover);
}

static void read_cover(void)
{
    if (apps_cover_busy(show_cover) || !cover_waits || apps_looking() || !card_free())
        return;
    cover_waits = false;
    int place = shell_cover_wanted(&shell);
    if (card_seen && place >= 0)
        apps_cover_start(listed[place], keyboard_wake);
}

static uint32_t played_of(int i)
{
    return run_played(library_app(apps_library(), listed[i], "en").id);
}

static void draw_now(void)
{
    gfx_surface_t s;
    gfx_scene_t scene = {.white = white};
    gfx_surface_init(&s, white, GFX_W, GFX_H, GFX_WHITE4);
    lend();
    shell_draw(&shell, &s, &scene, esp_timer_get_time() + SEEN_US);
    if (s.dirty_x0 < s.dirty_x1)
        send(&scene, s.dirty_x0, s.dirty_x1);
}

/* The library works in this task for seconds at a time: the watchdog hears of it, and a copy the
 * user waits for shows how far it is, a few times a second. */
static void working(const char *id, uint32_t done, uint32_t size)
{
    esp_task_wdt_reset();
    if (!copying || !id || !size)
        return;
    int percent = (int)((uint64_t)done * 100 / size);
    int64_t now = esp_timer_get_time();
    int i = library_find(apps_library(), id);
    if (i < 0 || percent == shell.copying || (now < copy_drawn + COPY_FRAME_US && done < size))
        return;
    copy_drawn = now;
    library_app_t a = library_app(apps_library(), i, stored.language);
    shell_copying(&shell, a.name, a.icon, percent);
    draw_now();
}

/* The card is read on another task, which wakes this one when it is done. */
static void looked(void)
{
    keyboard_wake();
}

/* What the look found, with flash alone: nothing at all when nothing changed. */
static void look_end(void)
{
    bool changed, again, seen = card_seen;
    card_seen = apps_look_end(&changed, &again);
    refreshed = esp_timer_get_time();
    /* New files left for the next look come after a frame. */
    refresh_due |= again || apps_library()->more;
    if (changed || card_seen != seen)
        reshow();
    if (!again && (!card_seen || !apps_library()->more))
        store_indexed(card_seen, listed, listed_count);
}

/* Why app `name`, `english` in the log, did not open: a library_open_t, or WAIT_FOR_CARD. An app
 * in flash is refused here too when it needs another interface, with the dialog and log line that
 * refuse gives. */
static void refuse_card(const char *name, const char *english, int why)
{
    static char title[64], body[160];
    const char *l = stored.language, *text = body;
    switch (why) {
    case LIBRARY_NO_CARD:
        text_card_app_no_card(l, title, sizeof title, name);
        text = text_in(l, TEXT_CARD_APP_NO_CARD_BODY);
        break;
    case LIBRARY_FULL:
        text_card_app_full(l, title, sizeof title, name);
        text = text_in(l, TEXT_CARD_APP_FULL_BODY);
        break;
    case LIBRARY_TOO_NEW:
        snprintf(title, sizeof title, "%s", text_in(l, TEXT_TOO_NEW));
        text_too_new_body(l, body, sizeof body, name);
        break;
    case LIBRARY_TOO_OLD:
        snprintf(title, sizeof title, "%s", text_in(l, TEXT_TOO_OLD));
        text_too_old_body(l, body, sizeof body, name);
        break;
    case WAIT_FOR_CARD:
        snprintf(title, sizeof title, "%s", text_in(l, TEXT_CARD_APP_WAIT));
        text_card_app_wait_body(l, body, sizeof body, name);
        break;
    default:
        text_card_app_gone(l, title, sizeof title, name);
        text = text_in(l, TEXT_CARD_APP_GONE_BODY);
        break;
    }
    if (why == LIBRARY_TOO_NEW || why == LIBRARY_TOO_OLD)
        ESP_LOGW(TAG, "%s %s", english,
                 why == LIBRARY_TOO_NEW ? "needs a newer SumiOS" : "needs an older SumiOS");
    else
        ESP_LOGW(TAG, "an app from the card did not open: %d", why);
    shell_refuse(&shell, &(ui_dialog_t){title, text, {text_in(l, TEXT_OK), NULL}, 0, false});
}

/* Opens entry `i` of the library, copied from the card first when the card has the version to
 * run. The store writes into free pages, so no copy starts while it does. */
static void open_app(int i, int64_t now, void **layer)
{
    char id[16], name[32], english[32];
    library_app_t a = library_app(apps_library(), i, stored.language);
    snprintf(id, sizeof id, "%s", a.id);
    snprintf(name, sizeof name, "%s", a.name);
    snprintf(english, sizeof english, "%s", a.english);
    /* A web install also settles on this task, with no mapped app. Refuse a
     * launch only for the duration of a write or the scan that commits it. */
    if (store_writing() || store_indexing()) {
        refuse_card(name, english, WAIT_FOR_CARD);
        return;
    }
    web_store_release(&link.store);
    /* A read that runs ends first: the app then has the memory, and a copy the folder. */
    apps_cover_drop();
    if (apps_looking()) {
        if (card_free()) {
            look_end();
        } else {
            apps_look_drop();
            refresh_due = true;
        }
        if ((i = library_find(apps_library(), id)) < 0) {
            refuse_card(name, english, LIBRARY_GONE);
            return;
        }
        a = library_app(apps_library(), i, stored.language);
    }
    bool card = !a.flash;
    if (card && layer && *layer) {
        heap_caps_free(*layer);
        *layer = NULL;
    }
    if (card && !card_free()) {
        refuse_card(name, english, WAIT_FOR_CARD);
        return;
    }
    int index;
    copying = card;
    copy_drawn = 0;
    library_open_t why = apps_open(i, &index);
    copying = false;
    if (shell.copying >= 0)
        shell_copying(&shell, NULL, NULL, -1);
    if (card)
        reshow();
    if (why != LIBRARY_READY) {
        refuse_card(name, english, why);
        return;
    }
    i = place_of(library_find(apps_library(), id));
    const os_package_t *p = catalog_app(apps_catalog(), index);
    shell_over(&shell, i);
    lend(); /* The app gets the memory of the pictures. */
    run_start_t started = run_start_with_layer(index, layer);
    if (started != RUN_OPENED) {
        shell_over(&shell, -1);
        refuse(p, started);
        return;
    }
    private_screen = !strcmp(id, "passwords");
    app = (front_t){.index = index,
                    .shown = i,
                    .name = catalog_name(p, stored.language),
                    .english = p->name,
                    .first = true,
                    .draw_at = INT64_MAX};
    app.chosen = now;
    retell = true;
    app.started = (uint32_t)(esp_timer_get_time() - now);
    memset(white, 0, sizeof white);
    over = (gfx_scene_t){0};
    keys.typing = false;
    begin(RUN_OPEN, now);
}

/* A call has returned. */
static void returned(int64_t now, void **next_layer)
{
    app.calling = false;
    if (app.asking) {
        app.asking = false;
        paint();
    }
    if (app.call == RUN_OPEN) {
        app.draw_at = now;
    } else if (app.call == RUN_KEY) {
        app.leaving |= !run_used() && app.key.code == OS_KEY_ESC && app.key.kind == OS_PRESS;
        app.draw_at = now;
    } else if (app.call == RUN_DRAW) {
        gfx_surface_t *layer = run_layer();
        int x0 = app.first ? 0 : layer->dirty_x0 & ~7;
        int x1 = app.first ? GFX_W : (layer->dirty_x1 + 7) & ~7;
        if (x0 < x1)
            send_app(x0, x1);
        app.frames++;
        if (app.first)
            ESP_LOGI(TAG, "%s: started in %lu us, first picture %lld us after Enter", app.english,
                     (unsigned long)app.started, esp_timer_get_time() - app.chosen);
        app.first = false;
        app.draw_at = run_next() - SEEN_US;
    } else {
        end(next_layer);
    }
}

/* Moves the app on, and returns when it needs the screen task next. */
static int64_t step(int64_t now)
{
    if (app.calling) {
        if (!run_done()) {
            if (now >= app.deadline && !app.asking)
                ask();
            return app.asking ? INT64_MAX : app.deadline;
        }
        void *layer = NULL;
        returned(now, then >= 0 ? &layer : NULL);
        if (app.index < 0) {
            if (then >= 0) /* Straight to the next app, without home in between. */
                carry_with_layer(now, &layer);
            if (layer)
                heap_caps_free(layer);
            return now;
        }
    }
    /* With the strip the arrows are arrows. */
    keys.typing = run_typing() && shell.strip == SHELL_THINGS;
    if (!app.asking && shell_due(&shell) <= now) {
        overlay(now);
        carry_out(now);
    }
    if (app.leaving) {
        begin(RUN_CLOSE, now);
    } else if (app.waiting) {
        app.key = app.keys[0];
        memmove(app.keys, app.keys + 1, --app.waiting * sizeof *app.keys);
        begin(RUN_KEY, now);
    } else if (app.draw_at <= now) {
        begin(RUN_DRAW, now);
    } else {
        int64_t next = app.draw_at;
        if (values_waiting() && app.draw_at > now + QUIET_US)
            values_flush();
        else if (app.draw_at > now + QUIET_US)
            next = earliest(next, settings_flush(now));
        return app.asking ? next : earliest(next, shell_due(&shell));
    }
    return app.deadline;
}

static void answer(os_key_t key, int64_t now)
{
    if (key.code == OS_KEY_LEFT || key.code == OS_KEY_RIGHT) {
        int selected = key.code == OS_KEY_RIGHT;
        if (selected != app.dialog.selected) {
            app.dialog.selected = selected;
            paint();
        }
    } else if (key.kind != OS_PRESS || (key.code != OS_KEY_ENTER && key.code != OS_KEY_ESC)) {
        return;
    } else if (key.code == OS_KEY_ENTER && app.dialog.selected) {
        ESP_LOGW(TAG, "%s: stopped", app.english);
        end(NULL);
    } else {
        app.deadline = now + CALL_US;
        app.asking = false;
        paint();
    }
}

/* --- Everything around it --- */

/* The backlight as `awake` says. */
static void shine(void)
{
    if (awake.state == shown)
        return;
    if (idle_clock) {
        idle_clock = false;
        restore_screen = true;
    }
    if (awake.state == AWAKE_DARK || shown == AWAKE_DARK)
        radio_awake(awake.state != AWAKE_DARK);
    shown = awake.state;
    panel_backlight(awake_level(awake.state, shell_backlight(&shell)));
}

/* Somebody is there without a key. Says whether the screen was dark. */
static bool light(int64_t now)
{
    bool woke = awake_touch(&awake, now);
    shine();
    return woke;
}

/* Until when the app in front keeps the screen on: while its list plays, or to the end of a card
 * of its that counts. */
static int64_t held(const os_package_t *p)
{
    bool plays =
        played.state == OS_STARTING || played.state == OS_PLAYING || played.state == OS_WAITING;
    if (plays && !memcmp(played.owner, p->id, sizeof played.owner))
        return INT64_MAX;
    for (int i = 0; i < SHELL_CARDS; i++) {
        const shell_card_t *c = &shell.cards[i];
        if (c->end && !c->done && !memcmp(c->id, p->id, sizeof c->id))
            return c->end;
    }
    return 0;
}

/* Draw once a minute without touching the shell's overlay or the app's own surface. The radio,
 * the first key after sleep and time played follow the same rules as with the panel off. */
static void show_clock(int64_t now)
{
    uint8_t *pixels = heap_caps_malloc(sizeof white, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!pixels) {
        idle_due = now + BATTERY_US;
        panel_backlight(0);
        return;
    }
    gfx_surface_t s;
    gfx_surface_init(&s, pixels, GFX_W, GFX_H, GFX_WHITE4);
    idle_due = shell_idle_clock(&shell, &s, now);
    transmit(&(gfx_scene_t){.white = pixels}, 0, GFX_W);
    heap_caps_free(pixels);
    panel_backlight(1);
}

/* Dims or darkens the screen when its time has come, and returns when that is next. */
static int64_t watch(int64_t now)
{
    const os_package_t *p = app.index >= 0 ? apps_mapped() : NULL;
    awake_facts_t f = {shell_screen_off(&shell), p ? held(p) : 0,
                       p && os_package_group(p) == OS_GROUP_GAMES};
    int64_t next;
    awake_at(&awake, now, &f, &next);
    shine();
    if (awake.state == AWAKE_DARK && stored.always_on && shell.clock_known) {
        if (!idle_clock || now >= idle_due)
            show_clock(now);
        idle_clock = true;
        next = earliest(next, idle_due);
    }
    return next;
}

static void deliver(os_key_t key, int64_t now)
{
    bool on = awake_key(&awake, key, now);
    shine();
    if (!on)
        return;
    if (app.index < 0) {
        shell_key(&shell, key, now);
        carry_out(now);
    } else if (app.asking) {
        /* Keep the question visible while the app is unresponsive. */
        if (shell_volume_shortcut(&shell, key)) {
            shell_key(&shell, key, now);
            carry_out(now);
        } else {
            answer(key, now);
        }
    } else if (shell_key(&shell, key, now)) {
        carry_out(now);
    } else if (app.waiting < QUEUE) {
        app.keys[app.waiting++] = key;
    }
}

static void stopped(void)
{
    static char id[16], title[64];
    const char *l = stored.language;
    if (!run_crashed(id))
        return;
    id[sizeof id - 1] = 0;
    int i = library_find(apps_library(), id);
    if (i < 0)
        return;
    memcpy(reopen, id, sizeof reopen);
    library_app_t a = library_app(apps_library(), i, l);
    text_stopped(l, title, sizeof title, a.name);
    ESP_LOGW(TAG, "%s stopped working", a.english);
    shell_refuse(&shell, &(ui_dialog_t){title,
                                        text_in(l, TEXT_STOPPED_BODY),
                                        {text_in(l, TEXT_CLOSE), text_in(l, TEXT_REOPEN)},
                                        1,
                                        false});
}

static uint32_t settings_version;

static void save_shell(int64_t now)
{
    settings_version++;
    stored = shell.settings;
    panel_backlight(awake_level(awake.state, shell_backlight(&shell)));
    audio_volume(stored.volume);
    wifi_clock(stored.automatic);
    settings_save(&stored, now);
    retell = true;
}

/* What the shell asks for, with an app in front or not. */
static void carry_with_layer(int64_t now, void **layer)
{
    int chosen = shell_open(&shell);
    if (app.index >= 0) {
        /* The strip opens the app of what runs: the one in front closes first. */
        if (chosen >= 0 && chosen != app.shown) {
            then = chosen;
            app.leaving = true;
        }
        chosen = -1;
    } else if (chosen < 0) {
        chosen = then;
    }
    if (app.index < 0)
        then = -1;
    if (chosen >= 0 && chosen < listed_count)
        open_app(listed[chosen], now, layer);
    shell_told_t told;
    while (shell_told(&shell, &told)) {
        if (told == SHELL_PAUSE || told == SHELL_RESUME) {
            play_pause(told == SHELL_PAUSE);
        } else if (told == SHELL_PREVIOUS || told == SHELL_NEXT) {
            play_step(told == SHELL_NEXT ? 1 : -1);
        } else {
            tone_alert();
            light(now); /* The card that says so is seen. */
        }
    }
    int answered = shell_answer(&shell);
    if (reopen[0] && !shell.dialog_open) {
        int i = library_find(apps_library(), reopen);
        if (answered == 1 && i >= 0)
            open_app(i, now, NULL);
        reopen[0] = 0;
    }
    if (shell_changed(&shell))
        save_shell(now);
    link_request_t r;
    while (shell_request(&shell, &r)) {
        if (r.ask == LINK_CLOCK) {
            settimeofday(&(struct timeval){.tv_sec = (time_t)r.utc}, NULL);
        } else if (r.ask == LINK_ERASE) {
            settings_erase(); /* The networks and the bonds are in the same partition. */
            slots_restart();
        }
        if (r.ask == LINK_STORE_LOOK)
            web_store_release(&link.store);
        link_ask(&link, &r);
        memset(r.password, 0, sizeof r.password);
        if (r.ask == LINK_WIFI || r.ask == LINK_BLUETOOTH) {
            shell.settings.wifi = stored.wifi = link.wifi.on;
            shell.settings.bluetooth = stored.bluetooth = link.bluetooth.on;
            settings_version++;
            settings_save(&stored, now);
            shell_link(&shell);
        }
    }
    if (app.index < 0)
        keys.typing = shell_typing(&shell);
}

/* Nothing reads the pictures of the app `id` from now on. */
static void forget_now(const char id[16])
{
    shell_forget(&shell, id);
    if (played.picture && !memcmp(played.owner, id, sizeof played.owner)) {
        played.picture = NULL;
        shell_played(&shell);
    }
}

void screen_forget(const char id[16])
{
    if (!task)
        return;
    if (xTaskGetCurrentTaskHandle() == task) {
        forget_now(id);
        return;
    }
    _lock_acquire(&forget_lock);
    memcpy(forgetting, id, sizeof forgetting);
    atomic_store(&to_forget, true);
    keyboard_wake();
    xSemaphoreTake(forgotten, portMAX_DELAY);
    _lock_release(&forget_lock);
}

/* The facts of the list that plays, and the card an app has left. */
static void facts_in(int64_t now)
{
    if (weather_changed()) {
        os_weather_read(&shell.forecast);
        shell_redraw(&shell);
    }
    if (atomic_load(&to_forget)) {
        forget_now(forgetting);
        atomic_store(&to_forget, false);
        xSemaphoreGive(forgotten);
    }
    if (play_facts(&facts)) {
        played = (live_play_t){.state = facts.state,
                               .why = facts.why,
                               .track = facts.track,
                               .count = facts.count,
                               .live = facts.live,
                               .colour = facts.colour,
                               .seconds = facts.seconds,
                               .length = facts.length,
                               .picture = facts.picture};
        memcpy(played.title, facts.title, sizeof played.title);
        memcpy(played.line, facts.line, sizeof played.line);
        memcpy(played.says, facts.says, sizeof played.says);
        memcpy(played.owner, facts.owner, sizeof played.owner);
        shell_played(&shell);
    }
    card_post_t post;
    if (card_take(&post)) {
        os_card_t card = {post.title, post.line, post.picture, post.colour,
                          post.start, post.end,  post.alert};
        shell_card(&shell, post.id, post.gone ? NULL : &card, now);
    }
}

/* What the start after an update has to say, once its trial is over. */
static void news(void)
{
    static char title[64], body[LINK_VERSION_MAX + 340];
    char version[LINK_VERSION_MAX + 1];
    const char *l = stored.language, *running = shell.config->version;
    update_news_t n = update_news(version, body, sizeof body);
    if (n == UPDATE_NEWS_NONE)
        return;
    if (n == UPDATE_NEWS_DONE) {
        text_system_version(l, title, sizeof title, version);
    } else {
        text_back_on(l, title, sizeof title, running);
        if (n == UPDATE_NEWS_FAILED)
            text_did_not_start(l, body, sizeof body, version);
        else
            text_lost_power(l, body, sizeof body, version);
    }
    shell_refuse(&shell, &(ui_dialog_t){title, body, {text_in(l, TEXT_OK), NULL}, 0, false});
}

/* What This device shows: room for apps, and the card. Looking for a card takes a while, so only
 * as settings open. */
static void storage(void)
{
    const catalog_t *c = apps_catalog();
    uint32_t used = 0, free_kb, total_kb;
    for (int i = 0; i < c->count; i++)
        used += (catalog_app(c, i)->size + OS_APP_PAGE - 1) / OS_APP_PAGE;
    link.flash_free = (int32_t)((c->pages - used) * (OS_APP_PAGE / 1024));
    link.card_free = os_space(&free_kb, &total_kb) ? (int32_t)free_kb : LINK_NO_CARD;
    files_rest();
    shell_link(&shell);
}

/* What the web portal's status shows. Copied there, so it is told only when it changes. */
static void tell_portal(uint8_t battery)
{
    const os_package_t *p = app.index >= 0 ? catalog_app(apps_catalog(), app.index) : NULL;
    const link_name_t *network = &link.wifi.known[0]; /* Online means the first. */
    int64_t utc = clock_utc();
    bool online = link.wifi.state == LINK_ONLINE;
    portal_tell(&(portal_status_t){
        .version = shell.config->version,
        .language = stored.language,
        .zone = (int16_t)(utc == SHELL_TIME_UNKNOWN
                              ? 0
                              : city_offset(stored.city, (int32_t)(utc / 60000000))),
        .battery = battery,
        .online = online,
        .bars = link_bars(&link),
        .wifi = (const uint8_t *)network->bytes,
        .wifi_size = online ? network->len : 0,
        .app_id = p ? p->id : NULL,
        .app_name = p ? app.name : NULL,
    });
}

/* Columns the browsers of the portal miss are sent again: the app's between its calls, the
 * shell's by drawing all of it once more. The portal keeps those columns in its `stale` mask until
 * they are sent, so a request skipped here comes again later. */
static void resend(void)
{
    int x0 = 0, x1 = GFX_W;
    if (!restore_screen && (private_screen || !portal_live_wanted(&x0, &x1)))
        return;
    if (idle_clock) {
        show_clock(esp_timer_get_time());
    } else if (app.index < 0) {
        restore_screen = false;
        shell_redraw(&shell);
    } else if (!app.calling && !app.first) {
        restore_screen = false;
        send_app(x0, x1);
    }
}

/* A single HTTP worker submits a settings or Store request. Only the screen task touches the
 * shell. A timed-out request is withdrawn before the HTTP worker returns. */
static _lock_t web_lock;
static SemaphoreHandle_t web_done;
static portal_settings_t *settings_waiting;
static portal_store_request_t *shop_waiting;
static portal_result_t web_result;
static atomic_bool web_requested;

static portal_result_t web_exchange(portal_settings_t *settings, portal_store_request_t *shop)
{
    _lock_acquire(&web_lock);
    xSemaphoreTake(web_done, 0);
    settings_waiting = settings;
    shop_waiting = shop;
    web_result = PS_BUSY;
    atomic_store(&web_requested, true);
    _lock_release(&web_lock);
    keyboard_wake();
    xSemaphoreTake(web_done, pdMS_TO_TICKS(shop ? 200 : 1500));
    _lock_acquire(&web_lock);
    settings_waiting = NULL;
    shop_waiting = NULL;
    portal_result_t answer = web_result;
    _lock_release(&web_lock);
    return answer;
}

static portal_result_t web_settings(portal_settings_t *request)
{
    return web_exchange(request, NULL);
}

static portal_result_t web_shop(portal_store_request_t *request)
{
    return web_exchange(NULL, request);
}

static portal_result_t exchange_shop(portal_store_request_t *r, int64_t now)
{
    if (!stored.done || link.portal.state != LINK_PORTAL_ON)
        return PS_BUSY;
#ifdef SUMIOS_USB_PORTAL
    if (r->usb != link.portal.usb || (r->usb && portal_stopping()))
        return PS_BUSY;
#endif
    if (r->command == WEB_APP_OPEN) {
        /* Queue an existing launcher entry. Normal screen processing closes
         * the previous app and handles card copies after the HTTP reply. */
        if (store_writing() || store_indexing() || update_busy() || shell.dialog_open ||
            shell.screen == SHELL_STORE || shell.open >= 0 || then >= 0 ||
            (app.index >= 0 && (app.asking || app.leaving)))
            return PS_BUSY;
        int place = place_of(library_find(apps_library(), r->id));
        if (place < 0)
            return PS_CONFLICT;
        light(now);
        if (app.index < 0) {
            then = place;
        } else if (place != app.shown) {
            then = place;
            app.leaving = true;
        }
        return PS_OK;
    }
    if (r->command == WEB_STORE_IDS || r->command == WEB_APP_LIST) {
        if (store_writing() || store_indexing())
            return PS_BUSY;
        if (r->offset > (uint32_t)listed_count)
            return PS_INVALID;
        int i = (int)r->offset;
        if (r->command == WEB_APP_LIST) {
            portal_app_t page[PORTAL_APPS_PER_PAGE];
            size_t count = 0;
            while (i < listed_count && count < PORTAL_APPS_PER_PAGE) {
                library_app_t a = library_app(apps_library(), listed[i++], stored.language);
                const uint8_t *end = a.icon ? catalog_icon_end(a.icon, a.icon + PORTAL_APP_ICON_MAX)
                                            : NULL;
                page[count++] = (portal_app_t){a.id, a.name, a.icon, end ? (size_t)(end - a.icon) : 0};
            }
            r->written = portal_apps_json(r->buffer, r->capacity, page, count,
                                          i < listed_count ? (uint32_t)i : 0);
            return PS_OK;
        }
        while (i < listed_count && r->count < PORTAL_STORE_IDS_PER_PAGE) {
            library_app_t a = library_app(apps_library(), listed[i++], "en");
            snprintf(r->ids[r->count++], sizeof r->ids[0], "%s", a.id);
        }
        r->next = i < listed_count ? (uint32_t)i : 0;
        return PS_OK;
    }
    bool local = app.index >= 0 || shell.screen == SHELL_STORE || update_busy() ||
                 (shell.dialog_open && r->command != WEB_STORE_STATUS);
    return web_store_exchange(&link.store, r, now, local);
}

static portal_result_t exchange_settings(portal_settings_t *p, int64_t now)
{
    if (!stored.done)
        return PS_BUSY;
    if (p->fields) {
        if (p->value[PS_VERSION] != settings_version)
            return PS_CONFLICT;
        if (shell.dialog_open || shell.changed)
            return PS_BUSY;
        settings_t next = shell.settings;
        if (p->fields & (1u << PS_LANGUAGE))
            memcpy(next.language, p->value[PS_LANGUAGE] ? "pl" : "en", 3);
#define SET_IF_PRESENT(field, index) \
        if (p->fields & (1u << index)) next.field = p->value[index]
        SET_IF_PRESENT(brightness, PS_BRIGHTNESS);
        SET_IF_PRESENT(volume, PS_VOLUME);
        SET_IF_PRESENT(screen_off, PS_SCREEN_OFF);
        SET_IF_PRESENT(city, PS_CITY);
        SET_IF_PRESENT(face, PS_FACE);
        SET_IF_PRESENT(icon_style, PS_ICON_STYLE);
        SET_IF_PRESENT(clock_24, PS_CLOCK_24);
        SET_IF_PRESENT(automatic, PS_AUTOMATIC);
        SET_IF_PRESENT(always_on, PS_ALWAYS_ON);
        SET_IF_PRESENT(bluetooth, PS_BLUETOOTH);
#undef SET_IF_PRESENT
        if (!city_name(NULL, next.city) ||
            ((p->fields & ((1u << PS_SCREEN_OFF) | (1u << PS_ALWAYS_ON))) &&
             next.always_on && next.screen_off == 4))
            return PS_INVALID;
        if (next.bluetooth != stored.bluetooth) {
            link_request_t r = {.ask = LINK_BLUETOOTH, .on = next.bluetooth};
            link_ask(&link, &r);
            next.bluetooth = link.bluetooth.on;
            shell_link(&shell);
        }
        bool language = strcmp(next.language, stored.language) != 0;
        shell.settings = next;
        if (language)
            shell_apps(&shell, listed_count);
        save_shell(now);
        shell_time(&shell, clock_utc(), now);
        shell_redraw(&shell);
    }
    vpn_status_t vpn;
    vpn_status(&vpn);
    *p = (portal_settings_t){
        .vpn = vpn.state == VPN_UNAVAILABLE ? "unavailable" : "portal",
        .value = {
            [PS_VERSION] = settings_version, [PS_LANGUAGE] = !strcmp(stored.language, "pl"),
            [PS_BRIGHTNESS] = stored.brightness, [PS_VOLUME] = stored.volume,
            [PS_SCREEN_OFF] = stored.screen_off, [PS_CITY] = stored.city,
            [PS_FACE] = stored.face, [PS_ICON_STYLE] = stored.icon_style,
            [PS_CLOCK_24] = stored.clock_24, [PS_AUTOMATIC] = stored.automatic,
            [PS_ALWAYS_ON] = stored.always_on, [PS_BLUETOOTH] = stored.bluetooth,
            [PS_WIFI] = stored.wifi,
        },
    };
    return PS_OK;
}

static void serve_web(int64_t now)
{
    if (!atomic_exchange(&web_requested, false))
        return;
    _lock_acquire(&web_lock);
    if (settings_waiting || shop_waiting) {
        web_result = shop_waiting ? exchange_shop(shop_waiting, now)
                                  : exchange_settings(settings_waiting, now);
        xSemaphoreGive(web_done);
    }
    _lock_release(&web_lock);
}

static void portal_key(uint16_t code, uint8_t held, uint8_t kind)
{
    if (!private_screen)
        screen_key((os_key_t){code, held, kind});
}

static void run(void *config)
{
    gfx_surface_t s;
    gfx_scene_t scene = {.white = white};
    gfx_surface_init(&s, white, GFX_W, GFX_H, GFX_WHITE4);
    panel_start();
    ui_boot(&s, 0);
    send(&scene, 0, GFX_W);

    settings_load(&stored);
    settings_version = esp_random(); /* A stale browser tab may outlive a reboot. */
    weather_start();
    static shell_config_t c;
    c = *(const shell_config_t *)config;
    c.link = &link;
    c.play = &played;
    c.app = app_of;
    c.cover = cover_of;
    c.played = played_of;
    c.count = relist();
    apps_working(working);
    shell_start(&shell, &c, &stored);
    panel_backlight(shell_backlight(&shell));
    audio_volume(stored.volume);
    shell_time(&shell, clock_utc(), esp_timer_get_time());
    keyboard_start();
    button_start();
    battery_start();
    stopped();
    update_start(keyboard_wake);
    link_start(&link, &stored);
    play_start(keyboard_wake);
    /* A stuck app starves the idle task of this core, so the watchdog watches this task. */
    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));

    int64_t battery_at = 0, pressed = -1; /* When G0 went down, INT64_MAX once it has acted. */
    bool confirmed = false, told = false, news_told = false, woke = false;
    uint8_t battery = 0;
    uint8_t screen = SHELL_HOME;
    awake.since = esp_timer_get_time();
    for (;;) {
        esp_task_wdt_reset();
        int64_t now = esp_timer_get_time(), wake = now + WATCH_US;
        if (now >= battery_at) {
            battery = battery_percent();
            battery_at = now + BATTERY_US;
            told = true;
        }
        /* Before the facts, so that an app the store installed is there when it says so. */
        bool card_changed = false;
        if (app.index < 0 && store_settle(&card_changed)) {
            if (card_changed) {
                /* A scan that began before the rename may still describe the old file. */
                apps_look_drop();
                apps_cover_drop();
                refresh_due = true;
            }
            apps_changed();
            reshow();
        }
        if (atomic_exchange(&card_asked, false))
            refresh_due = true;
        /* Not while the launcher slides, which would stop for it. */
        bool calm = app.index < 0 && card_free() && !shell.dialog_open && shell_due(&shell) > now;
        if (calm && apps_look_done())
            look_end();
        if (app.index < 0 && !store_indexing())
            read_cover();
        if (refresh_due && calm && !apps_looking()) {
            if (apps_look_start(looked))
                refresh_due = false;
            else if (store_indexing())
                store_indexed(false, NULL, 0);
        }
        if (link_update(&link)) {
            shell_link(&shell);
            told = true;
        }
        if (told) {
            shell_status(&shell, battery, link_bars(&link));
            shell_time(&shell, clock_utc(), now);
            told = false;
            retell = true;
        }
        bool portal_on = link.portal.state == LINK_PORTAL_ON;
#ifdef SUMIOS_USB_PORTAL
        if (link.portal.usb && portal_stopping())
            portal_on = false;
#endif
        web_store_tick(&link.store, now, portal_on);
        serve_web(now);
        if (retell) {
            tell_portal(battery);
            retell = false;
        }
        if (link.wifi.state == LINK_ONLINE)
            update_daily(now);
        if (confirmed && !news_told && app.index < 0 && !shell.dialog_open && !slots_on_trial()) {
            news();
            news_told = true;
        }
        if (shell.screen != screen) {
            screen = shell.screen;
            if (screen == SHELL_SETTINGS)
                storage();
            if ((screen == SHELL_LAUNCHER || screen == SHELL_SEARCH) &&
                now - refreshed >= (card_seen ? REFRESH_US : NO_CARD_US))
                refresh_due = true;
        }
        facts_in(now);
        wake = earliest(wake, watch(now));
        bool down = button_down();
        if (!down) {
            /* A short press shows what runs over the app. One that lit the screen does not. */
            if (pressed >= 0 && pressed != INT64_MAX && now - pressed >= BOUNCE_US && !woke)
                shell_button(&shell, now);
            pressed = -1;
        } else if (pressed < 0) {
            pressed = now;
            woke = light(now);
        } else {
            light(now);
        }
        if (down && pressed != INT64_MAX) {
            if (now < pressed + HOLD_US) {
                wake = pressed + HOLD_US;
            } else {
                app.leaving = app.index >= 0;
                then = -1;
                shell_go_home(&shell);
                pressed = INT64_MAX;
            }
        }
        os_key_t key;
        if (keymap_repeat(&keys, now, &key))
            deliver(key, now);
        while (xQueueReceive(typed, &key, 0))
            deliver(key, now);

        resend();
        if (app.index >= 0) {
            wake = earliest(wake, step(now));
        } else {
            carry_out(now);
            /* Flash stands still while it is written, so settings wait until nothing moves. */
            int64_t due = shell_due(&shell);
            if (due > now)
                wake = earliest(wake, settings_flush(now));
            wake = earliest(wake, due);
        }
        wake = earliest(wake, earliest(battery_at, keymap_next(&keys)));

        int64_t ms = wake <= now ? 0 : (wake - now + 999) / 1000;
        key_event_t e;
        if (keyboard_next(&e, (int)ms)) {
            now = esp_timer_get_time();
            if (keymap_event(&keys, e, now, &key))
                deliver(key, now);
            continue;
        }
        now = esp_timer_get_time();
        if (app.index >= 0 || shell_due(&shell) > now)
            continue;
        lend();
        shell_draw(&shell, &s, &scene, now + SEEN_US);
        if (s.dirty_x0 < s.dirty_x1)
            send(&scene, s.dirty_x0, s.dirty_x1);
        carry_out(now); /* A card that ended asks for its sound. */
        if (!confirmed) {
            slots_confirm();
            confirmed = true;
            refresh_due = true; /* After the first frame, so that the card never delays it. */
        }
    }
}

/* An app put on the card from the portal shows up without waiting for the next look. */
static void portal_changed(const char *path)
{
    if (apps_holds(path))
        screen_card();
}

int connect_service(portal_service_t *request);
void connect_service_tick(bool stopping);

void screen_start(const shell_config_t *config)
{
    static StaticQueue_t queue;
    static uint8_t storage[QUEUE * sizeof(os_key_t)];
    static StaticSemaphore_t done;
    typed = xQueueCreateStatic(QUEUE, sizeof(os_key_t), storage, &queue);
    forgotten = xSemaphoreCreateBinaryStatic(&done);
    static StaticSemaphore_t completed;
    web_done = xSemaphoreCreateBinaryStatic(&completed);
    web_store_seed(esp_random());
    portal_init(&(portal_port_t){.key = portal_key,
                                 .settings = web_settings,
                                 .service = connect_service,
                                 .service_tick = connect_service_tick,
                                 .credential = profile_load,
                                 .shop = web_shop,
                                 .city_name = city_name,
                                 .vpn_hold = vpn_portal_hold,
                                 .wake = keyboard_wake,
                                 .card_enter = files_portal_enter,
                                 .card_leave = files_portal_leave,
                                 .card_hold = files_portal_hold,
                                 .card_changed = portal_changed});
    table_start();
    xTaskCreatePinnedToCore(run, "screen", STACK, (void *)config, PRIORITY, &task, CORE);
}

void screen_key(os_key_t key)
{
    xQueueSend(typed, &key, 0);
    keyboard_wake();
}

int64_t screen_dark_us(int64_t now)
{
    return awake_dark_us(&awake, now);
}

void screen_card(void)
{
    atomic_store(&card_asked, true);
    keyboard_wake();
}
