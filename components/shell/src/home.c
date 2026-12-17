/* Home. */
#include "internal.h"

#include "ui/home.h"

enum { LOW_BATTERY = 15 };

void home_key(shell_t *sh, os_key_t key)
{
    if (key.kind != OS_PRESS)
        return;
    if (key.code == OS_KEY_ENTER || key.code == OS_KEY_RIGHT)
        go(sh, SHELL_LAUNCHER);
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
