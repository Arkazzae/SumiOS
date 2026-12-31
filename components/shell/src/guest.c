/* Which system starts: another firmware is copied from the card, started and taken away from here.
 *
 * The system does all the work and says how far it is (link_guest_t). This screen only draws that,
 * asks, and passes the answers on. While something is read or written nothing leads out of it but
 * Esc, which stops the work. Only presses count but for the arrows of the list. */
#include "ui/track.h"
#include "internal.h"

/* What the questions of its own are about, in sh->guest.view. */
enum { PLAIN, WARNING, FIRST_RESTART };
/* And its dialogs. */
enum { REMOVE = 1, REPLACE, LOSE };

enum { WAIT_MS = 10000 }; /* At the start, without a key. */

static const link_guest_t *facts(const shell_t *sh)
{
    return sh->config->link->guest;
}

static int rows(const link_guest_t *g)
{
    return 1 + g->here + g->count;
}

/* The file at a row of the list, or -1. */
static int file_at(const link_guest_t *g, int row)
{
    return row > g->here ? row - 1 - g->here : -1;
}

static void send(shell_t *sh, link_ask_t what, bool on)
{
    sh->ask_on = on;
    ask(sh, what);
}

void open_guest(shell_t *sh, int why)
{
    sh->edit = EDIT_GUEST;
    memset(&sh->guest, 0, sizeof sh->guest);
    sh->guest.update = why == LINK_GUEST_FOR_UPDATE;
    sh->store.app = (uint8_t)why;
    ask(sh, LINK_GUEST_OPEN);
    redraw(sh);
}

void shell_choose(shell_t *sh, bool back, int64_t now)
{
    go(sh, SHELL_SETTINGS);
    uint8_t before = sh->asked_count;
    open_row(sh, ROW_GUEST);
    sh->asked_count = before; /* It has asked for the plain page. */
    open_guest(sh, back ? LINK_GUEST_CAME_BACK : LINK_GUEST_CHOICE);
    sh->guest.start = true;
    sh->guest.until = back ? 0 : (uint32_t)(now / 1000) + WAIT_MS;
}

/* The same destinations remain available after unlocking or going back
 * from a page. Actual guest starts here use the normal shutdown and restart. */
void shell_boot(shell_t *sh, shell_boot_t page, int64_t now)
{
    sh->depth = 0;
    sh->edit = EDIT_NONE;
    sh->boot = page;
    go(sh, SHELL_SETTINGS);
    if (page == SHELL_BOOT_SETTINGS) {
        open_page(sh, PAGE_MAIN, 0);
    } else if (page == SHELL_BOOT_FILES) {
        shell_choose(sh, false, now);
        sh->guest.until = 0;
    } else {
        sh->edit = EDIT_BOOT;
        memset(&sh->guest, 0, sizeof sh->guest);
        sh->guest.until = (uint32_t)(now / 1000) + WAIT_MS;
    }
}

static void boot_key(shell_t *sh, os_key_t key, int64_t now)
{
    int last = sh->config->link->guest_here ? 3 : 2;
    int row = clamp(sh->guest.row, 0, last);
    sh->guest.until = (uint32_t)(now / 1000) + WAIT_MS;
    if (key.code == OS_KEY_UP || key.code == OS_KEY_LEFT)
        sh->guest.row = (uint8_t)clamp(row - 1, 0, last);
    else if (key.code == OS_KEY_DOWN || key.code == OS_KEY_RIGHT)
        sh->guest.row = (uint8_t)clamp(row + 1, 0, last);
    else if (key.kind == OS_PRESS && (key.code == OS_KEY_ESC || (key.code == OS_KEY_ENTER && !row)))
        shell_go_home(sh);
    else if (key.kind == OS_PRESS && key.code == OS_KEY_ENTER) {
        if (row == last)
            shell_boot(sh, SHELL_BOOT_SETTINGS, now);
        else {
            shell_boot(sh, SHELL_BOOT_FILES, now);
            if (row == last - 2)
                ask(sh, LINK_GUEST_START); /* Ready to start, with a second confirmation. */
        }
    }
    redraw(sh);
}

/* Back to the row it was opened from, or at the start on to the desktop. */
static void leave(shell_t *sh)
{
    bool start = sh->guest.start;
    ask(sh, LINK_GUEST_CLOSE);
    sh->edit = EDIT_NONE;
    sh->scroll.target = 0;
    if (start) {
        sh->depth = 0;
        go(sh, SHELL_HOME);
    } else {
        page_link(sh);
    }
}

void shell_refuse_guest(shell_t *sh, const ui_dialog_t *dialog)
{
    uint8_t before = sh->asked_count;
    if (sh->edit == EDIT_GUEST)
        leave(sh);
    sh->asked_count = before; /* Nothing is open that has to close. */
    shell_refuse(sh, dialog);
}

bool shell_choice_over(shell_t *sh, int64_t now)
{
    if ((sh->edit != EDIT_GUEST && sh->edit != EDIT_BOOT) || !sh->guest.until ||
        (int32_t)((uint32_t)(now / 1000) - sh->guest.until) < 0)
        return false;
    if (sh->edit == EDIT_BOOT)
        shell_go_home(sh);
    else
        leave(sh);
    return true;
}

int64_t guest_due(const shell_t *sh, int64_t at)
{
    if ((sh->edit != EDIT_GUEST && sh->edit != EDIT_BOOT) || !sh->guest.until)
        return INT64_MAX;
    int32_t left = (int32_t)(sh->guest.until - (uint32_t)(at / 1000));
    return left <= 0 ? at : at + ((left - 1) % 1000 + 1) * INT64_C(1000);
}

bool guest_holds(const shell_t *sh)
{
    const link_guest_t *g = sh->edit == EDIT_GUEST ? facts(sh) : NULL;
    if (!g)
        return false;
    switch (g->state) {
    case LINK_GUEST_READING: case LINK_GUEST_MOVING: case LINK_GUEST_RESTARTING: case LINK_GUEST_COPYING:
    case LINK_GUEST_LEAVING: case LINK_GUEST_REMOVING:
        return true;
    default:
        return false;
    }
}

void guest_link(shell_t *sh)
{
    if (sh->edit == EDIT_BOOT) {
        sh->guest.row = (uint8_t)clamp(sh->guest.row, 0, sh->config->link->guest_here ? 3 : 2);
        redraw(sh);
        return;
    }
    const link_guest_t *g = facts(sh);
    if (!g)
        return;
    if (sh->guest.state != g->state) {
        /* A question stands only as long as what it is about. */
        if (sh->dialog_open && sh->asking == ASK_GUEST)
            sh->dialog_open = false, sh->asking = ASK_NONE;
        sh->guest.state = g->state;
        sh->guest.view = PLAIN;
        sh->guest.pick = 0;
        if (g->state != LINK_GUEST_LIST)
            sh->guest.until = 0;
        if (g->state == LINK_GUEST_LOSE) {
            sh->guest.about = LOSE;
            open_dialog(sh, ASK_GUEST, NULL, TEXT_GUEST_LOSE_BODY, TEXT_CANCEL, TEXT_GUEST_COPY, 0);
        }
    }
    sh->guest.row = (uint8_t)clamp(sh->guest.row, 0, rows(g) - 1);
    if (sh->guest.update && !g->here && g->state == LINK_GUEST_LIST) {
        /* The way is free for what it was opened for. */
        leave(sh);
        open_row(sh, ROW_UPDATE);
    }
    redraw(sh);
}

/* Every question that is left before the work that changes flash. */
static void go_on(shell_t *sh, const link_guest_t *g)
{
    if (!g->warned && sh->guest.view == PLAIN) {
        sh->guest.view = WARNING;
        sh->guest.pick = 0;
    } else if (g->aside && sh->guest.view != FIRST_RESTART) {
        sh->guest.view = FIRST_RESTART;
        sh->guest.pick = 0;
    } else if (g->aside) {
        send(sh, LINK_GUEST_MOVE, false);
    } else if (g->here) {
        sh->guest.about = REPLACE;
        open_dialog(sh, ASK_GUEST, NULL, TEXT_GUEST_REPLACE_BODY, TEXT_CANCEL, TEXT_GUEST_COPY, 0);
    } else {
        send(sh, LINK_GUEST_WRITE, false);
    }
    redraw(sh);
}

void guest_answer(shell_t *sh, int choice)
{
    const link_guest_t *g = facts(sh);
    if (!g)
        return;
    if (sh->guest.about == REMOVE && choice == 1)
        ask(sh, LINK_GUEST_REMOVE);
    else if (sh->guest.about != REMOVE && choice == 1)
        send(sh, LINK_GUEST_WRITE, sh->guest.about == LOSE);
    else if (sh->guest.about != REMOVE)
        ask(sh, LINK_GUEST_AGAIN);
}

static void list_key(shell_t *sh, const link_guest_t *g, os_key_t key)
{
    int row = sh->guest.row, file = file_at(g, row);
    bool press = key.kind == OS_PRESS;
    if (key.code == OS_KEY_UP || key.code == OS_KEY_DOWN) {
        row = clamp(row + (key.code == OS_KEY_DOWN ? 1 : -1), 0, rows(g) - 1);
        sh->guest.row = (uint8_t)row;
        sh->guest.top = (uint8_t)clamp(sh->guest.top, row - UI_TRACK_ROWS + 1, row);
    } else if (press && (key.code == OS_KEY_ESC || (key.code == OS_KEY_ENTER && !row))) {
        leave(sh);
    } else if (press && key.code == OS_KEY_ENTER) {
        sh->guest.until = 0;
        sh->store.app = (uint8_t)(file < 0 ? 0 : file);
        ask(sh, file < 0 ? LINK_GUEST_START : LINK_GUEST_READ);
    } else if (press && key.code == OS_KEY_BACKSPACE && row && file < 0) {
        sh->guest.until = 0;
        sh->guest.about = REMOVE;
        open_dialog(sh, ASK_GUEST, NULL, TEXT_GUEST_REMOVE_BODY, TEXT_KEEP, TEXT_REMOVE, 0);
    }
}

void guest_key(shell_t *sh, os_key_t key, int64_t now)
{
    if (sh->edit == EDIT_BOOT) {
        boot_key(sh, key, now);
        return;
    }
    const link_guest_t *g = facts(sh);
    if (sh->guest.until)
        sh->guest.until = (uint32_t)(now / 1000) + WAIT_MS;
    if (!g || sh->asked_count == SHELL_ASKED_MAX)
        return;
    redraw(sh);
    if (g->state == LINK_GUEST_LIST) {
        if (sh->boot == SHELL_BOOT_FILES && key.kind == OS_PRESS && key.code == OS_KEY_ESC) {
            ask(sh, LINK_GUEST_CLOSE);
            shell_boot(sh, SHELL_BOOT_MENU, now);
            return;
        }
        list_key(sh, g, key);
        return;
    }
    if (key.kind != OS_PRESS)
        return;
    bool enter = key.code == OS_KEY_ENTER, esc = key.code == OS_KEY_ESC;
    /* The pages with two choices next to each other. */
    bool two = g->state == LINK_GUEST_BACK || g->state == LINK_GUEST_IN_WAY || sh->guest.view == WARNING;
    if (two && (key.code == OS_KEY_LEFT || key.code == OS_KEY_RIGHT))
        sh->guest.pick = key.code == OS_KEY_RIGHT;
    if (!enter && !esc)
        return;
    switch (g->state) {
    case LINK_GUEST_READING:
    case LINK_GUEST_MOVING:
    case LINK_GUEST_LEAVING:
    case LINK_GUEST_COPYING:
        if (esc)
            ask(sh, LINK_GUEST_STOP);
        break;
    case LINK_GUEST_FOUND:
        if (enter && (sh->guest.view != WARNING || sh->guest.pick))
            go_on(sh, g);
        else
            ask(sh, LINK_GUEST_AGAIN);
        break;
    case LINK_GUEST_READY:
        ask(sh, enter ? LINK_GUEST_START : LINK_GUEST_AGAIN);
        break;
    case LINK_GUEST_BACK:
    case LINK_GUEST_IN_WAY:
        if (enter && sh->guest.pick)
            ask(sh, LINK_GUEST_REMOVE);
        else
            leave(sh);
        break;
    case LINK_GUEST_CUT:
        sh->store.app = LINK_GUEST_SAME;
        ask(sh, enter ? LINK_GUEST_READ : LINK_GUEST_AGAIN);
        break;
    case LINK_GUEST_LOSE:
    case LINK_GUEST_FAILED:
        ask(sh, LINK_GUEST_AGAIN);
        break;
    default: /* It restarts, or is taken away. */
        break;
    }
}

/* --- The pictures --- */

/* Why it failed, by link_guest_why_t: the picture and two lines, as text_t. */
static const struct {
    uint8_t show;
    uint16_t title, line;
} WHY[] = {
    [LINK_GUEST_NOT_FIRMWARE] = {UI_TRACK_BROKEN, TEXT_GUEST_NOT, TEXT_GUEST_NOT_LINE},
    [LINK_GUEST_OTHER_CHIP] = {UI_TRACK_GAUGE, TEXT_GUEST_CHIP, TEXT_GUEST_CHIP_LINE},
    [LINK_GUEST_DAMAGED] = {UI_TRACK_BROKEN, TEXT_GUEST_DAMAGED, TEXT_GUEST_DAMAGED_LINE},
    [LINK_GUEST_ENCRYPTED] = {UI_TRACK_LOCKED, TEXT_GUEST_ENCRYPTED, TEXT_GUEST_ENCRYPTED_LINE},
    [LINK_GUEST_UNSUPPORTED] = {UI_TRACK_GAUGE, TEXT_GUEST_UNSUPPORTED, TEXT_GUEST_UNSUPPORTED_LINE},
    [LINK_GUEST_TOO_LARGE] = {UI_TRACK_LONG, TEXT_GUEST_LARGE, 0},
    [LINK_GUEST_NO_CARD] = {UI_TRACK_FILE, TEXT_DRIVE_NO_CARD, TEXT_DRIVE_INSERT},
    [LINK_GUEST_CARD_ERROR] = {UI_TRACK_BROKEN, TEXT_DRIVE_LOST, TEXT_DRIVE_REINSERT},
    [LINK_GUEST_FLASH] = {UI_TRACK_BROKEN, TEXT_GUEST_FLASH, TEXT_GUEST_FLASH_LINE},
    [LINK_GUEST_SETTLING] = {UI_TRACK_FILE, TEXT_GUEST_SETTLING, TEXT_GUEST_SETTLING_LINE},
    [LINK_GUEST_BUSY] = {UI_TRACK_FILE, TEXT_GUEST_BUSY, TEXT_DRIVE_WAIT},
    [LINK_GUEST_NO_START] = {UI_TRACK_BUSY, TEXT_GUEST_NO_START, TEXT_GUEST_FLASH_LINE},
    [LINK_GUEST_STOPPED] = {UI_TRACK_BUSY, TEXT_GUEST_NO_START, TEXT_GUEST_FLASH_LINE},
};

/* "2.3 MB", in tenths, which is how the page says every size. */
static const char *megabytes(const char *l, char out[16], uint32_t kb)
{
    int tenths = (int)((kb * 10 + 512) / 1024);
    return text_size_mb(l, out, 16, tenths / 10, tenths % 10);
}

static void draw_list(const shell_t *sh, gfx_surface_t *s, const link_guest_t *g, int64_t at)
{
    const char *l = sh->settings.language;
    char values[UI_TRACK_ROWS][16];
    ui_track_row_t shown[UI_TRACK_ROWS];
    int count = rows(g), top = clamp(sh->guest.top, 0, count > UI_TRACK_ROWS ? count - UI_TRACK_ROWS : 0);
    ui_track_list_t v = {.status = status(sh, NULL), .title = say(sh, TEXT_GUEST), .rows = shown,
                         .selected = sh->guest.row - top};
    for (int i = 0; i < UI_TRACK_ROWS && top + i < count; i++, v.count++) {
        int file = file_at(g, top + i);
        if (file >= 0) {
            shown[i] = (ui_track_row_t){g->files[file].name, megabytes(l, values[i], (g->files[file].size + 1023) / 1024)};
        } else if (top + i) {
            shown[i] = (ui_track_row_t){g->name, say(sh, TEXT_GUEST_HERE)};
        } else {
            int32_t left = (int32_t)(sh->guest.until - (uint32_t)(at / 1000));
            shown[i] = (ui_track_row_t){"SumiOS", !sh->guest.until ? say(sh, TEXT_GUEST_RUNS)
                                                  : text_guest_in(l, values[i], sizeof values[i],
                                                                  left > 0 ? (left + 999) / 1000 : 0)};
        }
    }
    if (count > 1) {
        /* The rows need the room. */
    } else if (!g->card) {
        v.hint[0] = say(sh, TEXT_DRIVE_NO_CARD);
        v.hint[1] = say(sh, TEXT_GUEST_INSERT);
    } else {
        v.hint[0] = say(sh, TEXT_GUEST_PUT_1);
        v.hint[1] = say(sh, TEXT_GUEST_PUT_2);
        v.hint[2] = say(sh, TEXT_GUEST_PUT_3);
    }
    ui_track_list(s, &v);
}

/* What the dialog is about goes into its title. */
void guest_dialog(const shell_t *sh, ui_dialog_t *d, char *out, size_t size)
{
    const link_guest_t *g = facts(sh);
    if (!g)
        return;
    const char *l = sh->settings.language;
    d->title = sh->guest.about == REMOVE ? text_remove_title(l, out, size, g->name)
               : sh->guest.about == REPLACE ? text_guest_replace(l, out, size, g->name)
                                            : text_guest_lose(l, out, size, g->lose);
}

void draw_guest(const shell_t *sh, gfx_surface_t *s, int64_t at)
{
    if (sh->edit == EDIT_BOOT) {
        ui_track_row_t rows[4] = {{"SumiOS", NULL}};
        int n = 1;
        if (sh->config->link->guest_here)
            rows[n++].name = say(sh, TEXT_MEMORY_GUEST);
        rows[n++].name = say(sh, TEXT_BOOT_FILES);
        rows[n++].name = say(sh, TEXT_SETTINGS);
        ui_track_list(s, &(ui_track_list_t){.status = status(sh, NULL), .title = say(sh, TEXT_BOOT_MENU),
                                            .rows = rows, .count = n, .selected = sh->guest.row});
        return;
    }
    const link_guest_t *g = facts(sh);
    if (!g)
        return;
    if (g->state == LINK_GUEST_LIST) {
        draw_list(sh, s, g, at);
        return;
    }
    if (sh->guest.view == WARNING) {
        ui_track_warning(s, &(ui_track_warning_t){
                                say(sh, TEXT_GUEST_WARNING), say(sh, TEXT_GUEST_WARNING_BODY),
                                say(sh, TEXT_GUEST_WARNING_NOTE),
                                {say(sh, TEXT_CANCEL), say(sh, TEXT_GUEST_COPY)}, sh->guest.pick});
        return;
    }
    const char *l = sh->settings.language;
    char title[LINK_GUEST_NAME + 32], line[96], a[16], b[16], side[48];
    ui_track_t v = {.main = "SumiOS", .amount = g->percent * UI_ONE / 100, .selected = sh->guest.pick};
    switch (g->state) {
    case LINK_GUEST_READING:
        v.show = UI_TRACK_READ;
        v.title = text_guest_reading(l, title, sizeof title, g->percent);
        v.lines[0] = say(sh, TEXT_GUEST_UNCHANGED);
        v.lines[1] = say(sh, TEXT_ESC_STOPS);
        break;
    case LINK_GUEST_FOUND:
    case LINK_GUEST_LOSE:
        if (sh->guest.view == FIRST_RESTART) {
            v.show = UI_TRACK_ASIDE;
            v.main = say(sh, TEXT_GUEST_FREE);
            v.side = "SumiOS";
            v.title = say(sh, TEXT_GUEST_RESTART);
            v.lines[0] = say(sh, TEXT_GUEST_RESTART_LINE);
            v.choices[0] = say(sh, TEXT_GUEST_RESTART_BUTTON);
            break;
        }
        v.show = UI_TRACK_FILE;
        v.side = text_guest_takes(l, side, sizeof side, megabytes(l, a, g->takes));
        v.title = g->file;
        v.lines[0] = g->give ? text_guest_give(l, line, sizeof line, g->give) : say(sh, TEXT_GUEST_GIVE_NONE);
        v.choices[0] = say(sh, TEXT_GUEST_COPY);
        break;
    case LINK_GUEST_MOVING:
    case LINK_GUEST_RESTARTING:
        v.show = UI_TRACK_ASIDE;
        v.main = say(sh, TEXT_GUEST_FREE);
        v.side = "SumiOS";
        if (g->state == LINK_GUEST_RESTARTING) {
            v.title = say(sh, TEXT_GUEST_RESTARTS);
            v.lines[0] = say(sh, TEXT_GUEST_RESTARTS_LINE);
            break;
        }
        v.title = text_guest_moving(l, title, sizeof title, g->percent);
        v.lines[0] = say(sh, TEXT_GUEST_MOVING_LINE);
        v.lines[1] = say(sh, TEXT_ESC_STOPS);
        break;
    case LINK_GUEST_COPYING:
        v.show = UI_TRACK_COPY;
        v.title = text_guest_copying(l, title, sizeof title, g->percent);
        v.lines[0] = text_guest_of(l, line, sizeof line, megabytes(l, a, g->done), megabytes(l, b, g->size));
        v.lines[1] = say(sh, TEXT_GUEST_STOPS);
        break;
    case LINK_GUEST_READY:
        v.show = UI_TRACK_READY;
        v.side = g->name;
        v.title = say(sh, TEXT_GUEST_READY);
        v.lines[0] = say(sh, TEXT_GUEST_READY_LINE);
        v.choices[0] = say(sh, TEXT_GUEST_START);
        break;
    case LINK_GUEST_LEAVING:
        v.show = UI_TRACK_LEAVE;
        v.side = g->name;
        v.title = text_guest_leaving(l, title, sizeof title, g->name);
        v.lines[0] = say(sh, TEXT_GUEST_LEAVING_1);
        v.lines[1] = say(sh, TEXT_GUEST_LEAVING_2);
        break;
    case LINK_GUEST_REMOVING:
        v.show = UI_TRACK_BUSY;
        v.side = g->name;
        v.title = say(sh, TEXT_GUEST_REMOVING);
        break;
    case LINK_GUEST_CUT:
        v.show = UI_TRACK_CUT;
        v.amount = UI_FRAC(0.3);
        v.title = say(sh, TEXT_GUEST_CUT);
        v.lines[0] = say(sh, TEXT_GUEST_CUT_LINE);
        v.choices[0] = say(sh, TEXT_GUEST_CUT_BUTTON);
        break;
    case LINK_GUEST_BACK:
    case LINK_GUEST_IN_WAY: {
        bool back = g->state == LINK_GUEST_BACK;
        v.show = back ? UI_TRACK_BACK : UI_TRACK_BUSY;
        v.side = g->name;
        v.title = say(sh, back ? TEXT_GUEST_BACK : TEXT_GUEST_IN_WAY);
        v.lines[0] = say(sh, !back ? TEXT_GUEST_IN_WAY_LINE
                             : g->why == LINK_GUEST_STOPPED ? TEXT_GUEST_BACK_STOPPED : TEXT_GUEST_BACK_BROKEN);
        v.choices[0] = say(sh, TEXT_KEEP);
        v.choices[1] = say(sh, TEXT_REMOVE);
        break;
    }
    default:
        v.show = WHY[g->why].show;
        v.title = say(sh, (text_t)WHY[g->why].title);
        v.lines[0] = g->why == LINK_GUEST_TOO_LARGE
                         ? text_guest_large_line(l, line, sizeof line, megabytes(l, a, g->takes), megabytes(l, b, g->most))
                         : say(sh, (text_t)WHY[g->why].line);
        if (g->why == LINK_GUEST_OTHER_CHIP)
            v.lines[1] = say(sh, TEXT_GUEST_CHIP_OURS);
        if (v.show == UI_TRACK_BUSY)
            v.side = g->name;
        break;
    }
    ui_track(s, &v);
}
