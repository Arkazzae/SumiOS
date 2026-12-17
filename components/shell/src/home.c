/* Home and the launcher. */
#include "internal.h"

#include "ui/home.h"

enum { LOW_BATTERY = 15 };

static int wrap(int i, int n)
{
    return (i % n + n) % n;
}

/* The launcher shows the chosen app when it comes back. */
void choose_app(shell_t *sh, int app)
{
    ui_spring_rest(&sh->launcher, (float)app);
    if (app != sh->config->settings) {
        sh->open = app;
        return;
    }
    go(sh, SHELL_SETTINGS);
    sh->depth = 0;
    open_page(sh, PAGE_MAIN, 0);
}

/* The row of apps wraps, so the target is kept within it: the spring moves by whole turns with it,
 * which looks the same. */
static void move_launcher(shell_t *sh, int step, int64_t now)
{
    int count = sh->config->count;
    if (!count)
        return;
    int target = (int)sh->launcher.target + step;
    int turn = target - wrap(target, count);
    sh->launcher.target -= (float)turn;
    ui_spring_to(&sh->launcher, (float)(target - turn), now);
    redraw(sh);
}

void home_key(shell_t *sh, os_key_t key)
{
    if (key.kind != OS_PRESS)
        return;
    if (key.code == OS_KEY_ENTER || key.code == OS_KEY_RIGHT)
        go(sh, SHELL_LAUNCHER);
    else
        start_search(sh, key, false);
}

void launcher_key(shell_t *sh, os_key_t key, int64_t now)
{
    bool press = key.kind == OS_PRESS;
    if (key.code == OS_KEY_LEFT || key.code == OS_KEY_RIGHT)
        move_launcher(sh, key.code == OS_KEY_LEFT ? -1 : 1, now);
    else if (!press)
        return;
    else if (key.code == OS_KEY_ENTER && sh->config->count)
        choose_app(sh, (int)sh->launcher.target);
    else if (key.code == OS_KEY_ESC)
        go(sh, SHELL_HOME);
    else
        start_search(sh, key, false);
}

void draw_home(const shell_t *sh, gfx_surface_t *s, int64_t at)
{
    char time[9], low[64];
    const char *line = NULL;
    if (sh->battery < LOW_BATTERY)
        line = text_battery_low(sh->settings.language, low, sizeof low, sh->battery);
    else if (!sh->clock_known)
        line = say(sh, TEXT_SET_THE_TIME);
    ui_home(s, &(ui_home_t){.status = status(sh, NULL),
                            .time = sh->clock_known ? clock_text(sh, time, local_minutes(sh, at))
                                                    : NULL,
                            .notice = line});
}

void draw_launcher(const shell_t *sh, gfx_surface_t *s, int64_t at)
{
    char time[9];
    ui_app_t apps[SHELL_APPS_MAX];
    int count = sh->config->count;
    memcpy(apps, sh->config->apps, (size_t)count * sizeof *apps);
    if (sh->config->settings < count)
        apps[sh->config->settings].name = say(sh, TEXT_SETTINGS);
    float position = ui_spring_at(&sh->launcher, at);
    const char *left = sh->clock_known ? clock_text(sh, time, local_minutes(sh, at)) : NULL;
    ui_launcher(s, &(ui_launcher_t){status(sh, left), apps, count, (ui_frac_t)(position * UI_ONE)});
}
