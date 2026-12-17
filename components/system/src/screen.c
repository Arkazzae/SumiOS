#include "system/screen.h"

#include <string.h>
#include <sys/time.h>

#include "board/battery.h"
#include "board/button.h"
#include "board/keyboard.h"
#include "board/panel.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "system/keymap.h"
#include "system/settings.h"
#include "system/slots.h"
#include "ui/boot.h"

#define BATTERY_US (10 * 1000 * 1000LL)
#define HOLD_US    (500 * 1000LL) /* G0 held this long goes home. */
#define SEEN_US    16812LL        /* A frame is seen about one refresh after it is drawn. */
#define DAY        86400
#define FIRST_DAY  1767225600LL /* 1 January 2026, for a time without a date. */

enum { STACK = 8192, PRIORITY = 5, CORE = 1 };

static __attribute__((aligned(4))) uint8_t white[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];
static shell_t shell;
static keymap_t keys;
static settings_t stored;

static int64_t earliest(int64_t a, int64_t b)
{
    return a < b ? a : b;
}

static void send(const gfx_scene_t *scene, int x0, int x1)
{
    panel_window(x0, x1 - x0);
    for (int x = x0; x < x1; x += GFX_STREAM_COLUMNS) {
        int n = x1 - x < GFX_STREAM_COLUMNS ? x1 - x : GFX_STREAM_COLUMNS;
        gfx_stream(scene, x, n, panel_buffer());
        panel_send(n);
    }
}

/* The clock of the system goes on through a restart. A loss of power sends it back to 1970, which
 * says that nobody has set it. */
static int32_t clock_seconds(void)
{
    struct timeval now;
    gettimeofday(&now, NULL);
    return now.tv_sec < FIRST_DAY ? SHELL_TIME_UNKNOWN : (int32_t)(now.tv_sec % DAY);
}

static void set_clock(int32_t seconds)
{
    struct timeval now;
    gettimeofday(&now, NULL);
    time_t day = now.tv_sec < FIRST_DAY ? FIRST_DAY : now.tv_sec - now.tv_sec % DAY;
    settimeofday(&(struct timeval){.tv_sec = day + seconds}, NULL);
}

static void refuse(int app)
{
    static char title[48];
    const char *name = shell.config->apps[app].name, tail[] = " is not here yet";
    size_t n =
        strlen(name) < sizeof title - sizeof tail ? strlen(name) : sizeof title - sizeof tail;
    memcpy(title, name, n);
    memcpy(title + n, tail, sizeof tail);
    shell_refuse(
        &shell, &(ui_dialog_t){title, "It comes with a later version of CardOS.", {"OK", NULL}, 0});
}

static void carry_out(int64_t now)
{
    int app = shell_open(&shell);
    if (app >= 0)
        refuse(app);
    unsigned changes = shell_changes(&shell);
    if (changes & SHELL_BRIGHTNESS) {
        panel_backlight(shell_backlight(&shell));
        stored.brightness = shell.brightness;
        settings_save(&stored, now);
    }
    if (changes & SHELL_CLOCK)
        set_clock(shell_seconds(&shell, now));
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
    shell_start(&shell, config, stored.brightness);
    panel_backlight(shell_backlight(&shell));
    shell_time(&shell, clock_seconds(), esp_timer_get_time());
    keyboard_start();
    button_start();
    battery_start();

    int64_t battery_at = 0, pressed = -1; /* When G0 went down, INT64_MAX once it has acted. */
    bool confirmed = false;
    for (;;) {
        int64_t now = esp_timer_get_time(), wake = INT64_MAX;
        if (now >= battery_at) {
            shell_status(&shell, battery_percent(), 0);
            battery_at = now + BATTERY_US;
        }
        bool down = button_down();
        if (!down)
            pressed = -1;
        else if (pressed < 0)
            pressed = now;
        if (down && pressed != INT64_MAX) {
            if (now < pressed + HOLD_US) {
                wake = pressed + HOLD_US;
            } else {
                shell_go_home(&shell);
                pressed = INT64_MAX;
            }
        }
        os_key_t key;
        if (keymap_repeat(&keys, now, &key))
            shell_key(&shell, key, now);
        carry_out(now);

        /* Flash stands still while it is written, so settings wait until nothing moves. */
        int64_t due = shell_due(&shell);
        if (due > now)
            wake = earliest(wake, settings_flush(now));
        wake = earliest(earliest(wake, due), earliest(battery_at, keymap_next(&keys)));

        /* At most until the next battery reading, so it fits an int. */
        int64_t ms = wake <= now ? 0 : (wake - now + 999) / 1000;
        key_event_t e;
        if (keyboard_next(&e, (int)ms)) {
            now = esp_timer_get_time();
            if (keymap_event(&keys, e, now, &key))
                shell_key(&shell, key, now);
            continue;
        }
        now = esp_timer_get_time();
        if (shell_due(&shell) > now)
            continue;
        shell_draw(&shell, &s, &scene, now + SEEN_US);
        if (s.dirty_x0 < s.dirty_x1)
            send(&scene, s.dirty_x0, s.dirty_x1);
        if (!confirmed) {
            slots_confirm();
            confirmed = true;
        }
    }
}

void screen_start(const shell_config_t *config)
{
    xTaskCreatePinnedToCore(run, "screen", STACK, (void *)config, PRIORITY, NULL, CORE);
}
