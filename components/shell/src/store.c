/* The store: shelves of apps, one app with what Enter does, an install as it goes, and all updates
 * one after the other. The system keeps the list and does the work. */
#include "internal.h"

#include <stdio.h>

#include "ui/store.h"

/* What shows while the list is there. The results of search take the place of the shelf. */
enum {
    VIEW_SHELF,
    VIEW_APP,
    VIEW_PROGRESS,
    VIEW_REMOVING,
    VIEW_DONE,
    VIEW_RUN,
    VIEW_RESULT,
    VIEW_ROOM
};

/* From SHELF_FIRST on a shelf for each link_category_t. */
enum { SHELF_FEATURED, SHELF_UPDATES, SHELF_NEW, SHELF_FIRST };

enum { ALL = -1 }; /* In place of an app: the tile that updates all. */

enum { PAGE_KB = 64 }; /* What an app takes in flash comes in whole ones. */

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
    int d = find_order(a->name, b->name);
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

static bool can_remove(const link_app_t *a)
{
    return (a->state == LINK_APP_INSTALLED || a->state == LINK_APP_UPDATE) && !blocked(a);
}

static uint32_t kb(uint32_t bytes)
{
    return (bytes + 1023) / 1024;
}

/* --- The shelves --- */

static int category(const link_app_t *a)
{
    return a->category < LINK_CATEGORIES ? a->category : LINK_TOOLS;
}

static bool on_shelf(const link_app_t *a, int shelf)
{
    switch (shelf) {
    case SHELF_FEATURED:
        return a->featured && a->featured <= LINK_FEATURED_MAX;
    case SHELF_UPDATES:
        return can_update(a);
    case SHELF_NEW:
        return a->fresh;
    default:
        return category(a) == shelf - SHELF_FIRST;
    }
}

static int apps_on(const shell_t *sh, int shelf)
{
    int n = 0;
    for (int i = 0; i < sh->store.count; i++)
        n += on_shelf(app_at(sh, i), shelf);
    return n;
}

/* The tile that updates all is the first of two updates or more. */
static bool all_tile(const shell_t *sh, int shelf)
{
    return shelf == SHELF_UPDATES && apps_on(sh, shelf) >= 2;
}

static int places(const shell_t *sh, int shelf)
{
    return apps_on(sh, shelf) + all_tile(sh, shelf);
}

/* The app at a place, or ALL. Featured apps come in their own order, others by name. */
static int app_on(const shell_t *sh, int shelf, int place)
{
    const shell_store_t *t = &sh->store;
    if (all_tile(sh, shelf) && !place--)
        return ALL;
    if (shelf == SHELF_FEATURED)
        for (int f = 1; f <= LINK_FEATURED_MAX; f++)
            for (int i = 0; i < t->count; i++)
                if (app_at(sh, i)->featured == f && !place--)
                    return i;
    if (shelf != SHELF_FEATURED)
        for (int n = 0; n < t->count; n++)
            if (on_shelf(app_at(sh, t->order[n]), shelf) && !place--)
                return t->order[n];
    return ALL;
}

/* The nearest shelf with an app that way, or -1. */
static int shelf_after(const shell_t *sh, int shelf, int by)
{
    for (shelf += by; shelf >= 0 && shelf < SHELL_SHELVES; shelf += by)
        if (apps_on(sh, shelf))
            return shelf;
    return -1;
}

/* How many shelves with an app are before this one. */
static int shelves_before(const shell_t *sh, int shelf)
{
    int n = 0;
    for (int i = 0; i < shelf; i++)
        n += apps_on(sh, i) > 0;
    return n;
}

static const char *title_of(const shell_t *sh, int shelf)
{
    static const text_t titles[SHELL_SHELVES] = {
        [SHELF_FEATURED] = TEXT_STORE_FEATURED,
        [SHELF_UPDATES] = TEXT_STORE_UPDATES,
        [SHELF_NEW] = TEXT_STORE_NEW,
        [SHELF_FIRST + LINK_GAMES] = TEXT_GAMES,
        [SHELF_FIRST + LINK_EMULATORS] = TEXT_EMULATORS,
        [SHELF_FIRST + LINK_SOUND] = TEXT_STORE_SOUND,
        [SHELF_FIRST + LINK_DAILY] = TEXT_STORE_DAILY,
        [SHELF_FIRST + LINK_KNOWLEDGE] = TEXT_STORE_KNOWLEDGE,
        [SHELF_FIRST + LINK_MEDIA] = TEXT_STORE_MEDIA,
        [SHELF_FIRST + LINK_SERVERS] = TEXT_STORE_SERVERS,
        [SHELF_FIRST + LINK_TOOLS] = TEXT_STORE_TOOLS,
    };
    return say(sh, titles[shelf]);
}

/* Shelves with games show covers, as the Games screen does. */
static bool wide(int shelf)
{
    return shelf == SHELF_FEATURED || shelf == SHELF_NEW || shelf == SHELF_FIRST + LINK_GAMES ||
           shelf == SHELF_FIRST + LINK_EMULATORS;
}

static const ui_store_cover_t *cover_of(const shell_t *sh, const link_app_t *a)
{
    return sh->config->store_cover ? sh->config->store_cover(a->id) : NULL;
}

/* --- Movement --- */

static float within(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* The pixels of a shelf left of the screen when `place` is chosen, from `was`. Something of the
 * next app stays in sight, so that it is clear there is more. */
static float along_for(int shelf, int place, int count, float was)
{
    enum { MARGIN = 12, TILE = 28, BEFORE = 24, AFTER = 36 };
    int step = wide(shelf) ? UI_STORE_CARD_STEP : UI_STORE_TILE_STEP;
    int width = wide(shelf) ? UI_GAMES_SMALL_W : TILE;
    int most = 2 * MARGIN + step * (count - 1) + width - GFX_W;
    float left = (float)(step * place);
    if (left < was)
        was = left - (place ? BEFORE : 0);
    if (left + (float)(MARGIN + width + AFTER - GFX_W) > was)
        was = left + (float)(MARGIN + width + AFTER - GFX_W);
    return within(was, 0, (float)(most > 0 ? most : 0));
}

static void sky_at(const shell_t *sh, gfx_backdrop_t *out, int64_t at)
{
    const shell_store_t *t = &sh->store;
    ui_store_blend(out, &sh->store_sky.from, t->to,
                   (ui_frac_t)(within(ui_spring_at(&t->sky, at), 0, 1) * UI_ONE));
}

/* Shows the place chosen on the shelf. `from` says from which side a new shelf comes, 0 when it is
 * the same one. A negative `now` is at once. */
static void settle(shell_t *sh, int from, int64_t now)
{
    enum { BELOW = 20, ABOVE = -8, BESIDE = 12 };
    shell_store_t *t = &sh->store;
    int count = places(sh, t->shelf);
    int place = t->chosen[t->shelf] = (uint8_t)clamp(t->chosen[t->shelf], 0, count ? count - 1 : 0);
    int app = count ? app_on(sh, t->shelf, place) : ALL;
    const gfx_backdrop_t *sky = ui_store_sky(app == ALL ? NULL : app_at(sh, app)->id);
    bool back = !from && now >= 0 && (float)place < t->focus.target;
    redraw(sh);
    if (now < 0 || from) {
        ui_spring_rest(&t->focus, (float)place);
        ui_spring_rest(&t->along, along_for(t->shelf, place, count, 0));
    } else {
        ui_spring_to(&t->focus, (float)place, now);
        ui_spring_to(&t->along, along_for(t->shelf, place, count, t->along.target), now);
    }
    t->rise = !from ? 0 : from > 0 ? BELOW : ABOVE;
    t->slide = back ? -BESIDE : BESIDE;
    if (now < 0) {
        sh->store_sky.from = *sky;
        t->to = sky;
        ui_spring_rest(&t->sky, 1);
        return;
    }
    gfx_backdrop_t shown;
    sky_at(sh, &shown, now);
    sh->store_sky.from = shown;
    t->to = sky;
    ui_spring_rest(&t->sky, 0);
    ui_spring_to(&t->sky, 1, now);
}

static void show_shelf(shell_t *sh, int shelf, int64_t now)
{
    int from = shelf - sh->store.shelf;
    if (!from)
        return;
    sh->store.shelf = (uint8_t)shelf;
    settle(sh, from, now);
}

bool store_settled(const shell_t *sh, int64_t at)
{
    const shell_store_t *t = &sh->store;
    return ui_spring_settled(&t->focus, at) && ui_spring_settled(&t->along, at) &&
           ui_spring_settled(&t->sky, at) && ui_spring_settled(&t->menu_in, at);
}

/* The selected row of a list stays whole on the screen. */
static void show_row(shell_t *sh, int row, int64_t now)
{
    shell_store_t *t = &sh->store;
    int count = sh->found_count;
    t->row = (uint8_t)clamp(row, 0, count ? count - 1 : 0);
    int top = clamp((int)sh->scroll.target, t->row - UI_STORE_ROWS + 1, t->row);
    float target = (float)clamp(top, 0, count > UI_STORE_ROWS ? count - UI_STORE_ROWS : 0);
    if (now < 0)
        ui_spring_rest(&sh->scroll, target);
    else if (target != sh->scroll.target)
        ui_spring_to(&sh->scroll, target, now);
    redraw(sh);
}

/* --- Search --- */

unsigned store_text(const shell_t *sh)
{
    if (sh->store.view != VIEW_SHELF || !sh->store.count || facts(sh)->state < LINK_STORE_READY)
        return SHELL_TEXT_NONE;
    return sh->typed_len ? SHELL_TEXT_SEARCH : SHELL_TEXT_BEGINS;
}

/* First the apps with a word that begins so, then the ones that have it inside, then the rest of
 * the shelves with such a name. */
static void filter(shell_t *sh)
{
    const shell_store_t *t = &sh->store;
    sh->found_count = 0;
    for (int pass = 0; pass <= 2; pass++)
        for (int n = 0; n < t->count; n++) {
            const link_app_t *app = app_at(sh, t->order[n]);
            int a = find_match(app->name, sh->typed), b = find_match(app->id, sh->typed);
            int match = a < 0 || (b >= 0 && b < a) ? b : a;
            if (match < 0 && !find_match(title_of(sh, SHELF_FIRST + category(app)), sh->typed))
                match = 2;
            if (match == pass)
                sh->found[sh->found_count++] = t->order[n];
        }
}

/* --- Going from view to view --- */

static void view(shell_t *sh, int v)
{
    sh->store.view = (uint8_t)v;
    redraw(sh);
}

/* The shelf, or the results of search, as they were left. A shelf may have lost its last app. */
static void back_to_shelf(shell_t *sh)
{
    shell_store_t *t = &sh->store;
    if (t->count && !apps_on(sh, t->shelf))
        t->shelf = (uint8_t)shelf_after(sh, -1, 1);
    settle(sh, 0, -1);
    if (sh->typed_len)
        show_row(sh, t->row, -1);
    view(sh, VIEW_SHELF);
}

static void show_app(shell_t *sh, int app)
{
    sh->store.app = (uint8_t)app;
    sh->store.button = 0;
    view(sh, VIEW_APP);
}

static void close_menu(shell_t *sh)
{
    sh->store.menu = false;
    ui_spring_rest(&sh->store.menu_in, 0);
}

void open_store(shell_t *sh)
{
    go(sh, SHELL_STORE);
    sh->store = (shell_store_t){.to = ui_store_sky(NULL)};
    sh->store_layers = (ui_store_layers_t){0};
    /* The backdrops of home are the Store's from now on. */
    memset(sh->shown_thing, THING_NONE, sizeof sh->shown_thing);
    close_menu(sh);
    settle(sh, 0, -1);
    ui_spring_rest(&sh->scroll, 0);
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

/* Opens the app from the launcher, as if it was chosen there. */
static void open_app(shell_t *sh)
{
    const char *id = app_at(sh, sh->store.app)->id;
    for (int i = 0; i < sh->apps; i++) {
        shell_app_t a = app_of(sh, i);
        if (a.id && !strncmp(a.id, id, sizeof app_at(sh, 0)->id)) {
            leave(sh);
            choose_entry(sh, i);
            return;
        }
    }
}

/* --- Dialogs --- */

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
        d->title = text_remove_title(l, out, 64, app_at(sh, sh->store.app)->name);
    else if (!d->body)
        d->body = text_no_space_body(l, out, 192, (int)st->need_kb, (int)st->most_kb);
}

static void ask_remove(shell_t *sh, int app)
{
    sh->store.app = (uint8_t)app;
    dialog(sh, ASK_REMOVE, 0, app_at(sh, app)->card ? TEXT_REMOVE_CARD_BODY : TEXT_REMOVE_BODY,
           TEXT_CANCEL, TEXT_REMOVE);
}

static void card_problem(shell_t *sh, bool foreign)
{
    dialog(sh, ASK_STORE, foreign ? TEXT_STORE_CARD_FOREIGN : TEXT_STORE_CARD_ERROR,
           foreign ? TEXT_STORE_CARD_FOREIGN_BODY : TEXT_STORE_CARD_ERROR_BODY, TEXT_OK, 0);
}

static void explain(shell_t *sh, int why)
{
    switch (why) {
    case LINK_STORE_CARD_ERROR:
    case LINK_STORE_CARD_FOREIGN:
        card_problem(sh, why == LINK_STORE_CARD_FOREIGN);
        break;
    case LINK_STORE_LIBRARY_FULL:
        dialog(sh, ASK_STORE, TEXT_STORE_LIBRARY_FULL, TEXT_STORE_LIBRARY_FULL_BODY, TEXT_OK, 0);
        break;
    case LINK_STORE_NO_ROOM:
        dialog(sh, ASK_STORE, TEXT_NO_SPACE, 0, TEXT_OK, 0);
        break;
    case LINK_STORE_CUT:
        dialog(sh, ASK_STORE, TEXT_DOWNLOAD_STOPPED, TEXT_DOWNLOAD_STOPPED_BODY, TEXT_OK, 0);
        break;
    case LINK_STORE_NEEDS_SYSTEM:
        dialog(sh, ASK_STORE, TEXT_NEEDS_NEWER, 0, TEXT_OK, 0);
        break;
    case LINK_STORE_DAMAGED:
        dialog(sh, ASK_STORE, TEXT_FILE_MISMATCH, TEXT_FILE_MISMATCH_BODY, TEXT_OK, 0);
        break;
    default: /* Stopped by the owner. */
        break;
    }
}

/* --- All updates, one after the other --- */

static bool queued(const shell_t *sh, int n)
{
    return sh->store.queue[n / 8] >> n % 8 & 1;
}

static bool updated(const shell_t *sh, int n)
{
    return queued(sh, n) && app_at(sh, sh->store.order[n])->state == LINK_APP_INSTALLED;
}

static int count_queued(const shell_t *sh, bool done)
{
    int count = 0;
    for (int n = 0; n < sh->store.count; n++)
        count += done ? updated(sh, n) : queued(sh, n);
    return count;
}

/* The next update from this place on, or what came of all of them. */
static void next_update(shell_t *sh, int n)
{
    shell_store_t *t = &sh->store;
    for (; n < t->count; n++)
        if (queued(sh, n) && can_update(app_at(sh, t->order[n]))) {
            t->turn = (uint8_t)n;
            t->app = t->order[n];
            ask(sh, LINK_STORE_INSTALL);
            view(sh, VIEW_RUN);
            return;
        }
    t->button = 0;
    t->lift = true;
    ui_spring_rest(&sh->scroll, 0);
    view(sh, VIEW_RESULT);
}

static void update_all(shell_t *sh)
{
    shell_store_t *t = &sh->store;
    memset(t->queue, 0, sizeof t->queue);
    for (int n = 0; n < t->count; n++)
        if (can_update(app_at(sh, t->order[n])))
            t->queue[n / 8] |= (uint8_t)(1 << n % 8);
    t->failed = t->freed = false;
    t->cut = 0;
    next_update(sh, 0);
}

/* One that fails does not stop the rest, but two downloads cut in a row say that the network is
 * gone. What lacks room is told first, as the owner can do something about it here. */
static void run_link(shell_t *sh)
{
    shell_store_t *t = &sh->store;
    const link_store_t *st = facts(sh);
    if (st->state == LINK_STORE_DONE) {
        t->cut = 0;
        next_update(sh, t->turn + 1);
    } else if (st->state == LINK_STORE_FAILED && st->why == LINK_STORE_STOPPED) {
        t->chosen[SHELF_UPDATES] = 0;
        back_to_shelf(sh);
    } else if (st->state == LINK_STORE_FAILED) {
        if (!t->failed || (st->why == LINK_STORE_NO_ROOM && t->why != LINK_STORE_NO_ROOM)) {
            t->failed = true;
            t->why = st->why;
            t->lacks = t->app;
            t->lacks_card = st->on_card;
            t->need_kb = st->need_kb;
            t->most_kb = st->most_kb;
        }
        t->cut = st->why == LINK_STORE_CUT ? t->cut + 1 : 0;
        next_update(sh, t->cut == 2 ? t->count : t->turn + 1);
    }
}

/* What an app takes there, and what still has to go. */
static uint32_t takes_kb(uint32_t size_kb, bool card)
{
    return card ? size_kb : (size_kb + PAGE_KB - 1) / PAGE_KB * PAGE_KB;
}

static uint32_t missing_kb(const shell_t *sh)
{
    const shell_store_t *t = &sh->store;
    uint32_t need = takes_kb(t->need_kb, t->lacks_card);
    return t->most_kb >= t->need_kb || t->most_kb >= need ? 0 : need - t->most_kb;
}

/* The apps that can go, the largest first. */
static void open_room(shell_t *sh)
{
    shell_store_t *t = &sh->store;
    sh->found_count = 0;
    for (int n = 0; n < t->count; n++) {
        int i = t->order[n], k = sh->found_count;
        const link_app_t *a = app_at(sh, i);
        if (!can_remove(a) || a->card != t->lacks_card || i == t->lacks)
            continue;
        for (; k > 0 && app_at(sh, sh->found[k - 1])->size < a->size; k--)
            sh->found[k] = sh->found[k - 1];
        sh->found[k] = (uint8_t)i;
        sh->found_count++;
    }
    show_row(sh, t->view == VIEW_ROOM || t->room ? t->row : 0, -1);
    view(sh, VIEW_ROOM);
}

/* Only card removal runs in the background. */
void store_remove_app(shell_t *sh)
{
    shell_store_t *t = &sh->store;
    const link_app_t *a = app_at(sh, t->app);
    if (!can_remove(a))
        return;
    t->removing = true;
    t->room = t->view == VIEW_ROOM;
    ask(sh, LINK_STORE_REMOVE);
    if (a->card)
        view(sh, VIEW_REMOVING);
}

static void removal_link(shell_t *sh)
{
    shell_store_t *t = &sh->store;
    const link_store_t *st = facts(sh);
    if (st->state != LINK_STORE_DONE && st->state != LINK_STORE_FAILED)
        return;
    t->removing = false;
    if (!t->room) {
        back_to_shelf(sh);
    } else if (st->state == LINK_STORE_DONE) {
        for (int n = 0; n < t->count; n++)
            if (t->order[n] == t->app)
                t->queue[n / 8] &= (uint8_t)~(1 << n % 8);
        t->most_kb = st->most_kb;
        t->freed = true;
        if (missing_kb(sh))
            open_room(sh);
        else
            update_all(sh);
    } else {
        view(sh, VIEW_ROOM);
    }
    t->room = false;
    if (st->state == LINK_STORE_FAILED)
        explain(sh, st->why);
}

/* --- News from the system --- */

/* What happened to the install that shows. */
static void install_link(shell_t *sh)
{
    const link_store_t *st = facts(sh);
    if (st->state == LINK_STORE_DONE) {
        view(sh, VIEW_DONE);
    } else if (st->state == LINK_STORE_FAILED) {
        view(sh, VIEW_APP);
        explain(sh, st->why);
    }
}

/* Another list than the one that showed, or none. */
static void new_list(shell_t *sh)
{
    shell_store_t *t = &sh->store;
    const link_store_t *st = facts(sh);
    /* Never confirm a removal against a changed list. */
    if (sh->asking == ASK_REMOVE) {
        sh->dialog_open = false;
        sh->asking = ASK_NONE;
    }
    t->count = 0;
    for (int n = 0; st->state >= LINK_STORE_READY && st->apps && n < st->count && n < LINK_APPS_MAX;
         n++) {
        int k = n;
        for (; k > 0 && compare(sh, t->order[k - 1], n) > 0; k--)
            t->order[k] = t->order[k - 1];
        t->order[k] = (uint8_t)n;
        t->count++;
    }
    t->app = t->row = 0;
    t->removing = t->room = false;
    close_menu(sh);
    if (t->count)
        filter(sh);
    else if (st->state == LINK_STORE_READY)
        sh->typed[0] = sh->typed_len = 0;
    back_to_shelf(sh);
}

/* The app that shell_open_store named, on its own shelf. */
static void show_wanted(shell_t *sh)
{
    shell_store_t *t = &sh->store;
    for (int i = 0; i < t->count; i++) {
        if (strcmp(app_at(sh, i)->id, sh->store_wanted))
            continue;
        t->shelf = (uint8_t)(SHELF_FIRST + category(app_at(sh, i)));
        t->chosen[t->shelf] = 0;
        while (app_on(sh, t->shelf, t->chosen[t->shelf]) != i)
            t->chosen[t->shelf]++;
        settle(sh, 0, -1);
        show_app(sh, i);
        break;
    }
    sh->store_wanted[0] = 0; /* The source may not have it. */
}

void store_link(shell_t *sh)
{
    shell_store_t *t = &sh->store;
    const link_store_t *st = facts(sh);
    bool same = st->state >= LINK_STORE_READY && st->apps && t->count && st->count == t->count &&
                st->token == t->request.token;
    t->request.token = st->token;
    if (!same) {
        new_list(sh);
        if (sh->store_wanted[0] && st->state == LINK_STORE_READY)
            show_wanted(sh);
    } else if (t->removing) {
        removal_link(sh);
    } else if (t->view == VIEW_RUN) {
        run_link(sh);
    } else if (t->view == VIEW_PROGRESS) {
        install_link(sh);
    } else if (t->view == VIEW_SHELF && t->chosen[t->shelf] >= places(sh, t->shelf)) {
        back_to_shelf(sh);
    }
}

/* --- Keys --- */

/* What Enter does on the app shown, by its button. */
static void choose(shell_t *sh)
{
    const link_app_t *a = app_at(sh, sh->store.app);
    bool second = sh->store.button == 1;
    if (a->state == LINK_APP_TOO_NEW) {
        settings(sh, ROW_UPDATE);
    } else if (a->state == LINK_APP_INSTALLED && !second) {
        open_app(sh);
    } else if (blocked(a)) {
        card_problem(sh, a->card_foreign);
    } else if (second && a->state != LINK_APP_NEW) {
        ask_remove(sh, sh->store.app);
    } else {
        ask(sh, LINK_STORE_INSTALL);
        view(sh, VIEW_PROGRESS);
    }
}

static bool search_key_pressed(shell_t *sh, os_key_t key)
{
    if (key.code == OS_KEY_ESC || key.code == OS_KEY_BACKSPACE || key.code == OS_KEY_DELETE) {
        if (!sh->typed_len || (key.code == OS_KEY_ESC && key.kind != OS_PRESS))
            return false;
        if (key.code == OS_KEY_ESC)
            sh->typed_len = 0;
        else {
            do
                sh->typed_len--;
            while (sh->typed_len && (sh->typed[sh->typed_len] & 0xc0) == 0x80);
        }
        sh->typed[sh->typed_len] = 0;
        if (!sh->typed_len) {
            back_to_shelf(sh);
            return true;
        }
    } else if ((!sh->typed_len && key.code == ' ') ||
               !type_into(sh->typed, &sh->typed_len, FIND_NAME_MAX, key))
        return false;
    close_menu(sh);
    filter(sh);
    show_row(sh, 0, -1);
    return true;
}

/* The list of shelves, one step to the left of the first app. The shelf behind it follows. */
static void open_menu(shell_t *sh, int64_t now)
{
    shell_store_t *t = &sh->store;
    int row = shelves_before(sh, t->shelf), all = shelves_before(sh, SHELL_SHELVES);
    t->menu = true;
    t->menu_from = t->shelf;
    ui_spring_rest(&sh->scroll,
                   (float)clamp(row - UI_STORE_MENU_ROWS / 2, 0,
                                all > UI_STORE_MENU_ROWS ? all - UI_STORE_MENU_ROWS : 0));
    ui_spring_to(&t->menu_in, 1, now);
    redraw(sh);
}

static void menu_key(shell_t *sh, os_key_t key, int64_t now)
{
    shell_store_t *t = &sh->store;
    if (key.code == OS_KEY_UP || key.code == OS_KEY_DOWN) {
        int shelf = shelf_after(sh, t->shelf, key.code == OS_KEY_DOWN ? 1 : -1);
        if (shelf < 0)
            return;
        show_shelf(sh, shelf, now);
        int row = shelves_before(sh, shelf);
        ui_spring_to(&sh->scroll,
                     (float)clamp((int)sh->scroll.target, row - UI_STORE_MENU_ROWS + 1, row), now);
        return;
    }
    if (key.kind != OS_PRESS ||
        (key.code != OS_KEY_ENTER && key.code != OS_KEY_RIGHT && key.code != OS_KEY_ESC))
        return;
    if (key.code == OS_KEY_ESC)
        show_shelf(sh, t->menu_from, now);
    t->menu = false;
    ui_spring_to(&t->menu_in, 0, now);
    redraw(sh);
}

static void shelf_key(shell_t *sh, os_key_t key, int64_t now)
{
    shell_store_t *t = &sh->store;
    if (!t->count) {
        if (key.code == OS_KEY_ESC && key.kind == OS_PRESS)
            leave(sh);
        return;
    }
    if (search_key_pressed(sh, key))
        return;
    if (sh->typed_len) {
        if (key.code == OS_KEY_UP || key.code == OS_KEY_DOWN)
            show_row(sh, t->row + (key.code == OS_KEY_UP ? -1 : 1), now);
        else if (key.code == OS_KEY_ENTER && key.kind == OS_PRESS && sh->found_count)
            show_app(sh, sh->found[t->row]);
        return;
    }
    if (t->menu) {
        menu_key(sh, key, now);
        return;
    }
    uint8_t *place = &t->chosen[t->shelf];
    if (key.code == OS_KEY_LEFT && !*place) {
        /* A held key stops at the first app. */
        if (key.kind == OS_PRESS)
            open_menu(sh, now);
    } else if (key.code == OS_KEY_LEFT ||
               (key.code == OS_KEY_RIGHT && *place + 1 < places(sh, t->shelf))) {
        *place = (uint8_t)(*place + (key.code == OS_KEY_RIGHT ? 1 : -1));
        settle(sh, 0, now);
    } else if (key.code == OS_KEY_UP || key.code == OS_KEY_DOWN) {
        int shelf = shelf_after(sh, t->shelf, key.code == OS_KEY_DOWN ? 1 : -1);
        if (shelf >= 0)
            show_shelf(sh, shelf, now);
    } else if (key.code == OS_KEY_ENTER && key.kind == OS_PRESS) {
        int app = app_on(sh, t->shelf, *place);
        if (app == ALL)
            update_all(sh);
        else
            show_app(sh, app);
    } else if (key.code == OS_KEY_ESC && key.kind == OS_PRESS) {
        leave(sh);
    }
}

static void room_key(shell_t *sh, os_key_t key, int64_t now)
{
    if (key.code == OS_KEY_UP || key.code == OS_KEY_DOWN)
        show_row(sh, sh->store.row + (key.code == OS_KEY_UP ? -1 : 1), now);
    else if (key.code == OS_KEY_ENTER && key.kind == OS_PRESS && sh->found_count)
        ask_remove(sh, sh->found[sh->store.row]);
    else if (key.code == OS_KEY_ESC && key.kind == OS_PRESS) {
        ui_spring_rest(&sh->scroll, 1);
        view(sh, VIEW_RESULT);
    }
}

static void after_run_key(shell_t *sh, os_key_t key)
{
    shell_store_t *t = &sh->store;
    if (t->failed && (key.code == OS_KEY_LEFT || key.code == OS_KEY_RIGHT)) {
        t->button = key.code == OS_KEY_RIGHT;
        redraw(sh);
    } else if (key.kind != OS_PRESS || (key.code != OS_KEY_ENTER && key.code != OS_KEY_ESC)) {
        return;
    } else if (key.code == OS_KEY_ENTER && t->failed && !t->button) {
        if (t->why == LINK_STORE_NO_ROOM)
            open_room(sh);
        else
            update_all(sh);
    } else {
        t->chosen[SHELF_UPDATES] = 0;
        back_to_shelf(sh);
    }
}

void store_key(shell_t *sh, os_key_t key, int64_t now)
{
    shell_store_t *t = &sh->store;
    uint8_t state = facts(sh)->state;
    bool press = key.kind == OS_PRESS;
    if (state < LINK_STORE_READY) {
        if (key.code == OS_KEY_ESC && press)
            leave(sh);
        else if (key.code == OS_KEY_ENTER && press && state == LINK_STORE_OFFLINE)
            settings(sh, ROW_WIFI);
        else if (key.code == OS_KEY_ENTER && press && state == LINK_STORE_UNREACHABLE)
            ask(sh, LINK_STORE_LOOK);
        return;
    }
    if (t->removing) /* Its answer comes first. */
        return;
    switch (t->view) {
    case VIEW_SHELF:
        shelf_key(sh, key, now);
        break;
    case VIEW_APP: {
        const link_app_t *a = app_at(sh, t->app);
        if (can_remove(a) && (key.code == OS_KEY_LEFT || key.code == OS_KEY_RIGHT)) {
            t->button = key.code == OS_KEY_RIGHT;
            redraw(sh);
        } else if (key.code == OS_KEY_ENTER && press) {
            choose(sh);
        } else if (key.code == OS_KEY_ESC && press) {
            back_to_shelf(sh);
        }
        break;
    }
    case VIEW_PROGRESS:
    case VIEW_RUN:
        if (key.code == OS_KEY_ESC && press && state == LINK_STORE_DOWNLOADING)
            ask(sh, LINK_STORE_STOP);
        break;
    case VIEW_DONE:
        if (key.code == OS_KEY_ENTER && press)
            open_app(sh);
        else if (key.code == OS_KEY_ESC && press)
            back_to_shelf(sh);
        break;
    case VIEW_RESULT:
        after_run_key(sh, key);
        break;
    case VIEW_ROOM:
        room_key(sh, key, now);
        break;
    }
}

/* --- Drawing --- */

static const gfx_icon_t *icon_of(const link_app_t *a, gfx_icon_t *icon)
{
    icon->data = a->icon;
    return a->icon ? icon : NULL;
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

/* Original short captions for the shelf. The page of an app always uses the publisher's complete
 * description, and so does the shelf for a new app outside this table. */
static const struct {
    const char *id;
    text_t caption;
} captions[] = {
    {"browser", TEXT_SHELF_BROWSER},
    {"calculator", TEXT_SHELF_CALCULATOR},
    {"calendar", TEXT_SHELF_CALENDAR},
    {"chat", TEXT_SHELF_CHAT},
    {"clock", TEXT_SHELF_CLOCK},
    {"docker", TEXT_SHELF_DOCKER},
    {"files", TEXT_SHELF_FILES},
    {"fishing", TEXT_SHELF_FISHING},
    {"flashcards", TEXT_SHELF_FLASHCARDS},
    {"ftp", TEXT_SHELF_FTP},
    {"gameboy", TEXT_SHELF_GAMEBOY},
    {"gba", TEXT_SHELF_GBA},
    {"github", TEXT_SHELF_GITHUB},
    {"keyboard", TEXT_SHELF_KEYBOARD},
    {"level", TEXT_SHELF_LEVEL},
    {"mail", TEXT_SHELF_MAIL},
    {"map", TEXT_SHELF_MAP},
    {"metronome", TEXT_SHELF_METRONOME},
    {"music", TEXT_SHELF_MUSIC},
    {"nami", TEXT_SHELF_NAMI},
    {"nes", TEXT_SHELF_NES},
    {"news", TEXT_SHELF_NEWS},
    {"notes", TEXT_SHELF_NOTES},
    {"p8", TEXT_SHELF_P8},
    {"paint", TEXT_SHELF_PAINT},
    {"passwords", TEXT_SHELF_PASSWORDS},
    {"pce", TEXT_SHELF_PCE},
    {"pedometer", TEXT_SHELF_PEDOMETER},
    {"qr", TEXT_SHELF_QR},
    {"radio", TEXT_SHELF_RADIO},
    {"reader", TEXT_SHELF_READER},
    {"recorder", TEXT_SHELF_RECORDER},
    {"remote", TEXT_SHELF_REMOTE},
    {"slide2048", TEXT_SHELF_SLIDE2048},
    {"sms", TEXT_SHELF_SMS},
    {"snake", TEXT_SHELF_SNAKE},
    {"snes", TEXT_SHELF_SNES},
    {"spectrum", TEXT_SHELF_SPECTRUM},
    {"ssh", TEXT_SHELF_SSH},
    {"sushi", TEXT_SHELF_SUSHI},
    {"synth", TEXT_SHELF_SYNTH},
    {"terminal", TEXT_SHELF_TERMINAL},
    {"toolkit", TEXT_SHELF_TOOLKIT},
    {"torch", TEXT_SHELF_TORCH},
    {"tuner", TEXT_SHELF_TUNER},
    {"video", TEXT_SHELF_VIDEO},
    {"vpn", TEXT_SHELF_VPN},
    {"weather", TEXT_SHELF_WEATHER},
    {"wikipedia", TEXT_SHELF_WIKIPEDIA},
};

static const char *caption_of(const shell_t *sh, const link_app_t *a)
{
    if (a->state == LINK_APP_TOO_NEW)
        return say(sh, TEXT_NEEDS_NEWER);
    if (blocked(a))
        return say(sh, a->card_foreign ? TEXT_STORE_CARD_FOREIGN : TEXT_STORE_CARD_ERROR);
    for (size_t i = 0; i < sizeof captions / sizeof *captions; i++)
        if (!strcmp(a->id, captions[i].id))
            return say(sh, captions[i].caption);
    return a->summary;
}

/* The first apps with an update, three or as many as fit, and how many more there are. */
static const char *names_of(const shell_t *sh, char *out, size_t size)
{
    enum { NAMED = 3 };
    int count = apps_on(sh, SHELF_UPDATES), skip = all_tile(sh, SHELF_UPDATES);
    for (int named = count < NAMED ? count : NAMED; named > 0; named--) {
        char names[NAMED * (sizeof app_at(sh, 0)->name + 1)] = "";
        size_t used = 0;
        for (int k = 0; k < named; k++)
            used += (size_t)snprintf(names + used, sizeof names - used, "%s%s", k ? ", " : "",
                                     app_at(sh, app_on(sh, SHELF_UPDATES, k + skip))->name);
        if (count > named)
            text_store_and_more(sh->settings.language, out, size, names, count - named);
        else
            snprintf(out, size, "%s", names);
        if (ui_store_caption_fits(out))
            break;
    }
    return out;
}

static void draw_menu(const shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene,
                      ui_store_layers_t *layers, int64_t at)
{
    const shell_store_t *t = &sh->store;
    char counts[UI_STORE_MENU_ROWS + 1][8];
    float in = ui_spring_at(&t->menu_in, at), scroll = ui_spring_at(&sh->scroll, at);
    if (in < .01f)
        return;
    int first = clamp((int)scroll, 0, SHELL_SHELVES), shelf = shelf_after(sh, -1, 1);
    ui_store_menu_t m = {.first = first,
                         .selected = shelves_before(sh, t->shelf),
                         .shift = (int)((scroll - (float)first) * UI_STORE_MENU_ROW + .5f),
                         .in = in};
    for (int row = 0; shelf >= 0 && m.count <= UI_STORE_MENU_ROWS;
         row++, shelf = shelf_after(sh, shelf, 1)) {
        if (row < first)
            continue;
        snprintf(counts[m.count], sizeof counts[0], "%d", apps_on(sh, shelf));
        m.rows[m.count].name = title_of(sh, shelf);
        m.rows[m.count].count = counts[m.count];
        m.count++;
    }
    ui_store_menu(s, scene, &m, layers);
}

static int nearest(float v)
{
    return (int)(v < 0 ? v - .5f : v + .5f);
}

static void draw_shelf(shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at)
{
    const shell_store_t *t = &sh->store;
    const char *l = sh->settings.language;
    int shelf = t->shelf, count = places(sh, shelf), place = t->chosen[shelf];
    int all = all_tile(sh, shelf), app = app_on(sh, shelf, place), next = shelf_after(sh, shelf, 1);
    float away = 1 - ui_spring_at(&t->sky, at); /* What is left of the way for what is new. */
    char position[24], value[40], name[40], names[128], next_count[8];
    gfx_icon_t icons[UI_STORE_PLACES], icon;
    ui_store_shelf_t v = {.status = status(sh, NULL),
                          .title = title_of(sh, shelf),
                          .search = say(sh, TEXT_STORE_SEARCH),
                          .wide = wide(shelf),
                          .offset = nearest(ui_spring_at(&t->along, at)),
                          .focus = ui_spring_at(&t->focus, at),
                          .rise = nearest(t->rise * away),
                          .slide = nearest(t->slide * away),
                          .aside = t->menu};
    if (app == ALL) {
        uint32_t size = 0;
        v.updates = count - 1;
        for (int k = 1; k < count; k++) {
            const link_app_t *a = app_at(sh, app_on(sh, shelf, k));
            size += kb(a->size);
            if (k <= 2)
                v.behind[k - 1] = a->id;
        }
        v.name = text_store_update_count(l, name, sizeof name, v.updates);
        v.caption = names_of(sh, names, sizeof names);
        v.action = say(sh, TEXT_UPDATE_ALL);
        v.value = text_size_kb(l, value, sizeof value, (int)size);
    } else {
        const link_app_t *a = app_at(sh, app);
        v.updates = count - all;
        v.id = a->id;
        v.icon = icon_of(a, &icon);
        v.cover = cover_of(sh, a);
        v.name = a->name;
        v.caption = caption_of(sh, a);
        v.action = say(sh, TEXT_STORE_DETAILS);
        if (shelf == SHELF_UPDATES) {
            snprintf(value, sizeof value, "%s → %s", a->have, a->version);
            v.value = value;
        } else if (a->state == LINK_APP_UPDATE) {
            v.value = say(sh, TEXT_NEW_VERSION);
        } else if (a->state == LINK_APP_INSTALLED) {
            v.value = say(sh, TEXT_APP_INSTALLED);
        } else {
            v.value = text_size_kb(l, value, sizeof value, (int)kb(a->size));
        }
        if (shelf != SHELF_FEATURED && !t->menu)
            v.position = text_of_count(l, position, sizeof position, place + 1 - all, count - all);
    }
    /* The first place that shows, in part or whole. */
    int step = v.wide ? UI_STORE_CARD_STEP : UI_STORE_TILE_STEP, before = v.wide ? 69 : 42;
    v.first = v.offset > before ? (v.offset - before + step - 1) / step : 0;
    for (; v.count < UI_STORE_PLACES && v.first + v.count < count; v.count++) {
        int i = app_on(sh, shelf, v.first + v.count);
        if (i == ALL)
            continue;
        const link_app_t *a = app_at(sh, i);
        v.places[v.count] =
            (ui_store_place_t){a->id, icon_of(a, &icons[v.count]), v.wide ? cover_of(sh, a) : NULL};
    }
    if (next >= 0) {
        snprintf(next_count, sizeof next_count, "%d", apps_on(sh, next));
        v.next = title_of(sh, next);
        v.next_count = next_count;
    }
    sky_at(sh, &sh->store_sky.now, at);
    sh->store_layers.sky = &sh->store_sky.now;
    ui_store_shelf(s, scene, &v, &sh->store_layers);
    draw_menu(sh, s, scene, &sh->store_layers, at);
}

/* A row for each app in `found`: what search found, or what can go. */
static void draw_list(const shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, bool room,
                      int64_t at)
{
    enum { SHOWN = UI_STORE_ROWS + 1 };
    const shell_store_t *t = &sh->store;
    const char *l = sh->settings.language;
    int total = sh->found_count;
    float scroll = ui_spring_at(&sh->scroll, at);
    int first = clamp((int)scroll, 0, 255), count = 0;
    ui_store_row_t shown[SHOWN] = {0};
    gfx_icon_t icons[SHOWN];
    char values[SHOWN][16], position[20] = "", title[64];
    for (; count < SHOWN && first + count < total; count++) {
        const link_app_t *a = app_at(sh, sh->found[first + count]);
        ui_store_row_t *r = &shown[count];
        r->name = a->name;
        r->id = a->id;
        r->icon = icon_of(a, &icons[count]);
        if (room) {
            r->value = text_size_kb(l, values[count], sizeof values[count],
                                    (int)takes_kb(kb(a->size), t->lacks_card));
        } else if (blocked(a)) {
            r->mark = &gfx_icon_card;
            r->value = "microSD";
        } else if (a->state == LINK_APP_INSTALLED) {
            r->value = say(sh, TEXT_OPEN);
            r->mark = &gfx_icon_done;
        } else if (a->state == LINK_APP_UPDATE) {
            r->value = say(sh, TEXT_UPDATE_APP);
            r->mark = &gfx_icon_install;
        } else if (a->state == LINK_APP_TOO_NEW) {
            r->value = "SumiOS";
            r->mark = &gfx_icon_lock;
        } else {
            r->value = text_size_kb(l, values[count], sizeof values[count], (int)kb(a->size));
            r->mark = &gfx_icon_install;
        }
    }
    ui_store_list_t list = {.status = status(sh, NULL),
                            .search = sh->typed,
                            .position = position,
                            .empty = say(sh, room ? TEXT_NO_SPACE : TEXT_NO_RESULTS),
                            .rows = shown,
                            .count = count,
                            .first = first,
                            .total = total,
                            .selected = t->row,
                            .scroll = (ui_frac_t)((scroll - (float)first) * UI_ONE)};
    if (room)
        list.title = (t->freed ? text_store_free_more : text_store_free_kb)(l, title, sizeof title,
                                                                            (int)missing_kb(sh));
    else if (total)
        snprintf(position, sizeof position, "%d/%d", t->row + 1, total);
    ui_store_list(s, scene, &list);
}

static void draw_app(const shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene)
{
    const link_app_t *a = app_at(sh, sh->store.app);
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
    v.selected = sh->store.button;
    ui_store_app(s, scene, &v);
}

static void draw_progress(const shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene)
{
    const link_store_t *st = facts(sh);
    const link_app_t *a = app_at(sh, sh->store.app);
    bool writing = st->state == LINK_STORE_WRITING;
    gfx_icon_t icon;
    char line[64], what[64];
    ui_store_progress(s, scene,
                      &(ui_store_progress_t){
                          .status = status(sh, say(sh, TEXT_STORE)),
                          .id = a->id,
                          .icon = icon_of(a, &icon),
                          .name = a->name,
                          .author = author_of(sh, a),
                          .line = line_of(sh, a, line, sizeof line),
                          .what = writing
                                      ? say(sh, TEXT_INSTALLING_APP)
                                      : text_downloading(sh->settings.language, what, sizeof what,
                                                         (int)(st->done / 1024), (int)kb(a->size)),
                          .percent = writing   ? 100
                                     : a->size ? (int)((uint64_t)st->done * 100 / a->size)
                                               : 0,
                          .esc = writing ? NULL : say(sh, TEXT_ESC_STOPS)});
}

static void draw_done(const shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene)
{
    const link_app_t *a = app_at(sh, sh->store.app);
    gfx_icon_t icon;
    ui_store_app(s, scene,
                 &(ui_store_app_t){.status = status(sh, say(sh, TEXT_STORE)),
                                   .id = a->id,
                                   .icon = icon_of(a, &icon),
                                   .name = a->name,
                                   .author = author_of(sh, a),
                                   .line = say(sh, TEXT_APP_DONE),
                                   .hint = say(sh, TEXT_ESC_TO_STORE),
                                   .buttons = {say(sh, TEXT_OPEN)}});
}

/* The tiles of a run around the one it is at. Returns how many. */
static int turns(const shell_t *sh, ui_store_turns_t out[UI_STORE_QUEUE],
                 gfx_icon_t icons[UI_STORE_QUEUE], bool running)
{
    const shell_store_t *t = &sh->store;
    int all = count_queued(sh, false), before = 0, at = 0, count = 0;
    for (int n = 0; n < t->turn; n++)
        at += queued(sh, n);
    int first = clamp(at - UI_STORE_QUEUE / 2, 0, all > UI_STORE_QUEUE ? all - UI_STORE_QUEUE : 0);
    for (int n = 0; n < t->count && count < UI_STORE_QUEUE; n++) {
        if (!queued(sh, n) || before++ < first)
            continue;
        const link_app_t *a = app_at(sh, t->order[n]);
        out[count] = (ui_store_turns_t){a->id, icon_of(a, &icons[count]),
                                        running && n == t->turn ? UI_STORE_RUNS
                                        : updated(sh, n)        ? UI_STORE_UPDATED
                                                                : UI_STORE_WAITS};
        count++;
    }
    return count;
}

static void draw_run(const shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene)
{
    const shell_store_t *t = &sh->store;
    const link_store_t *st = facts(sh);
    const link_app_t *a = app_at(sh, t->app);
    const char *l = sh->settings.language;
    bool writing = st->state == LINK_STORE_WRITING;
    int all = count_queued(sh, false), at = 1;
    uint32_t size = 0, done = 0;
    for (int n = 0; n < t->count; n++) {
        if (!queued(sh, n))
            continue;
        uint32_t bytes = app_at(sh, t->order[n])->size;
        size += bytes;
        if (n < t->turn) {
            done += bytes;
            at++;
        }
    }
    /* The fact is about the app before until this one begins. */
    if (writing)
        done += a->size;
    else if (st->state == LINK_STORE_DOWNLOADING)
        done += st->done;
    char position[24], line[40], what[64];
    gfx_icon_t icons[UI_STORE_QUEUE];
    snprintf(line, sizeof line, "%s → %s", a->have, a->version);
    ui_store_run_t r = {
        .status = status(sh, say(sh, TEXT_STORE_UPDATES)),
        .position = all > 1 ? text_of_count(l, position, sizeof position, at, all) : NULL,
        .name = a->name,
        .line = line,
        .what = writing ? say(sh, TEXT_INSTALLING_APP)
                        : text_downloading(l, what, sizeof what, (int)(done / 1024), (int)kb(size)),
        .esc = writing ? NULL : say(sh, TEXT_ESC_STOPS),
        .percent = size ? (int)((uint64_t)done * 100 / size) : 0};
    r.count = turns(sh, r.queue, icons, true);
    ui_store_run(s, scene, &r);
}

static const char *why_text(const shell_t *sh, char *out, size_t size)
{
    static const text_t texts[] = {
        [LINK_STORE_CUT] = TEXT_DOWNLOAD_STOPPED,
        [LINK_STORE_DAMAGED] = TEXT_FILE_MISMATCH,
        [LINK_STORE_CARD_ERROR] = TEXT_STORE_CARD_ERROR,
        [LINK_STORE_CARD_FOREIGN] = TEXT_STORE_CARD_FOREIGN,
        [LINK_STORE_LIBRARY_FULL] = TEXT_STORE_LIBRARY_FULL,
        [LINK_STORE_NEEDS_SYSTEM] = TEXT_NEEDS_NEWER,
    };
    const shell_store_t *t = &sh->store;
    const char *name = app_at(sh, t->lacks)->name;
    if (t->why == LINK_STORE_NO_ROOM)
        return text_store_lacks(sh->settings.language, out, size, name, (int)missing_kb(sh));
    snprintf(
        out, size, "%s: %s", name,
        say(sh, t->why < sizeof texts / sizeof *texts ? texts[t->why] : TEXT_DOWNLOAD_STOPPED));
    return out;
}

static void draw_result(shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at)
{
    shell_store_t *t = &sh->store;
    const char *l = sh->settings.language;
    if (t->lift) {
        t->lift = false;
        ui_spring_to(&sh->scroll, 1, at);
    }
    char title[64], line[96];
    gfx_icon_t icons[UI_STORE_QUEUE];
    int all = count_queued(sh, false), done = count_queued(sh, true);
    ui_store_result_t r = {.status = status(sh, say(sh, TEXT_STORE_UPDATES)),
                           .lift = ui_spring_at(&sh->scroll, at),
                           .selected = t->button};
    if (t->failed) {
        r.title = text_store_updated_of(l, title, sizeof title, done, all);
        r.line = why_text(sh, line, sizeof line);
        r.buttons[0] =
            say(sh, t->why == LINK_STORE_NO_ROOM ? TEXT_STORE_MAKE_ROOM : TEXT_STORE_TRY_AGAIN);
        r.buttons[1] = say(sh, TEXT_STORE_LATER);
    } else {
        /* A file in the way on the card keeps its app from being updated with the others. */
        int rest = 0;
        for (int i = 0; i < t->count; i++)
            rest += app_at(sh, i)->state == LINK_APP_UPDATE;
        r.title = rest ? text_store_updated_of(l, title, sizeof title, done, done + rest)
                       : say(sh, TEXT_STORE_ALL_NEW);
        r.line =
            rest ? say(sh, TEXT_STORE_CARD_ERROR) : text_store_updated(l, line, sizeof line, done);
        r.buttons[0] = say(sh, TEXT_STORE_FINISH);
    }
    r.count = turns(sh, r.queue, icons, false);
    ui_store_result(s, scene, &r, &sh->store_layers);
}

void draw_store(shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at)
{
    ui_store_note_t note = {.status = status(sh, NULL), .title = say(sh, TEXT_STORE)};
    switch (facts(sh)->state) {
    case LINK_STORE_CLOSED:
    case LINK_STORE_CONNECTING:
        note.line = say(sh, TEXT_STORE_CONNECTING);
        break;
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
        if (!sh->store.count) {
            note.line = say(sh, TEXT_STORE_EMPTY);
            break;
        }
        switch (sh->store.view) {
        case VIEW_SHELF:
            if (sh->typed_len)
                draw_list(sh, s, scene, false, at);
            else
                draw_shelf(sh, s, scene, at);
            return;
        case VIEW_APP:
            draw_app(sh, s, scene);
            return;
        case VIEW_PROGRESS:
            draw_progress(sh, s, scene);
            return;
        case VIEW_DONE:
            draw_done(sh, s, scene);
            return;
        case VIEW_RUN:
            draw_run(sh, s, scene);
            return;
        case VIEW_RESULT:
            draw_result(sh, s, scene, at);
            return;
        case VIEW_ROOM:
            draw_list(sh, s, scene, true, at);
            return;
        }
        note.line = say(sh, TEXT_REMOVING_CARD);
    }
    ui_store_note(s, scene, &note);
}
