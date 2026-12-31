#pragma once
static const char *opt(int i)
{
    return strings[i][0] ? strings[i] : NULL;
}

static void paint(gfx_surface_t *out, int mode, int selected, int count, int wifi, int icon,
                  int pct)
{
    gfx_surface_t s = *out;
    ui_frac_t progress = pct * UI_ONE / 100;
    if (mode == 0) {
        ui_track_row_t rows[4];
        for (int i = 0; i < 4; i++)
            rows[i] = (ui_track_row_t){opt(1 + i * 2), opt(2 + i * 2)};
        ui_track_list(&s, &(ui_track_list_t){.title = opt(0),
                                             .rows = rows,
                                             .count = min(count, 4),
                                             .selected = selected,
                                             .status = {.wifi = wifi ? 3 : 0, .battery = 85},
                                             .hint = {opt(9), opt(10), opt(11)}});
    } else if (mode == 1) {
        ui_track_warning(&s, &(ui_track_warning_t){.title = opt(0),
                                                   .body = opt(1),
                                                   .note = opt(2),
                                                   .choices = {opt(3), opt(4)},
                                                   .selected = selected});
    } else if (mode == 2) {
        ui_track(&s, &(ui_track_t){.show = icon,
                                   .amount = progress,
                                   .main = "SumiOS",
                                   .side = opt(5),
                                   .title = opt(0),
                                   .lines = {opt(1), opt(2)},
                                   .choices = {opt(3), opt(4)},
                                   .selected = selected});
    } else {
        ui_boot(&s, progress);
        ui_boot_key(&s, "Esc", "wybór systemu");
    }
}
