/* The page of the last error: its report as it goes into a bug report, the same in every language.
 */
#include "internal.h"

const char *error_name(const shell_t *sh, char out[LIVE_ID])
{
    char report[SHELL_REPORT];
    if (!sh->config->error || !sh->config->error(out, report))
        return NULL;
    if (!out[0])
        return "SumiOS";
    for (int i = 0; i < sh->config->count; i++) {
        shell_app_t a = app_of(sh, i);
        if (a.id && !strncmp(a.id, out, LIVE_ID))
            return a.name;
    }
    return out; /* The app is gone. */
}

void draw_error(const shell_t *sh, gfx_surface_t *s)
{
    char id[LIVE_ID], report[SHELL_REPORT];
    ui_status_t bar = status(sh, NULL);
    ui_status(s, &bar);
    gfx_style_t title = ui_style(UI_FONT_TITLE, UI_FOCUS, GFX_LEFT);
    gfx_style_t line = ui_style(&gfx_font_mono_13, UI_FOCUS, GFX_LEFT);
    gfx_style_t note = ui_style(UI_FONT_STATUS, UI_SECONDARY, GFX_LEFT);
    const char *name = say(sh, TEXT_LAST_ERROR), *hint = say(sh, TEXT_ERROR_NOTE);
    gfx_text(s, 12, 22, name, strlen(name), &title);
    gfx_text(s, 12, 128, hint, strlen(hint), &note);
    if (!sh->config->error || !sh->config->error(id, report))
        return;
    int y = 43;
    for (const char *p = report; *p; y += 17) {
        size_t n = strcspn(p, "\n");
        gfx_text_ellipsis(s, 12, y, p, n, 216, &line);
        p += n + (p[n] == '\n');
    }
}
