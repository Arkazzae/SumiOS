/* The store: the apps of the official source, one app with what Enter does, and an install as it
 * goes. The system keeps the list and does the work. */
#include "internal.h"

#include <stdio.h>

#include "ui/store.h"

/* What shows while the list is there. */
enum { VIEW_LIST, VIEW_APP, VIEW_PROGRESS, VIEW_REMOVING, VIEW_DONE };

/* Updates first, then what is not installed, then what is, each by name. */
static const uint8_t GROUP[] = {
    [LINK_APP_UPDATE] = 0, [LINK_APP_NEW] = 1, [LINK_APP_TOO_NEW] = 1, [LINK_APP_INSTALLED] = 2};

static const link_store_t *facts(const shell_t *sh)
{
    return &sh->config->link->store;
}

static const link_app_t *app_at(const shell_t *sh, int i)
{
    return &facts(sh)->apps[i];
}

static int compare(const shell_t *sh, int i, int j)
{
    const link_app_t *a = app_at(sh, i), *b = app_at(sh, j);
    int d = GROUP[a->state] - GROUP[b->state];
    if (!d)
        d = find_order(a->name, b->name);
    return d ? d : strcmp(a->id, b->id);
}

static bool blocked(const link_app_t *a)
{
    return a->card_error || a->card_foreign;
}

static bool can_update(const link_app_t *a)
{
    return a->state == LINK_APP_UPDATE && !blocked(a);
}

static int updates(const shell_t *sh)
{
    int n = 0;
    for (int i = 0; i < sh->store_rows; i++)
        n += can_update(app_at(sh, i));
    return n;
}

/* "Update all" is the first row with two updates or more. */
static bool all_row(const shell_t *sh)
{
    return updates(sh) >= 2;
}

enum { UPDATE_PAGE = -1, PREVIOUS = -2, NEXT = -3 };

static bool previous(const shell_t *sh)
{
    return sh->store_rows && facts(sh)->page > 0;
}

static bool next(const shell_t *sh)
{
    const link_store_t *st = facts(sh);
    return sh->store_rows && st->page * LINK_APPS_MAX + st->count < st->total;
}

static int rows(const shell_t *sh)
{
    return sh->store_rows + all_row(sh) + previous(sh) + next(sh);
}

/* An offer index, or the action of a row outside the sorted offers. */
static int row_app(const shell_t *sh, int row)
{
    if (previous(sh)) {
        if (!row)
            return PREVIOUS;
        row--;
    }
    if (all_row(sh)) {
        if (!row)
            return UPDATE_PAGE;
        row--;
    }
    return row < sh->store_rows ? sh->store_order[row] : NEXT;
}

static int app_row(const shell_t *sh, int app)
{
    int row = 0;
    while (row < rows(sh) - 1 && row_app(sh, row) != app)
        row++;
    return row;
}

static void sort(shell_t *sh)
{
    const link_store_t *st = facts(sh);
    sh->store_rows = st->apps ? st->count : 0;
    for (int n = 0; n < sh->store_rows; n++) {
        int k = n;
        for (; k > 0 && compare(sh, sh->store_order[k - 1], n) > 0; k--)
            sh->store_order[k] = sh->store_order[k - 1];
        sh->store_order[k] = (uint8_t)n;
    }
}

/* The list moves as little as it has to for the selected row to show. */
static void show_row(shell_t *sh, int row, int64_t now)
{
    int count = rows(sh);
    sh->store_row = (uint8_t)clamp(row, 0, count ? count - 1 : 0);
    int top = clamp((int)sh->scroll.target, sh->store_row - VISIBLE_ROWS + 1, sh->store_row);
    top = clamp(top, 0, count > VISIBLE_ROWS ? count - VISIBLE_ROWS : 0);
    if (now < 0)
        ui_spring_rest(&sh->scroll, (float)top);
    else if (top != (int)sh->scroll.target)
        ui_spring_to(&sh->scroll, (float)top, now);
    redraw(sh);
}

static void view(shell_t *sh, int v)
{
    sh->store_view = (uint8_t)v;
    if (v == VIEW_LIST)
        show_row(sh, app_row(sh, sh->store_app), -1);
    redraw(sh);
}

void open_store(shell_t *sh)
{
    go(sh, SHELL_STORE);
    sh->store_view = VIEW_LIST;
    sh->store_app = sh->store_row = sh->store_all = 0;
    ui_spring_rest(&sh->scroll, 0);
    sh->store = (link_store_request_t){0};
    sh->store_rows = 0;
    sh->store_back = false;
    ask(sh, LINK_STORE_LOOK);
}

void close_store(shell_t *sh)
{
    uint8_t state = facts(sh)->state;
    if (state == LINK_STORE_DOWNLOADING || state == LINK_STORE_WRITING)
        ask(sh, LINK_STORE_STOP);
    ask(sh, LINK_STORE_CLOSE);
}

static void leave(shell_t *sh)
{
    close_store(sh);
    go(sh, SHELL_LAUNCHER);
}

/* Settings at a row of their main page, such as Wi-Fi. */
static void settings(shell_t *sh, int what)
{
    close_store(sh);
    go(sh, SHELL_SETTINGS);
    open_row(sh, what);
}

static void install(shell_t *sh, int app)
{
    sh->store_app = (uint8_t)app;
    ask(sh, LINK_STORE_INSTALL);
    view(sh, VIEW_PROGRESS);
}

/* The next update while all are installed, or back to the list. */
static void next_update(shell_t *sh)
{
    for (int i = 0; i < sh->store_rows; i++)
        if (can_update(app_at(sh, sh->store_order[i]))) {
            install(sh, sh->store_order[i]);
            return;
        }
    sh->store_all = 0;
    view(sh, VIEW_LIST);
}

/* Opens the app from the launcher, as if it was chosen there. */
static void open_app(shell_t *sh)
{
    const char *id = app_at(sh, sh->store_app)->id;
    for (int i = 0; i < sh->apps; i++) {
        shell_app_t a = app_of(sh, i);
        if (a.id && !strncmp(a.id, id, sizeof app_at(sh, 0)->id)) {
            leave(sh);
            choose_entry(sh, i);
            return;
        }
    }
}

static void dialog(shell_t *sh, int asking, text_t title, text_t body, text_t first, text_t second)
{
    sh->asking = (uint8_t)asking;
    sh->dialog = (ui_dialog_t){title ? say(sh, title) : NULL,
                               body ? say(sh, body) : NULL,
                               {say(sh, first), second ? say(sh, second) : NULL},
                               0,
                               false};
    sh->dialog_open = true;
    redraw(sh);
}

void store_dialog(const shell_t *sh, ui_dialog_t *d, char *out)
{
    const char *l = sh->settings.language;
    const link_store_t *st = facts(sh);
    if (sh->asking == ASK_REMOVE)
        d->title = text_remove_title(l, out, 64, app_at(sh, sh->store_app)->name);
    else if (!d->body)
        d->body = text_no_space_body(l, out, 192, (int)st->need_kb, (int)st->most_kb);
}

/* Only card removal runs in the background. */
void store_remove_app(shell_t *sh)
{
    const link_app_t *a = app_at(sh, sh->store_app);
    if (blocked(a) || (a->state != LINK_APP_INSTALLED && a->state != LINK_APP_UPDATE))
        return;
    ask(sh, LINK_STORE_REMOVE);
    if (a->card)
        view(sh, VIEW_REMOVING);
}

static void card_problem(shell_t *sh, bool foreign)
{
    dialog(sh, ASK_STORE, foreign ? TEXT_STORE_CARD_FOREIGN : TEXT_STORE_CARD_ERROR,
           foreign ? TEXT_STORE_CARD_FOREIGN_BODY : TEXT_STORE_CARD_ERROR_BODY, TEXT_OK, 0);
}

/* What happened to an install or a removal while it shows. */
static void installed(shell_t *sh)
{
    const link_store_t *st = facts(sh);
    if (st->state == LINK_STORE_DONE) {
        if (sh->store_view == VIEW_REMOVING) {
            view(sh, VIEW_LIST);
            return;
        }
        sh->store_done++;
        if (sh->store_all)
            next_update(sh);
        else
            view(sh, VIEW_DONE);
        return;
    }
    if (st->state != LINK_STORE_FAILED)
        return;
    view(sh, VIEW_LIST);
    sh->store_all = 0;
    if (st->why == LINK_STORE_CARD_ERROR || st->why == LINK_STORE_CARD_FOREIGN)
        card_problem(sh, st->why == LINK_STORE_CARD_FOREIGN);
    else if (st->why == LINK_STORE_LIBRARY_FULL)
        dialog(sh, ASK_STORE, TEXT_STORE_LIBRARY_FULL, TEXT_STORE_LIBRARY_FULL_BODY, TEXT_OK, 0);
    else if (st->why == LINK_STORE_NO_ROOM)
        dialog(sh, ASK_STORE, TEXT_NO_SPACE, 0, TEXT_OK, 0);
    else if (st->why == LINK_STORE_CUT)
        dialog(sh, ASK_STORE, TEXT_DOWNLOAD_STOPPED, TEXT_DOWNLOAD_STOPPED_BODY, TEXT_OK, 0);
    else if (st->why == LINK_STORE_NEEDS_SYSTEM)
        dialog(sh, ASK_STORE, TEXT_NEEDS_NEWER, 0, TEXT_OK, 0);
    else if (st->why == LINK_STORE_DAMAGED)
        dialog(sh, ASK_STORE, TEXT_FILE_MISMATCH, TEXT_FILE_MISMATCH_BODY, TEXT_OK, 0);
}

void store_link(shell_t *sh)
{
    /* The selected app stays selected as the list sorts again. */
    const link_store_t *st = facts(sh);
    bool same = st->apps && st->token == sh->store.token && st->count == sh->store_rows &&
                sh->store_rows;
    int app = same ? row_app(sh, sh->store_row) : -1;
    sh->store = (link_store_request_t){st->token, st->page};
    sort(sh);
    /* Never confirm a removal against a changed list. */
    if (!same && sh->asking == ASK_REMOVE) {
        sh->dialog_open = false;
        sh->asking = ASK_NONE;
    }
    /* A list read again may be shorter. */
    if (!same || st->state < LINK_STORE_READY || sh->store_app >= sh->store_rows) {
        sh->store_view = VIEW_LIST;
        sh->store_app = sh->store_all = 0;
    }
    if (!same && st->state == LINK_STORE_READY && !sh->store_rows && st->page) {
        /* A shorter index may have lost the requested page. Start again at the first. */
        ask(sh, LINK_STORE_LOOK);
    } else if (!same && sh->store_rows) {
        int first = previous(sh), last = rows(sh) - 1 - next(sh);
        show_row(sh, sh->store_back ? last : first, -1);
        sh->store_back = false;
    } else if (sh->store_view == VIEW_PROGRESS || sh->store_view == VIEW_REMOVING)
        installed(sh);
    else if (sh->store_view == VIEW_LIST && sh->store_rows)
        show_row(sh, app >= 0 ? app_row(sh, app) : sh->store_row, -1);
}

/* What Enter does on the app shown, by its button. */
static void choose(shell_t *sh)
{
    const link_app_t *a = app_at(sh, sh->store_app);
    bool second = sh->store_button == 1;
    if (blocked(a) && a->state != LINK_APP_TOO_NEW) {
        if (a->state == LINK_APP_INSTALLED && !second)
            open_app(sh);
        else {
            view(sh, VIEW_LIST);
            card_problem(sh, a->card_foreign);
        }
        return;
    }
    switch (a->state) {
    case LINK_APP_NEW:
        install(sh, sh->store_app);
        break;
    case LINK_APP_TOO_NEW:
        settings(sh, ROW_UPDATE);
        break;
    default:
        if (second) {
            view(sh, VIEW_LIST);
            dialog(sh, ASK_REMOVE, 0, a->card ? TEXT_REMOVE_CARD_BODY : TEXT_REMOVE_BODY,
                   TEXT_CANCEL, TEXT_REMOVE);
        } else if (a->state == LINK_APP_UPDATE)
            install(sh, sh->store_app);
        else
            open_app(sh);
    }
}

static void turn_page(shell_t *sh, bool back)
{
    sh->store_back = back;
    sh->store.page = back ? facts(sh)->page - 1 : facts(sh)->page + 1;
    ask(sh, LINK_STORE_PAGE);
}

static void list_key(shell_t *sh, os_key_t key, int64_t now)
{
    if (key.kind == OS_PRESS && key.code == OS_KEY_LEFT && previous(sh)) {
        turn_page(sh, true);
    } else if (key.kind == OS_PRESS && key.code == OS_KEY_RIGHT && next(sh)) {
        turn_page(sh, false);
    } else if ((key.code == OS_KEY_UP || key.code == OS_KEY_DOWN) && rows(sh)) {
        int to = clamp(sh->store_row + (key.code == OS_KEY_UP ? -1 : 1), 0, rows(sh) - 1);
        if (to != sh->store_row)
            show_row(sh, to, now);
    } else if (key.code == OS_KEY_ENTER && key.kind == OS_PRESS && rows(sh)) {
        int app = row_app(sh, sh->store_row);
        if (app == PREVIOUS || app == NEXT) {
            turn_page(sh, app == PREVIOUS);
            return;
        }
        if (app == UPDATE_PAGE) {
            sh->store_all = (uint8_t)updates(sh);
            sh->store_done = 0;
            next_update(sh);
            return;
        }
        sh->store_app = (uint8_t)app;
        sh->store_button = 0;
        view(sh, VIEW_APP);
    } else if (key.code == OS_KEY_ESC && key.kind == OS_PRESS) {
        leave(sh);
    }
}

void store_key(shell_t *sh, os_key_t key, int64_t now)
{
    uint8_t state = facts(sh)->state;
    bool press = key.kind == OS_PRESS;
    if (state < LINK_STORE_READY) {
        if (key.code == OS_KEY_ESC && press)
            leave(sh);
        else if (key.code == OS_KEY_ENTER && press && state == LINK_STORE_OFFLINE)
            settings(sh, ROW_WIFI);
        else if (key.code == OS_KEY_ENTER && press && state == LINK_STORE_UNREACHABLE)
            ask(sh, sh->store.page ? LINK_STORE_PAGE : LINK_STORE_LOOK);
        return;
    }
    switch (sh->store_view) {
    case VIEW_LIST:
        list_key(sh, key, now);
        break;
    case VIEW_APP: {
        const link_app_t *a = app_at(sh, sh->store_app);
        bool two = !blocked(a) && (a->state == LINK_APP_UPDATE || a->state == LINK_APP_INSTALLED);
        if (two && (key.code == OS_KEY_LEFT || key.code == OS_KEY_RIGHT)) {
            sh->store_button = key.code == OS_KEY_RIGHT;
            redraw(sh);
        } else if (key.code == OS_KEY_ENTER && press) {
            choose(sh);
        } else if (key.code == OS_KEY_ESC && press) {
            view(sh, VIEW_LIST);
        }
        break;
    }
    case VIEW_PROGRESS:
        if (key.code == OS_KEY_ESC && press && state == LINK_STORE_DOWNLOADING)
            ask(sh, LINK_STORE_STOP);
        break;
    case VIEW_DONE:
        if (key.code == OS_KEY_ENTER && press)
            open_app(sh);
        else if (key.code == OS_KEY_ESC && press)
            view(sh, VIEW_LIST);
        break;
    }
}

/* --- Drawing --- */

static uint32_t kb(uint32_t bytes)
{
    return (bytes + 1023) / 1024;
}

static const gfx_icon_t *icon_of(const link_app_t *a, gfx_icon_t *icon)
{
    icon->data = a->icon;
    return a->icon_size ? icon : NULL;
}

/* The line under the name: the version and its size, the change, or the version there. */
static const char *line_of(const shell_t *sh, const link_app_t *a, char *out, size_t size)
{
    const char *l = sh->settings.language;
    const char *storage = say(sh, a->card ? TEXT_STORE_CARD : TEXT_STORE_FLASH);
    switch (a->state) {
    case LINK_APP_UPDATE:
        return text_app_versions(l, out, size, storage, a->have, a->version);
    case LINK_APP_INSTALLED:
        /* An indexed app on a missing card may have no known version. */
        return a->have[0] ? text_app_version(l, out, size, storage, a->have) : storage;
    default:
        return text_app_version_size(l, out, size, a->version, (int)kb(a->size));
    }
}

static void draw_list(const shell_t *sh, gfx_surface_t *s, int64_t at)
{
    enum { SHOWN = VISIBLE_ROWS + 2 };
    ui_row_t shown[SHOWN];
    gfx_icon_t icons[SHOWN];
    char values[SHOWN][16];
    float scroll = ui_spring_at(&sh->scroll, at);
    int first = clamp((int)scroll, 0, 255), count = 0;
    for (; count < SHOWN && first + count < rows(sh); count++) {
        int app = row_app(sh, first + count);
        if (app == PREVIOUS || app == NEXT) {
            text_t name = app == PREVIOUS ? TEXT_STORE_PREVIOUS : TEXT_STORE_NEXT;
            shown[count] = (ui_row_t){.label = say(sh, name)};
            continue;
        }
        if (app == UPDATE_PAGE) {
            text_t name = facts(sh)->total > LINK_APPS_MAX ? TEXT_STORE_UPDATE_PAGE : TEXT_UPDATE_ALL;
            snprintf(values[count], sizeof values[count], "%d", updates(sh));
            shown[count] = (ui_row_t){.icon = &gfx_icon_install,
                                      .label = say(sh, name),
                                      .value = values[count]};
            continue;
        }
        const link_app_t *a = app_at(sh, app);
        const char *value = a->state == LINK_APP_UPDATE      ? say(sh, TEXT_NEW_VERSION)
                            : a->state == LINK_APP_INSTALLED ? say(sh, TEXT_APP_INSTALLED)
                                                             : values[count];
        text_size_kb(sh->settings.language, values[count], sizeof values[count], (int)kb(a->size));
        shown[count] =
            (ui_row_t){.icon = icon_of(a, &icons[count]), .label = a->name, .value = value};
    }
    const link_store_t *st = facts(sh);
    const char *title = say(sh, TEXT_STORE);
    char page[48];
    if (st->total > LINK_APPS_MAX) {
        unsigned pages = (st->total - 1) / LINK_APPS_MAX + 1;
        snprintf(page, sizeof page, "%s  %u/%u", title, (unsigned)st->page + 1, pages);
        title = page;
    }
    ui_list(s, &(ui_list_t){status(sh, NULL), title, shown, count,
                            sh->store_row - first, (ui_frac_t)((scroll - (float)first) * UI_ONE)});
}

static void draw_app(const shell_t *sh, gfx_surface_t *s)
{
    const link_app_t *a = app_at(sh, sh->store_app);
    gfx_icon_t icon;
    char line[64];
    ui_store_app_t v = {.status = status(sh, NULL),
                        .icon = icon_of(a, &icon),
                        .name = a->name,
                        .line = line_of(sh, a, line, sizeof line)};
    switch (a->state) {
    case LINK_APP_NEW:
        v.buttons[0] = say(sh, a->card ? TEXT_INSTALL_CARD : TEXT_INSTALL);
        break;
    case LINK_APP_UPDATE:
        v.buttons[0] = say(sh, TEXT_UPDATE_APP);
        v.buttons[1] = say(sh, TEXT_REMOVE);
        break;
    case LINK_APP_INSTALLED:
        v.buttons[0] = say(sh, TEXT_OPEN);
        v.buttons[1] = say(sh, TEXT_REMOVE);
        break;
    case LINK_APP_TOO_NEW:
        v.note = say(sh, TEXT_NEEDS_NEWER);
        v.buttons[0] = say(sh, TEXT_UPDATE_SYSTEM);
        break;
    }
    if (blocked(a) && a->state != LINK_APP_TOO_NEW) {
        v.note = say(sh, a->card_foreign ? TEXT_STORE_CARD_FOREIGN : TEXT_STORE_CARD_ERROR);
        v.buttons[0] = say(sh, a->state == LINK_APP_INSTALLED ? TEXT_OPEN : TEXT_OK);
        v.buttons[1] = NULL;
    }
    if (!v.note && a->state == LINK_APP_INSTALLED && (a->incompatible || a->newer_system))
        v.note = say(sh, TEXT_UPDATE_NEEDS_NEWER);
    if (!v.note)
        v.summary = a->summary;
    v.selected = sh->store_button;
    ui_store_app(s, &v);
}

static void draw_progress(const shell_t *sh, gfx_surface_t *s)
{
    const link_store_t *st = facts(sh);
    const link_app_t *a = app_at(sh, sh->store_app);
    const char *l = sh->settings.language;
    bool writing = st->state == LINK_STORE_WRITING;
    int percent = writing ? 100 : (int)((uint64_t)st->done * 100 / a->size);
    gfx_icon_t icon;
    char line[64], what[64];
    ui_store_progress_t p = {.status = status(sh, NULL),
                             .icon = icon_of(a, &icon),
                             .name = a->name,
                             .line = line_of(sh, a, line, sizeof line)};
    if (sh->store_all) {
        p.what = text_of_count(l, what, sizeof what, sh->store_done + 1, sh->store_all);
        p.percent = (sh->store_done * 100 + percent) / sh->store_all;
    } else {
        p.what = writing ? say(sh, TEXT_INSTALLING_APP)
                         : text_downloading(l, what, sizeof what, (int)(st->done / 1024),
                                            (int)kb(a->size));
        p.percent = percent;
    }
    p.esc = writing ? NULL : say(sh, TEXT_ESC_STOPS);
    ui_store_progress(s, &p);
}

static void draw_done(const shell_t *sh, gfx_surface_t *s)
{
    const link_app_t *a = app_at(sh, sh->store_app);
    gfx_icon_t icon;
    ui_store_app(s, &(ui_store_app_t){.status = status(sh, NULL),
                                      .icon = icon_of(a, &icon),
                                      .name = a->name,
                                      .line = say(sh, TEXT_APP_DONE),
                                      .hint = say(sh, TEXT_ESC_TO_STORE),
                                      .buttons = {say(sh, TEXT_OPEN)}});
}

void draw_store(const shell_t *sh, gfx_surface_t *s, int64_t at)
{
    const link_store_t *st = facts(sh);
    ui_store_note_t note = {.status = status(sh, NULL), .title = say(sh, TEXT_STORE)};
    ui_row_t row = {0};
    switch (st->state) {
    case LINK_STORE_CLOSED:
    case LINK_STORE_CONNECTING:
        note.line = say(sh, TEXT_STORE_CONNECTING);
        break;
    case LINK_STORE_CHECKING:
        note.line = say(sh, TEXT_STORE_CHECKING);
        break;
    case LINK_STORE_OFFLINE:
        note.line = say(sh, TEXT_STORE_NEEDS_WIFI);
        row = (ui_row_t){.icon = &gfx_icon_wifi, .label = say(sh, TEXT_WIFI_SETTINGS)};
        note.row = &row;
        break;
    case LINK_STORE_UNREACHABLE:
        note.line = say(sh, TEXT_STORE_UNREACHABLE);
        row = (ui_row_t){.label = say(sh, TEXT_STORE_TRY_AGAIN)};
        note.row = &row;
        break;
    default:
        if (sh->store_view == VIEW_APP)
            draw_app(sh, s);
        else if (sh->store_view == VIEW_PROGRESS)
            draw_progress(sh, s);
        else if (sh->store_view == VIEW_REMOVING) {
            note.line = say(sh, TEXT_REMOVING_CARD);
            ui_store_note(s, &note);
        } else if (sh->store_view == VIEW_DONE)
            draw_done(sh, s);
        else if (sh->store_rows)
            draw_list(sh, s, at);
        else
            ui_store_note(s, &(ui_store_note_t){note.status, note.title, say(sh, TEXT_STORE_EMPTY),
                                                NULL, true});
        return;
    }
    ui_store_note(s, &note);
}
