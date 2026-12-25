/* The first start: the language, a network and its password or else the date and time, the time
 * zone and the keys. Esc goes one step back, and every step after the language can be passed. */
#include "internal.h"

#include "ui/setup.h"

static int language_row(const shell_t *sh)
{
    int i = TEXT_LANGUAGES - 1;
    while (i > 0 && strcmp(text_codes[i], sh->settings.language))
        i--;
    return i;
}

/* From the country of the networks in reach, else from the language. */
static int guess(const shell_t *sh)
{
    const char *country = sh->config->link->wifi.country;
    int city = sh->config->wifi && country[0] ? city_of_country(country) : -1;
    if (city < 0)
        city = city_of_country(say(sh, TEXT_COUNTRY));
    return city < 0 ? sh->settings.city : city;
}

static void enter(shell_t *sh, int step)
{
    sh->step = (uint8_t)step;
    sh->edit = EDIT_NONE;
    sh->depth = 0;
    switch (step) {
    case STEP_LANGUAGE:
        open_page(sh, PAGE_LANGUAGE, language_row(sh));
        break;
    case STEP_NETWORKS:
        sh->clock_typed = false;
        open_page(sh, PAGE_NETWORKS, 0);
        break;
    case STEP_CLOCK:
        sh->clock_typed = true;
        open_editor(sh, EDIT_CLOCK, 0);
        break;
    case STEP_ZONE:
        sh->guess = (uint8_t)guess(sh);
        open_page(sh, PAGE_ZONES, 0);
        break;
    }
    redraw(sh);
}

void setup_start(shell_t *sh)
{
    go(sh, SHELL_SETUP);
    sh->keep = KEEP_FIRST;
    enter(sh, STEP_LANGUAGE);
}

void setup_next(shell_t *sh)
{
    switch (sh->step) {
    case STEP_LANGUAGE:
        /* A time typed before the zone is asked is in the zone of the language. */
        sh->settings.city = (uint8_t)guess(sh);
        enter(sh, sh->config->wifi ? STEP_NETWORKS : STEP_CLOCK);
        break;
    case STEP_NETWORKS:
        enter(sh, STEP_CLOCK);
        break;
    case STEP_PASSWORD:
    case STEP_CLOCK:
        enter(sh, STEP_ZONE);
        break;
    case STEP_ZONE:
        enter(sh, STEP_KEYS);
        break;
    default:
        sh->settings.done = true;
        change(sh);
        wipe(sh);
        go(sh, SHELL_HOME);
    }
}

void setup_back(shell_t *sh)
{
    switch (sh->step) {
    case STEP_NETWORKS:
        enter(sh, STEP_LANGUAGE);
        break;
    case STEP_PASSWORD:
        enter(sh, STEP_NETWORKS);
        break;
    case STEP_CLOCK:
        enter(sh, sh->config->wifi ? STEP_NETWORKS : STEP_LANGUAGE);
        break;
    case STEP_ZONE:
        enter(sh, sh->clock_typed ? STEP_CLOCK : STEP_NETWORKS);
        break;
    case STEP_KEYS:
        enter(sh, STEP_ZONE);
        break;
    }
}

void setup_key(shell_t *sh, os_key_t key, int64_t now)
{
    if (sh->edit)
        editor_key(sh, key, now);
    else if (sh->step != STEP_KEYS)
        page_key(sh, key, now);
    else if (key.kind == OS_PRESS && key.code == OS_KEY_ENTER)
        setup_next(sh);
    else if (key.kind == OS_PRESS && key.code == OS_KEY_ESC)
        setup_back(sh);
}

/* The pages as the first start shows them: "Hello" over the languages, and a question over the
 * time zones while the network has set the clock. */
void draw_step_page(const shell_t *sh, gfx_surface_t *s, ui_list_t *list, ui_row_t *selected,
                    int64_t at)
{
    char time[9], title[40];
    switch (sh->step) {
    case STEP_LANGUAGE:
        list->title = text_in(text_codes[sh->rows[0]], TEXT_HELLO);
        selected->value = say(sh, TEXT_ENTER);
        ui_hello(s, list);
        return;
    case STEP_NETWORKS:
        list->title = say(sh, TEXT_WIFI);
        break;
    case STEP_ZONE:
        if (city_time(sh, time, sh->guess, at) && !sh->clock_typed)
            list->title = text_is_it(sh->settings.language, title, sizeof title, time);
        break;
    }
    ui_list(s, list);
}

void draw_setup(const shell_t *sh, gfx_surface_t *s, int64_t at)
{
    if (sh->edit) {
        draw_editor(sh, s);
    } else if (sh->step == STEP_KEYS) {
        /* The only language with a second layout, see system/keymap.h. */
        bool second = !strcmp(sh->settings.language, "ru");
        ui_keys(s, &(ui_keys_t){
                       status(sh, NULL),
                       say(sh, TEXT_GOOD_TO_KNOW),
                       {"G0", "Esc", "A\xe2\x80\x93Z", second ? "Alt + Shift" : NULL},
                       {say(sh, TEXT_KEY_HOME), say(sh, TEXT_KEY_BACK), say(sh, TEXT_KEY_SEARCH),
                        say(sh, TEXT_KEY_LAYOUT)},
                       say(sh, TEXT_START)});
    } else {
        draw_page(sh, s, at);
    }
}
