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

enum { UPDATE_PAGE = -1, OTHER_PAGE = -2 };

unsigned store_text(const shell_t *sh)
{
    if (sh->store_view != VIEW_LIST || !sh->store_rows || facts(sh)->state < LINK_STORE_READY)
        return SHELL_TEXT_NONE;
    return sh->typed_len ? SHELL_TEXT_SEARCH : SHELL_TEXT_BEGINS;
}

/* The device already reads every name when it loads a page. Typing never needs Wi-Fi. */
static bool directory(const link_store_t *st)
{
    return st->directory && st->total <= SHELL_FOUND_MAX;
}

static int local_app(const link_store_t *st, const char *id)
{
    for (int i = 0; i < st->count; i++)
        if (!strcmp(st->apps[i].id, id))
            return i;
    return OTHER_PAGE;
}

static void filter(shell_t *sh)
{
    const link_store_t *st = facts(sh);
    bool global = directory(st);
    int count = global ? (int)st->total : sh->store_rows;
    sh->found_count = 0;
    for (int pass = 0; pass <= 1; pass++) {
        for (int n = 0; n < count; n++) {
            int i = global ? n : sh->store_order[n];
            const char *id = global ? st->directory[i].id : st->apps[i].id;
            const char *name = global ? st->directory[i].name : st->apps[i].name;
            int a = find_match(name, sh->typed), b = find_match(id, sh->typed);
            if ((a < 0 || (b >= 0 && b < a) ? b : a) == pass)
                sh->found[sh->found_count++] = (uint8_t)i;
        }
    }
}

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
    if (sh->typed_len)
        return sh->found_count;
    return sh->store_rows + all_row(sh);
}

/* An offer index, or the action of a row outside the sorted offers. */
static int row_app(const shell_t *sh, int row)
{
    if (sh->typed_len) {
        const link_store_t *st = facts(sh);
        int i = sh->found[row];
        return directory(st) ? local_app(st, st->directory[i].id) : i;
    }
    if (all_row(sh)) {
        if (!row)
            return UPDATE_PAGE;
        row--;
    }
    return row < sh->store_rows ? sh->store_order[row] : UPDATE_PAGE;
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

/* Move the selection. On the shelf the bright row is always the one holding the selection and the
 * spring follows the selected app itself, so the lit tile glides from column to column within a
 * row. A change of row, by stepping off the grid's edge or turning a page, rests the spring at once
 * so the new row shows its selected tile fully lit from the first frame rather than sliding in from
 * the old row. Search results scroll by single rows, the spring holding the first row shown. */
static void show_row(shell_t *sh, int row, int64_t now)
{
    int count = rows(sh), was = sh->store_row;
    sh->store_row = (uint8_t)clamp(row, 0, count ? count - 1 : 0);
    float target;
    bool snap = now < 0;
    if (sh->typed_len) {
        int top = clamp((int)sh->scroll.target, sh->store_row - UI_STORE_ROWS + 1, sh->store_row);
        target = (float)clamp(top, 0, count > UI_STORE_ROWS ? count - UI_STORE_ROWS : 0);
    } else {
        target = (float)sh->store_row;
        snap = snap || sh->store_row / UI_STORE_TILES != was / UI_STORE_TILES;
    }
    if (snap)
        ui_spring_rest(&sh->scroll, target);
    else if (target != sh->scroll.target)
        ui_spring_to(&sh->scroll, target, now);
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
    sh->store_wanted[0] = 0;
    sh->typed[0] = sh->typed_len = 0;
    ask(sh, LINK_STORE_LOOK);
}

void shell_open_store(shell_t *sh, const char *id)
{
    if (!sh->config->store || !sh->settings.done || sh->over >= 0)
        return;
    shell_go_home(sh);
    if (sh->screen != SHELL_HOME) /* A computer has the card. */
        return;
    open_store(sh);
    snprintf(sh->store_wanted, sizeof sh->store_wanted, "%s", id);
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

/* Opens the app that shell_open_store named, or asks for the page it is on. */
static bool show_wanted(shell_t *sh)
{
    const link_store_t *st = facts(sh);
    int found = local_app(st, sh->store_wanted);
    if (found >= 0) {
        sh->store_wanted[0] = 0;
        sh->store_app = (uint8_t)found;
        sh->store_button = 0;
        view(sh, VIEW_APP);
        return true;
    }
    uint32_t page = st->page;
    if (directory(st)) {
        for (int i = 0; i < st->total; i++)
            if (!strcmp(st->directory[i].id, sh->store_wanted))
                page = st->directory[i].page;
    } else if (next(sh)) {
        page++;
    }
    if (page == st->page) { /* The source does not have it. */
        sh->store_wanted[0] = 0;
        return false;
    }
    sh->store.page = page;
    ask(sh, LINK_STORE_PAGE);
    return true;
}

void store_link(shell_t *sh)
{
    /* The selected app stays selected as the list sorts again. */
    const link_store_t *st = facts(sh);
    bool same = st->apps && st->token == sh->store.token && st->count == sh->store_rows &&
                sh->store_rows;
    int app = same && !sh->typed_len ? row_app(sh, sh->store_row) : -1;
    sh->store = (link_store_request_t){st->token, st->page};
    sort(sh);
    if (!same && sh->typed_len) {
        sh->found_count = 0;
        if (sh->store_rows)
            filter(sh);
    }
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
    if (!sh->store_rows && st->state == LINK_STORE_READY && !st->page) {
        sh->store_wanted[0] = 0;
        sh->typed[0] = sh->typed_len = 0;
    }
    if (!same && st->state == LINK_STORE_READY && !sh->store_rows && st->page) {
        /* A shorter index may have lost the requested page. Start again at the first. */
        ask(sh, LINK_STORE_LOOK);
    } else if (!same && sh->store_rows && sh->typed_len) {
        /* Re-check by ID, never by the result's old row or the page's old token. */
        int found = sh->store_wanted[0] ? local_app(st, sh->store_wanted) : -1;
        sh->store_wanted[0] = 0;
        show_row(sh, found < 0 ? 0 : app_row(sh, found), -1);
        if (found >= 0 && rows(sh) && row_app(sh, sh->store_row) == found) {
            sh->store_app = (uint8_t)found;
            sh->store_button = 0;
            view(sh, VIEW_APP);
        }
    } else if (sh->store_wanted[0] && sh->store_rows && st->state == LINK_STORE_READY &&
               !sh->typed_len && show_wanted(sh)) {
        sh->store_back = false;
    } else if (!same && sh->store_rows) {
        show_row(sh, sh->store_back ? rows(sh) - 1 : 0, -1);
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

static bool search_key_pressed(shell_t *sh, os_key_t key)
{
    if (key.code == OS_KEY_ESC || key.code == OS_KEY_BACKSPACE || key.code == OS_KEY_DELETE) {
        if (!sh->typed_len || (key.code == OS_KEY_ESC && key.kind != OS_PRESS))
            return false;
        int app = rows(sh) ? row_app(sh, sh->store_row) : -1;
        if (key.code == OS_KEY_ESC)
            sh->typed_len = 0;
        else {
            do
                sh->typed_len--;
            while (sh->typed_len && (sh->typed[sh->typed_len] & 0xc0) == 0x80);
        }
        sh->typed[sh->typed_len] = 0;
        if (!sh->typed_len) {
            show_row(sh, app >= 0 ? app_row(sh, app) : 0, -1);
            return true;
        }
    } else if ((!sh->typed_len && key.code == ' ') ||
               !type_into(sh->typed, &sh->typed_len, FIND_NAME_MAX, key))
        return false;
    filter(sh);
    show_row(sh, 0, -1);
    return true;
}

/* The shelf is a grid of UI_STORE_TILES columns. Left and Right walk every app on the page;
 * Down and Up move a whole row, and step to the next or previous page off the grid's edge. */
static void list_key(shell_t *sh, os_key_t key, int64_t now)
{
    if (sh->store_rows && search_key_pressed(sh, key))
        return;
    bool vertical = key.code == OS_KEY_UP || key.code == OS_KEY_DOWN;
    bool horizontal = key.code == OS_KEY_LEFT || key.code == OS_KEY_RIGHT;
    /* Moving the selection follows a held key; only turning a page waits for a fresh press. */
    bool move = key.kind == OS_PRESS || key.kind == OS_REPEAT;
    if (sh->typed_len && vertical && move) {
        /* Search results stay a single scrolling column. */
        int to = clamp(sh->store_row + (key.code == OS_KEY_UP ? -1 : 1), 0, rows(sh) - 1);
        if (to != sh->store_row)
            show_row(sh, to, now);
    } else if (!sh->typed_len && vertical && move && rows(sh)) {
        bool up = key.code == OS_KEY_UP;
        int here = sh->store_row, last = rows(sh) - 1;
        int to = here + (up ? -UI_STORE_TILES : UI_STORE_TILES);
        /* Down from the second-to-last row lands on the shorter last row before any page turn. */
        if (!up && to > last && here / UI_STORE_TILES < last / UI_STORE_TILES)
            to = last;
        if (to >= 0 && to <= last && to / UI_STORE_TILES != here / UI_STORE_TILES)
            show_row(sh, to, now);
        else if (key.kind == OS_PRESS && (up ? previous(sh) : next(sh)))
            turn_page(sh, up);
    } else if (rows(sh) && horizontal && move) {
        bool back = key.code == OS_KEY_LEFT;
        int to = clamp(sh->store_row + (back ? -1 : 1), 0, rows(sh) - 1);
        if (to != sh->store_row)
            show_row(sh, to, now);
    } else if (key.code == OS_KEY_ENTER && key.kind == OS_PRESS && rows(sh)) {
        int app = row_app(sh, sh->store_row);
        if (app == OTHER_PAGE) {
            const link_store_item_t *item = &facts(sh)->directory[sh->found[sh->store_row]];
            memcpy(sh->store_wanted, item->id, sizeof sh->store_wanted);
            sh->store.page = item->page;
            ask(sh, LINK_STORE_PAGE);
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

/* An app that names nobody is one of the project's own. */
static const char *author_of(const shell_t *sh, const link_app_t *a)
{
    return a->author[0] ? a->author : say(sh, TEXT_APP_OFFICIAL);
}

/* The line under the author: the version and its size, the change, or the version there. */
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

/* Original short captions for the small shelf. The detail page always uses the
 * publisher's complete description, including for a new app outside this table. */
typedef struct {
    const char *id;
    text_t caption;
    ui_store_theme_t theme;
} preview_t;

static const preview_t previews[] = {
    {"calculator", TEXT_SHELF_CALCULATOR, UI_STORE_OCEAN},
    {"calendar", TEXT_SHELF_CALENDAR, UI_STORE_SUNSET},
    {"chat", TEXT_SHELF_CHAT, UI_STORE_LAGOON},
    {"clock", TEXT_SHELF_CLOCK, UI_STORE_OCEAN},
    {"docker", TEXT_SHELF_DOCKER, UI_STORE_OCEAN},
    {"files", TEXT_SHELF_FILES, UI_STORE_OCEAN},
    {"fishing", TEXT_SHELF_FISHING, UI_STORE_LAGOON},
    {"flashcards", TEXT_SHELF_FLASHCARDS, UI_STORE_ORBIT},
    {"ftp", TEXT_SHELF_FTP, UI_STORE_LAGOON},
    {"gameboy", TEXT_SHELF_GAMEBOY, UI_STORE_ORBIT},
    {"github", TEXT_SHELF_GITHUB, UI_STORE_ORBIT},
    {"keyboard", TEXT_SHELF_KEYBOARD, UI_STORE_OCEAN},
    {"level", TEXT_SHELF_LEVEL, UI_STORE_LAGOON},
    {"mail", TEXT_SHELF_MAIL, UI_STORE_OCEAN},
    {"map", TEXT_SHELF_MAP, UI_STORE_LAGOON},
    {"metronome", TEXT_SHELF_METRONOME, UI_STORE_SUNSET},
    {"music", TEXT_SHELF_MUSIC, UI_STORE_SUNSET},
    {"nami", TEXT_SHELF_NAMI, UI_STORE_OCEAN},
    {"nes", TEXT_SHELF_NES, UI_STORE_ORBIT},
    {"news", TEXT_SHELF_NEWS, UI_STORE_OCEAN},
    {"notes", TEXT_SHELF_NOTES, UI_STORE_SUNSET},
    {"p8", TEXT_SHELF_P8, UI_STORE_ORBIT},
    {"paint", TEXT_SHELF_PAINT, UI_STORE_SUNSET},
    {"passwords", TEXT_SHELF_PASSWORDS, UI_STORE_ORBIT},
    {"pedometer", TEXT_SHELF_PEDOMETER, UI_STORE_LAGOON},
    {"qr", TEXT_SHELF_QR, UI_STORE_OCEAN},
    {"radio", TEXT_SHELF_RADIO, UI_STORE_SUNSET},
    {"reader", TEXT_SHELF_READER, UI_STORE_SUNSET},
    {"recorder", TEXT_SHELF_RECORDER, UI_STORE_SUNSET},
    {"remote", TEXT_SHELF_REMOTE, UI_STORE_SUNSET},
    {"search", TEXT_SHELF_SEARCH, UI_STORE_OCEAN},
    {"slide2048", TEXT_SHELF_SLIDE2048, UI_STORE_SUNSET},
    {"snake", TEXT_SHELF_SNAKE, UI_STORE_LAGOON},
    {"spectrum", TEXT_SHELF_SPECTRUM, UI_STORE_ORBIT},
    {"ssh", TEXT_SHELF_SSH, UI_STORE_OCEAN},
    {"sushi", TEXT_SHELF_SUSHI, UI_STORE_SUNSET},
    {"synth", TEXT_SHELF_SYNTH, UI_STORE_ORBIT},
    {"terminal", TEXT_SHELF_TERMINAL, UI_STORE_ORBIT},
    {"torch", TEXT_SHELF_TORCH, UI_STORE_SUNSET},
    {"tuner", TEXT_SHELF_TUNER, UI_STORE_SUNSET},
    {"video", TEXT_SHELF_VIDEO, UI_STORE_ORBIT},
    {"vpn", TEXT_SHELF_VPN, UI_STORE_LAGOON},
    {"weather", TEXT_SHELF_WEATHER, UI_STORE_OCEAN},
    {"wikipedia", TEXT_SHELF_WIKIPEDIA, UI_STORE_OCEAN},
};

/* The selected offer always has its full details on this page. Other pages can still
 * be searched from the directory without fetching another set of offers. */
static void draw_shelf(const shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at)
{
    const link_store_t *st = facts(sh);
    int total = rows(sh), selected = row_app(sh, sh->store_row);
    char pages[16] = "", value[32], names[128] = "";
    gfx_icon_t icons[UI_STORE_TILES], peek_icons[UI_STORE_PEEK], icon;
    if (st->total > LINK_APPS_MAX)
        snprintf(pages, sizeof pages, "%u/%u", st->page + 1u,
                 (st->total - 1u) / LINK_APPS_MAX + 1u);
    ui_store_shelf_t shelf = {.status = status(sh, NULL),
                              .title = say(sh, TEXT_STORE),
                              .search = say(sh, TEXT_STORE_SEARCH),
                              .pages = pages,
                              .previous = previous(sh),
                              .next = next(sh)};
    if (selected == UPDATE_PAGE) {
        shelf.id = "@store";
        shelf.theme = UI_STORE_LAGOON;
        shelf.icon = &gfx_icon_store;
        shelf.name = say(sh, TEXT_STORE_UPDATES);
        shelf.action = say(sh, st->total > LINK_APPS_MAX ? TEXT_STORE_UPDATE_PAGE : TEXT_UPDATE_ALL);
        size_t used = 0;
        for (int i = 0; i < sh->store_rows && used < sizeof names; i++) {
            const link_app_t *a = app_at(sh, sh->store_order[i]);
            if (can_update(a))
                used += snprintf(names + used, sizeof names - used, "%s%s", used ? ", " : "", a->name);
        }
        shelf.summary = names;
    } else {
        const link_app_t *a = app_at(sh, selected);
        shelf.id = a->id;
        shelf.icon = icon_of(a, &icon);
        shelf.name = a->name;
        shelf.summary = a->summary;
        for (size_t i = 0; i < sizeof previews / sizeof *previews; i++)
            if (!strcmp(a->id, previews[i].id)) {
                shelf.summary = say(sh, previews[i].caption);
                shelf.theme = previews[i].theme;
                break;
            }
        shelf.action = say(sh, TEXT_STORE_DETAILS);
        if (a->state == LINK_APP_TOO_NEW)
            shelf.summary = say(sh, TEXT_NEEDS_NEWER);
        else if (blocked(a))
            shelf.summary = say(sh, a->card_foreign ? TEXT_STORE_CARD_FOREIGN : TEXT_STORE_CARD_ERROR);
        else if (a->state == LINK_APP_UPDATE)
            shelf.value = say(sh, TEXT_NEW_VERSION);
        else if (a->state == LINK_APP_INSTALLED)
            shelf.value = say(sh, TEXT_APP_INSTALLED);
        else
            shelf.value = text_size_kb(sh->settings.language, value, sizeof value, (int)kb(a->size));
    }
    /* The grid shows five columns. The bright row is always the one holding the selection, taken
     * from the row itself so no frame shows the wrong row. The focus is the spring's place within
     * the row, which glides the lit tile from column to column; it rests at once on a change of row,
     * so it never wanders outside this row and always names the featured app. */
    int grid = sh->store_row / UI_STORE_TILES;
    int first = grid * UI_STORE_TILES;
    shelf.selected = sh->store_row - first;
    float focus = ui_spring_at(&sh->scroll, at) - (float)first;
    shelf.focus = focus < 0 ? 0 : focus > UI_STORE_TILES - 1 ? UI_STORE_TILES - 1 : focus;
    for (int k = 0; k < UI_STORE_TILES && first + k < total; ++k) {
        int i = row_app(sh, first + k);
        shelf.count = k + 1;
        if (i == UPDATE_PAGE) {
            shelf.tiles[k].id = "@store";
            shelf.tiles[k].icon = &gfx_icon_store;
        } else {
            const link_app_t *a = app_at(sh, i);
            shelf.tiles[k].id = a->id;
            shelf.tiles[k].icon = icon_of(a, &icons[k]);
        }
    }
    /* The next row on the same page, dimmed, so Down lands exactly where it peeks. */
    for (int k = 0; k < UI_STORE_PEEK && first + UI_STORE_TILES + k < total; ++k) {
        int i = row_app(sh, first + UI_STORE_TILES + k);
        shelf.peek[shelf.peek_count++] =
            i == UPDATE_PAGE ? &gfx_icon_store : icon_of(app_at(sh, i), &peek_icons[k]);
    }
    /* On a page's last row, when another page follows, the band counts what still waits. The last
     * row shows the end of this page, so every one of its apps has been passed; the "update all"
     * tile is not an app, so the count is against the apps of the page, not its rows. */
    char more[48] = "";
    if (!shelf.peek_count && next(sh)) {
        int shown = (int)(st->page * LINK_APPS_MAX) + st->count;
        shelf.more = text_store_more(sh->settings.language, more, sizeof more, (int)st->total - shown);
    }
    ui_store_shelf(s, scene, &shelf);
}

static void draw_results(const shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at)
{
    enum { SHOWN = UI_STORE_ROWS + 1 };
    const link_store_t *st = facts(sh);
    int total = rows(sh);
    float scroll = ui_spring_at(&sh->scroll, at);
    int first = clamp((int)scroll, 0, 255), count = 0;
    ui_store_row_t shown[SHOWN] = {0};
    gfx_icon_t icons[SHOWN];
    char values[SHOWN][16];
    for (; count < SHOWN && first + count < total; count++) {
        int row = first + count, app = row_app(sh, row);
        ui_store_row_t *r = &shown[count];
        int state;
        if (app == OTHER_PAGE) {
            const link_store_item_t *item = &st->directory[sh->found[row]];
            r->name = item->name;
            r->id = item->id;
            state = item->state;
        } else {
            const link_app_t *a = app_at(sh, app);
            r->name = a->name;
            r->id = a->id;
            r->icon = icon_of(a, &icons[count]);
            state = a->state;
            if (blocked(a)) {
                r->mark = &gfx_icon_card;
                r->value = "microSD";
                continue;
            }
            if (state == LINK_APP_NEW)
                r->value = text_size_kb(sh->settings.language, values[count], sizeof values[count],
                                        (int)kb(a->size));
        }
        if (state == LINK_APP_INSTALLED) {
            r->value = say(sh, TEXT_OPEN);
            r->mark = &gfx_icon_done;
        } else if (state == LINK_APP_UPDATE) {
            r->value = say(sh, TEXT_UPDATE_APP);
            r->mark = &gfx_icon_install;
        } else if (state == LINK_APP_TOO_NEW) {
            r->value = "SumiOS";
            r->mark = &gfx_icon_lock;
        } else
            r->mark = &gfx_icon_install;
    }
    char position[20] = "";
    if (total)
        snprintf(position, sizeof position, "%u/%d", sh->store_row + 1u, total);
    ui_store_list(s, scene, &(ui_store_list_t){
        .status = status(sh, NULL),
        .search = sh->typed, .position = position, .empty = say(sh, TEXT_NO_RESULTS),
        .rows = shown, .count = count, .first = first, .total = total,
        .selected = sh->store_row, .scroll = (ui_frac_t)((scroll - (float)first) * UI_ONE)});
}

static void draw_app(const shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene)
{
    const link_app_t *a = app_at(sh, sh->store_app);
    gfx_icon_t icon;
    char line[64];
    ui_store_app_t v = {.status = status(sh, say(sh, TEXT_STORE)),
                        .id = a->id,
                        .icon = icon_of(a, &icon),
                        .name = a->name,
                        .author = author_of(sh, a),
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
    ui_store_app(s, scene, &v);
}

static void draw_progress(const shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene)
{
    const link_store_t *st = facts(sh);
    const link_app_t *a = app_at(sh, sh->store_app);
    const char *l = sh->settings.language;
    bool writing = st->state == LINK_STORE_WRITING;
    int percent = writing ? 100 : a->size ? (int)((uint64_t)st->done * 100 / a->size) : 0;
    gfx_icon_t icon;
    char line[64], what[64];
    ui_store_progress_t p = {.status = status(sh, say(sh, TEXT_STORE)),
                             .id = a->id,
                             .icon = icon_of(a, &icon),
                             .name = a->name,
                             .author = author_of(sh, a),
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
    ui_store_progress(s, scene, &p);
}

static void draw_done(const shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene)
{
    const link_app_t *a = app_at(sh, sh->store_app);
    gfx_icon_t icon;
    ui_store_app(s, scene, &(ui_store_app_t){.status = status(sh, say(sh, TEXT_STORE)),
                                      .id = a->id,
                                      .icon = icon_of(a, &icon),
                                      .name = a->name,
                                      .author = author_of(sh, a),
                                      .line = say(sh, TEXT_APP_DONE),
                                      .hint = say(sh, TEXT_ESC_TO_STORE),
                                      .buttons = {say(sh, TEXT_OPEN)}});
}

void draw_store(const shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at)
{
    const link_store_t *st = facts(sh);
    ui_store_note_t note = {.status = status(sh, NULL), .title = say(sh, TEXT_STORE)};
    switch (st->state) {
    case LINK_STORE_CLOSED:
    case LINK_STORE_CONNECTING:
        note.line = say(sh, TEXT_STORE_CONNECTING);
        break;
    case LINK_STORE_READING:
    case LINK_STORE_CHECKING:
        note.line = say(sh, TEXT_STORE_CHECKING);
        break;
    case LINK_STORE_OFFLINE:
        note.line = say(sh, TEXT_STORE_NEEDS_WIFI);
        note.icon = &gfx_icon_wifi;
        note.action = say(sh, TEXT_WIFI_SETTINGS);
        break;
    case LINK_STORE_UNREACHABLE:
        note.line = say(sh, TEXT_STORE_UNREACHABLE);
        note.action = say(sh, TEXT_STORE_TRY_AGAIN);
        break;
    default:
        if (sh->store_view == VIEW_APP)
            draw_app(sh, s, scene);
        else if (sh->store_view == VIEW_PROGRESS)
            draw_progress(sh, s, scene);
        else if (sh->store_view == VIEW_REMOVING) {
            note.line = say(sh, TEXT_REMOVING_CARD);
            ui_store_note(s, scene, &note);
        } else if (sh->store_view == VIEW_DONE)
            draw_done(sh, s, scene);
        else if (sh->store_rows && sh->typed_len)
            draw_results(sh, s, scene, at);
        else if (sh->store_rows)
            draw_shelf(sh, s, scene, at);
        else {
            note.line = say(sh, TEXT_STORE_EMPTY);
            ui_store_note(s, scene, &note);
        }
        return;
    }
    ui_store_note(s, scene, &note);
}
