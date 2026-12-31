#include "internal.h"

#include "gfx/shape.h"
#include "ui/store.h"
#include "ui/volume.h"

static int64_t floor_div(int64_t a, int64_t b)
{
    return a / b - (a % b < 0);
}

int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

const char *say(const shell_t *sh, text_t id)
{
    return text_in(sh->settings.language, id);
}

void redraw(shell_t *sh)
{
    sh->due = INT64_MIN;
}

void go(shell_t *sh, shell_screen_t screen)
{
    if (sh->screen == SHELL_NOTICES && screen != SHELL_NOTICES)
        inbox_left(sh->config->inbox);
    if (screen != SHELL_SETTINGS)
        sh->boot = SHELL_BOOT_NONE;
    sh->screen = (uint8_t)screen;
    redraw(sh);
}

void ask(shell_t *sh, link_ask_t what)
{
    if (sh->asked_count == SHELL_ASKED_MAX)
        return;
    shell_asked_t *q = &sh->asked[sh->asked_count++];
    *q = (shell_asked_t){.ask = (uint8_t)what,
                         .on = sh->ask_on,
                         .name = sh->network,
                         .device = sh->device,
                         .app = sh->store.app};
    if (what == LINK_CLOCK)
        q->utc = sh->ask_utc;
    else
        q->store = sh->store.request;
}

void change(shell_t *sh)
{
    sh->changed = true;
    redraw(sh);
}

void wipe(shell_t *sh)
{
    memset(sh->field, 0, sizeof sh->field);
    sh->field_len = sh->cursor = 0;
}

bool same_name(const link_name_t *a, const link_name_t *b)
{
    return a->len == b->len && !memcmp(a->bytes, b->bytes, a->len);
}

/* A name from the air as text that draws: a zero byte would end it, so it becomes a box. */
const char *name_text(char out[LINK_NAME_MAX + 1], const link_name_t *name)
{
    int n = name->len < LINK_NAME_MAX ? name->len : LINK_NAME_MAX;
    for (int i = 0; i < n; i++)
        out[i] = name->bytes[i] ? name->bytes[i] : 0x7f;
    out[n] = 0;
    return out;
}

const char *device_text(const shell_t *sh, char out[LINK_NAME_MAX + 1], int device)
{
    const link_name_t *name = &sh->config->link->bluetooth.devices[device];
    if (name->len)
        return name_text(out, name);
    return text_device(sh->settings.language, out, LINK_NAME_MAX + 1, device + 1);
}

ui_status_t status(const shell_t *sh, const char *left)
{
    const link_portal_t *p = &sh->config->link->portal;
    return (ui_status_t){left, sh->wifi, sh->battery, unread(sh) > 0, false,
                         p->state == LINK_PORTAL_ON && !p->usb};
}

int32_t utc_minutes(const shell_t *sh, int64_t at)
{
    return (int32_t)floor_div(at + sh->utc, MINUTE_US);
}

/* Minutes since 1970 in the time zone of the device. */
int32_t local_minutes(const shell_t *sh, int64_t at)
{
    int32_t utc = utc_minutes(sh, at);
    return utc + city_offset(sh->settings.city, utc);
}

/* "09:41", or "9:41" for 21:41 on a 12-hour clock. */
const char *clock_text(const shell_t *sh, char out[9], int minutes)
{
    char *p = out;
    int day = (minutes % 1440 + 1440) % 1440, h = day / 60, m = day % 60;
    if (!sh->settings.clock_24)
        h = (h + 11) % 12 + 1;
    if (h >= 10 || sh->settings.clock_24)
        *p++ = (char)('0' + h / 10);
    *p++ = (char)('0' + h % 10);
    *p++ = ':';
    *p++ = (char)('0' + m / 10);
    *p++ = (char)('0' + m % 10);
    *p = 0;
    return out;
}

/* The time in a city, or NULL while the clock is not known. */
const char *city_time(const shell_t *sh, char out[9], int city, int64_t at)
{
    if (!sh->clock_known)
        return NULL;
    int32_t utc = (int32_t)floor_div(at + sh->utc, MINUTE_US);
    return clock_text(sh, out, utc + city_offset(city, utc));
}

/* Adds what the key types at the end of `text`. False when it types nothing or does not fit. */
bool type_into(char *text, uint8_t *len, int max, os_key_t key)
{
    char c[3];
    size_t n = os_key_text(&key, c);
    if (!n || *len + n > (size_t)max)
        return false;
    memcpy(text + *len, c, n);
    *len = (uint8_t)(*len + n);
    text[*len] = 0;
    return true;
}

enum { AGAIN_US = 3000000 };

/* A held Enter neither confirms nor lets go of a choice that waits for it again. */
static void dialog_key(shell_t *sh, os_key_t key, int64_t now)
{
    bool enter = key.code == OS_KEY_ENTER, again = sh->again > now;
    if (enter && key.kind == OS_REPEAT)
        return;
    if (sh->again) {
        sh->again = 0;
        redraw(sh);
    }
    if (sh->dialog.choices[1] && (key.code == OS_KEY_LEFT || key.code == OS_KEY_RIGHT)) {
        int selected = key.code == OS_KEY_RIGHT;
        if (selected != sh->dialog.selected) {
            sh->dialog.selected = selected;
            redraw(sh);
        }
    } else if (key.kind == OS_PRESS && (enter || key.code == OS_KEY_ESC)) {
        int choice = enter ? sh->dialog.selected : -1;
        if (choice == 1 && sh->dialog.twice && !again) {
            sh->again = now + AGAIN_US;
            redraw(sh);
            return;
        }
        sh->dialog_open = false;
        redraw(sh);
        if (sh->asking)
            answer_dialog(sh, choice);
        else
            sh->answer = (int8_t)choice;
    }
}

void shell_start(shell_t *sh, const shell_config_t *config, const shell_settings_t *settings)
{
    *sh = (shell_t){
        .config = config,
        .settings = *settings,
        .battery = 100,
        .answer = -1,
        .open = -1,
        .due = INT64_MIN,
        .drawn_x0 = 0,
        .drawn_x1 = GFX_W,
        .over = -1,
        .from = THING_NONE,
        .strip = THING_NONE,
        .shown_thing = {THING_NONE, THING_NONE, THING_NONE},
        .copying = -1,
        .cover_of = GAMES_NONE,
    };
    sh->settings.brightness = (uint8_t)clamp(sh->settings.brightness, 1, 10);
    if (sh->settings.icon_style >= SHELL_ICON_STYLES)
        sh->settings.icon_style = SHELL_ICONS_CLASSIC;
    ui_spring_rest(&sh->scroll, 0);
    ui_spring_rest(&sh->games_row, 0);
    launcher_start(sh);
    if (!sh->settings.done)
        setup_start(sh);
}

void shell_status(shell_t *sh, uint8_t battery, uint8_t wifi_bars)
{
    if (battery == sh->battery && wifi_bars == sh->wifi)
        return;
    sh->battery = battery;
    sh->wifi = wifi_bars;
    if (sh->screen != SHELL_SEARCH && sh->edit != EDIT_DRIVE) /* Neither shows them. */
        redraw(sh);
}

void shell_link(shell_t *sh)
{
    if (sh->screen == SHELL_STORE) {
        store_link(sh);
        redraw(sh);
        return;
    }
    if (sh->screen != SHELL_SETTINGS && sh->screen != SHELL_SETUP)
        return;
    if (sh->edit == EDIT_DRIVE) {
        drive_link(sh);
        return;
    }
    if (sh->edit == EDIT_GUEST || sh->edit == EDIT_BOOT) {
        guest_link(sh);
        return;
    }
    editor_link(sh);
    page_link(sh);
    redraw(sh);
}

void shell_time(shell_t *sh, int64_t utc, int64_t now)
{
    bool known = utc != SHELL_TIME_UNKNOWN;
    int64_t base = known ? utc - now : 0;
    if (known == sh->clock_known &&
        floor_div(now + base, MINUTE_US) == floor_div(now + sh->utc, MINUTE_US))
        return;
    sh->clock_known = known;
    sh->utc = base;
    redraw(sh);
}

static bool take(shell_t *sh, os_key_t key, int64_t now)
{
    if (key.kind != OS_RELEASE && volume_key(sh, key, now))
        return true;
    if (sh->over >= 0)
        return over_key(sh, key, now);
    if (key.kind == OS_RELEASE)
        return true;
    if (sh->dialog_open) {
        dialog_key(sh, key, now);
        return true;
    }
    switch (sh->screen) {
    case SHELL_HOME:
        return home_key(sh, key, now);
    case SHELL_LAUNCHER:
        launcher_key(sh, key, now);
        break;
    case SHELL_SEARCH:
        search_key(sh, key, now);
        break;
    case SHELL_SETTINGS:
        if (sh->edit)
            editor_key(sh, key, now);
        else
            page_key(sh, key, now);
        break;
    case SHELL_SETUP:
        setup_key(sh, key, now);
        break;
    case SHELL_STORE:
        store_key(sh, key, now);
        break;
    case SHELL_NOTICES:
        notices_key(sh, key, now);
        break;
    }
    return true;
}

bool shell_key(shell_t *sh, os_key_t key, int64_t now)
{
    int held = sh->down_count;
    while (held-- && sh->keys_down[held] != key.code) {
    }
    bool taken;
    if (sh->over >= 0 && key.kind != OS_PRESS) {
        taken = held >= 0;
        if (taken && key.kind == OS_REPEAT)
            take(sh, key, now);
    } else {
        taken = take(sh, key, now);
    }
    if (key.kind == OS_RELEASE && key.code == sh->volume_code)
        sh->volume_code = 0;
    if (key.kind == OS_RELEASE && held >= 0) {
        sh->down_count--;
        memmove(sh->keys_down + held, sh->keys_down + held + 1,
                (size_t)(sh->down_count - held) * sizeof *sh->keys_down);
    } else if (key.kind == OS_PRESS && taken && held < 0) {
        if (sh->down_count == SHELL_KEYS_DOWN) /* The oldest is forgotten. */
            memmove(sh->keys_down, sh->keys_down + 1, --sh->down_count * sizeof *sh->keys_down);
        sh->keys_down[sh->down_count++] = key.code;
    }
    return taken;
}

unsigned shell_text(const shell_t *sh)
{
    bool field = sh->edit == EDIT_NAME || (sh->edit == EDIT_PASSWORD && !sh->unlocked);
    if (sh->dialog_open)
        return SHELL_TEXT_NONE;
    switch (sh->screen) {
    case SHELL_HOME:
    case SHELL_LAUNCHER:
        return SHELL_TEXT_BEGINS;
    case SHELL_SEARCH:
        return SHELL_TEXT_SEARCH;
    case SHELL_STORE:
        return store_text(sh);
    case SHELL_SETTINGS:
    case SHELL_SETUP:
        if (sh->edit)
            return field ? SHELL_TEXT_FIELD + sh->edit : SHELL_TEXT_NONE;
        /* The keys of the last step can be tried there. */
        if ((sh->screen == SHELL_SETUP && sh->step == STEP_KEYS) ||
            (sh->depth && sh->pages[sh->depth - 1] == PAGE_ZONES))
            return SHELL_TEXT_BEGINS;
    }
    return SHELL_TEXT_NONE;
}

bool shell_typing(const shell_t *sh)
{
    return shell_text(sh) >= SHELL_TEXT_FIELD;
}

bool shell_secret(const shell_t *sh)
{
    return sh->edit == EDIT_PASSWORD || sh->edit == EDIT_PAIRING || sh->edit == EDIT_PORTAL;
}

void shell_go_home(shell_t *sh)
{
    sh->strip = THING_NONE;
    if (sh->screen == SHELL_HOME && !sh->dialog_open && !sh->controls)
        return;
    if (drive_holds(sh)) {
        /* As Esc. Under an app it waits until the app is gone. */
        os_key_t esc = {OS_KEY_ESC, 0, OS_PRESS};
        if (sh->over < 0 && sh->dialog_open)
            dialog_key(sh, esc, 0);
        else if (sh->over < 0)
            drive_key(sh, esc);
        return;
    }
    if (sh->edit == EDIT_DRIVE && sh->config->link->drive.state != LINK_DRIVE_OFF)
        ask(sh, LINK_DRIVE_CLOSE);
    if (guest_holds(sh)) {
        guest_key(sh, (os_key_t){OS_KEY_ESC, 0, OS_PRESS}, 0);
        return;
    }
    if (sh->edit == EDIT_GUEST)
        ask(sh, LINK_GUEST_CLOSE);
    sh->controls = false;
    if (sh->joining == 1)
        ask(sh, LINK_STOP);
    /* An update is written only while its page shows that. */
    if (sh->config->link->update.state == LINK_UPDATE_INSTALLING)
        ask(sh, LINK_UPDATE_STOP);
    if (sh->screen == SHELL_STORE)
        close_store(sh);
    sh->joining = 0;
    sh->dialog_open = false;
    sh->again = 0;
    sh->edit = EDIT_NONE;
    wipe(sh);
    if (sh->settings.done)
        go(sh, SHELL_HOME);
    else
        setup_start(sh);
}

int shell_open(shell_t *sh)
{
    int app = sh->open;
    sh->open = -1;
    return app;
}

bool shell_request(shell_t *sh, link_request_t *out)
{
    if (!sh->asked_count)
        return false;
    *out = (link_request_t){.ask = (link_ask_t)sh->asked[0].ask,
                            .on = sh->asked[0].on,
                            .name = sh->asked[0].name,
                            .device = sh->asked[0].device,
                            .app = sh->asked[0].app};
    if (out->ask == LINK_CLOCK)
        out->utc = sh->asked[0].utc;
    else
        out->store = sh->asked[0].store;
    if (out->ask == LINK_JOIN)
        memcpy(out->password, sh->field, sizeof out->password);
    memmove(sh->asked, sh->asked + 1, --sh->asked_count * sizeof *sh->asked);
    return true;
}

void shell_copying(shell_t *sh, const char *name, const uint8_t *icon, int percent)
{
    sh->copying = (int8_t)clamp(percent, -1, 100);
    sh->copying_name = name;
    sh->copying_icon = icon;
    shell_redraw(sh);
}

/* As the store shows an app it installs, without a way to stop: a copy cut short is lost. */
static void draw_copying(const shell_t *sh, gfx_surface_t *s)
{
    gfx_icon_t icon = {sh->copying_icon};
    ui_store_progress(s, NULL, &(ui_store_progress_t){.status = status(sh, NULL),
                                                .icon = sh->copying_icon ? &icon : NULL,
                                                .name = sh->copying_name,
                                                .line = say(sh, TEXT_MEMORY_CARD),
                                                .what = say(sh, TEXT_COPYING_APP),
                                                .percent = sh->copying});
}

void shell_refuse(shell_t *sh, const ui_dialog_t *dialog)
{
    sh->dialog = *dialog;
    sh->dialog_open = true;
    sh->again = 0;
    sh->asking = ASK_NONE;
    redraw(sh);
}

void shell_refuse_drive(shell_t *sh, const ui_dialog_t *dialog)
{
    sh->drive.asked = 0;
    shell_refuse(sh, dialog);
}

int shell_answer(shell_t *sh)
{
    int answer = sh->answer;
    sh->answer = -1;
    return answer;
}

void shell_redraw(shell_t *sh)
{
    sh->drawn_x0 = 0;
    sh->drawn_x1 = GFX_W;
    redraw(sh);
}

bool shell_changed(shell_t *sh)
{
    bool changed = sh->changed;
    sh->changed = false;
    return changed;
}

uint8_t shell_backlight(const shell_t *sh)
{
    return (uint8_t)((sh->settings.brightness * 255 + 5) / 10);
}

int64_t shell_screen_off(const shell_t *sh)
{
    static const uint16_t seconds[] = {30, 60, 120, 300};
    int i = sh->settings.screen_off;
    return i < 4 ? seconds[i] * 1000000LL : INT64_MAX;
}

int64_t shell_due(const shell_t *sh)
{
    return sh->due;
}

/* The clock shows on these screens, so they change every minute. */
static bool clock_shown(const shell_t *sh)
{
    switch (sh->screen) {
    case SHELL_HOME:
        return true;
    case SHELL_LAUNCHER:
    case SHELL_NOTICES: /* Today becomes yesterday. */
        return true;
    case SHELL_SEARCH:
        return sh->cities;
    case SHELL_SETTINGS:
        return sh->edit == EDIT_FACE || (!sh->edit && (sh->pages[sh->depth - 1] == PAGE_MAIN ||
                                                       sh->pages[sh->depth - 1] == PAGE_TIME ||
                                                       sh->pages[sh->depth - 1] == PAGE_ZONES));
    default:
        return sh->step == STEP_ZONE;
    }
}

void shell_draw(shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at)
{
    live_expire(sh, at);
    gfx_surface_clip(s,
                     &(gfx_rect_t){sh->drawn_x0, 0, (int16_t)(sh->drawn_x1 - sh->drawn_x0), GFX_H});
    gfx_clear(s, UI_BACKGROUND);
    gfx_surface_clip(s, NULL);
    gfx_surface_clean(s);
    *scene = (gfx_scene_t){.white = s->pixels};

    if (sh->copying >= 0) {
        draw_copying(sh, s);
    } else if (sh->over >= 0) {
        draw_over(sh, s, scene, at);
    } else {
        switch (sh->screen) {
        case SHELL_HOME:
            draw_home(sh, s, scene, at);
            break;
        case SHELL_LAUNCHER:
            if (sh->group) {
                games_load(sh);
                draw_games(sh, s, scene, at);
            } else {
                draw_launcher(sh, s, scene, at);
            }
            break;
        case SHELL_SEARCH:
            draw_search(sh, s, at);
            break;
        case SHELL_SETTINGS:
            if (sh->edit == EDIT_FACE)
                draw_quiet(sh, s, at, sh->trying, say(sh, (text_t)(TEXT_FACE_1 + sh->trying)));
            else if (sh->edit == EDIT_DRIVE)
                draw_drive(sh, s, at);
            else if (sh->edit == EDIT_GUEST || sh->edit == EDIT_BOOT)
                draw_guest(sh, s, at);
            else if (sh->edit)
                draw_editor(sh, s);
            else
                draw_page(sh, s, at);
            break;
        case SHELL_SETUP:
            draw_setup(sh, s, at);
            break;
        case SHELL_STORE:
            draw_store(sh, s, scene, at);
            break;
        case SHELL_NOTICES:
            draw_notices(sh, s, scene, at);
            break;
        }
    }
    bool coloured = scene->backdrop || scene->cover || scene->picture_count || scene->sprite_count;
    if (sh->again <= at)
        sh->again = 0;
    if (sh->dialog_open && sh->over < 0 && sh->copying < 0) {
        /* The shell's own dialogs about a network or a device have its name as the title. */
        char name[LINK_NAME_MAX + 1], text[192];
        ui_dialog_t dialog = sh->dialog;
        if (sh->asking >= ASK_REMOVE)
            store_dialog(sh, &dialog, text);
        else if (sh->asking == ASK_MUTE)
            dialog.title = notices_app(sh, sh->muting);
        else if (sh->asking == ASK_GUEST)
            guest_dialog(sh, &dialog, text, sizeof text);
        else if (sh->asking == ASK_DEVICE)
            dialog.title = device_text(sh, name, sh->device);
        else if (sh->asking && !dialog.title)
            dialog.title = name_text(name, &sh->network);
        if (sh->again)
            dialog.choices[1] = say(sh, TEXT_AGAIN);
        gfx_rect(s, 0, 0, GFX_W, GFX_H, (gfx_ink_t){UI_BACKGROUND, UI_DIM_ALPHA});
        ui_dialog(s, &dialog);
        if (coloured) {
            sh->sheet = ui_dialog_sheet(&dialog);
            scene->sheet = &sh->sheet;
            scene->dim = UI_DIM;
        }
    }
    if (at < sh->volume_until) {
        ui_volume(s, sh->settings.volume * 10u);
        if (!scene->sheet) {
            sh->sheet = ui_volume_sheet();
            scene->sheet = &sh->sheet;
        }
        scene->white = s->pixels;
    }

    /* Colours under the white layer change with it, so a frame with them is sent whole. */
    int16_t x0 = s->dirty_x0 < sh->drawn_x0 ? s->dirty_x0 : sh->drawn_x0;
    int16_t x1 = s->dirty_x1 > sh->drawn_x1 ? s->dirty_x1 : sh->drawn_x1;
    if (coloured || sh->coloured) {
        x0 = 0;
        x1 = GFX_W;
    }
    sh->coloured = coloured;
    sh->drawn_x0 = s->dirty_x0;
    sh->drawn_x1 = s->dirty_x1;
    s->dirty_x0 = (int16_t)(x0 & ~7);
    s->dirty_x1 = (int16_t)((x1 + 7) & ~7);

    const ui_spring_t *moves =
        sh->over >= 0                  ? NULL
        : sh->screen == SHELL_LAUNCHER ? &sh->launcher
        : sh->screen == SHELL_SETTINGS || sh->screen == SHELL_SETUP || sh->screen == SHELL_STORE ||
                sh->screen == SHELL_NOTICES
            ? &sh->scroll
            : NULL;
    bool games = sh->over < 0 && sh->screen == SHELL_LAUNCHER && sh->group;
    bool store = sh->over < 0 && sh->screen == SHELL_STORE;
    if ((moves && !ui_spring_settled(moves, at)) || (games && !games_settled(sh, at)) ||
        (store && !store_settled(sh, at)))
        sh->due = INT64_MIN;
    else if (sh->over < 0 && sh->clock_known && clock_shown(sh))
        sh->due = (floor_div(at + sh->utc, MINUTE_US) + 1) * MINUTE_US - sh->utc;
    else
        sh->due = INT64_MAX;
    int64_t live = live_due(sh, at), choice = guest_due(sh, at);
    if (choice < sh->due)
        sh->due = choice;
    if (live < sh->due)
        sh->due = live;
    if (sh->again && sh->again < sh->due)
        sh->due = sh->again;
}
