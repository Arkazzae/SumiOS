/* The card as a USB drive: the owner lends it to a computer from here and takes it back.
 *
 * While the computer has the card nothing leads out of this screen, so that it cannot be forgotten
 * there. Only presses count, a held key does nothing. */
#include "ui/drive.h"
#include "internal.h"

enum { GIVE = 1, TAKE }; /* Asked for. */

/* What the screen says. From EJECTED on in the order of link_drive_why_t. */
enum {
    OFF,
    MUSIC,
    STARTING,
    WAITING,
    ON,
    WRITING,
    WRITTEN,
    QUIET,
    RETURNING,
    EJECTED,
    TORN,
    LOST,
    NO_CARD,
    BUSY,
    NO_USB,
};

_Static_assert(NO_USB - EJECTED == LINK_DRIVE_NO_USB && !LINK_DRIVE_EJECTED,
               "the reasons are in the order of link.h");

/* The title and up to two lines, as text_t. */
static const uint16_t SAYS[][3] = {
    [OFF] = {TEXT_DRIVE_OFF, TEXT_DRIVE_SEES, TEXT_DRIVE_SEES_TOO},
    [MUSIC] = {TEXT_DRIVE_MUSIC, TEXT_DRIVE_MUSIC_STOPS},
    [STARTING] = {TEXT_DRIVE_STARTING},
    [WAITING] = {TEXT_DRIVE_WAITING, TEXT_DRIVE_CONNECT},
    [ON] = {TEXT_DRIVE_ON, TEXT_DRIVE_EJECT},
    [WRITING] = {0, TEXT_DRIVE_EJECT}, /* With the MB. */
    [WRITTEN] = {0, TEXT_DRIVE_EJECT},
    [QUIET] = {TEXT_DRIVE_QUIET, TEXT_DRIVE_TAKE},
    [RETURNING] = {TEXT_DRIVE_RETURNING},
    [EJECTED] = {TEXT_DRIVE_EJECTED, TEXT_DRIVE_UNPLUG},
    [TORN] = {TEXT_DRIVE_TORN, TEXT_DRIVE_CHECK},
    [LOST] = {TEXT_DRIVE_LOST, TEXT_DRIVE_REINSERT},
    [NO_CARD] = {TEXT_DRIVE_NO_CARD, TEXT_DRIVE_INSERT},
    [BUSY] = {TEXT_DRIVE_BUSY, TEXT_DRIVE_WAIT},
    [NO_USB] = {TEXT_DRIVE_NO_USB, TEXT_DRIVE_RETRY},
};

static const link_drive_t *facts(const shell_t *sh)
{
    return &sh->config->link->drive;
}

/* Given away, and the owner can take it back. */
static bool lent(const link_drive_t *d)
{
    return d->state == LINK_DRIVE_WAITING || d->state == LINK_DRIVE_ON ||
           d->state == LINK_DRIVE_QUIET;
}

/* What the screen says now, with the whole MB above the low byte where it says them. */
static uint32_t says(const shell_t *sh)
{
    const link_drive_t *d = facts(sh);
    uint32_t mb = d->written >> 10;
    switch (d->state) {
    case LINK_DRIVE_OFF:
        return sh->drive.stop ? MUSIC : OFF;
    case LINK_DRIVE_STARTING:
        return STARTING;
    case LINK_DRIVE_WAITING:
        return WAITING;
    case LINK_DRIVE_ON:
        return !mb ? ON : (d->writing ? WRITING : WRITTEN) | mb << 8;
    case LINK_DRIVE_QUIET:
        return QUIET;
    case LINK_DRIVE_RETURNING:
        return RETURNING;
    default:
        return EJECTED + (uint32_t)clamp(d->why, LINK_DRIVE_EJECTED, LINK_DRIVE_NO_USB);
    }
}

/* The side of the card: 0 here, 1 at the computer. It stays where it is while it returns. */
static float side(const shell_t *sh)
{
    uint8_t state = facts(sh)->state;
    if (state == LINK_DRIVE_RETURNING)
        return sh->scroll.target;
    return state == LINK_DRIVE_ON || state == LINK_DRIVE_QUIET;
}

void open_drive(shell_t *sh)
{
    sh->edit = EDIT_DRIVE;
    sh->drive.asked = 0;
    sh->drive.stop = false;
    sh->drive.says = says(sh);
    sh->scroll.target = 0;
    ui_spring_rest(&sh->scroll, side(sh));
    redraw(sh);
}

/* Back to the row it was opened from. */
static void leave(shell_t *sh)
{
    sh->edit = EDIT_NONE;
    sh->scroll.target = 0;
    page_link(sh);
}

bool drive_holds(const shell_t *sh)
{
    uint8_t state = facts(sh)->state;
    return sh->edit == EDIT_DRIVE &&
           (sh->drive.asked || (state != LINK_DRIVE_OFF && state < LINK_DRIVE_BACK));
}

/* Once, until the state shows it. */
static void want(shell_t *sh, int what)
{
    if (sh->drive.asked || sh->asked_count == SHELL_ASKED_MAX)
        return;
    sh->ask_on = what == GIVE;
    ask(sh, LINK_DRIVE);
    sh->drive.asked = (uint8_t)what;
}

void drive_take(shell_t *sh)
{
    if (lent(facts(sh)))
        want(sh, TAKE);
}

void drive_link(shell_t *sh)
{
    const link_drive_t *d = facts(sh);
    if (sh->drive.asked == GIVE ? d->state != LINK_DRIVE_OFF : !lent(d))
        sh->drive.asked = 0;
    if (d->state != LINK_DRIVE_OFF || !d->music)
        sh->drive.stop = false;
    if (sh->dialog_open && sh->asking == ASK_DRIVE && !(lent(d) && d->used)) {
        sh->dialog_open = false;
        sh->asking = ASK_NONE;
        redraw(sh);
    }
    uint32_t now = says(sh);
    if (now != sh->drive.says) {
        sh->drive.says = now;
        redraw(sh);
    }
}

void drive_key(shell_t *sh, os_key_t key)
{
    const link_drive_t *d = facts(sh);
    bool enter = key.code == OS_KEY_ENTER, esc = key.code == OS_KEY_ESC;
    if (key.kind != OS_PRESS || !(enter || esc) || sh->drive.asked)
        return;
    switch (d->state) {
    case LINK_DRIVE_OFF:
        if (esc) {
            leave(sh);
        } else if (d->music && !sh->drive.stop) {
            sh->drive.stop = true;
            drive_link(sh);
        } else {
            want(sh, GIVE);
        }
        break;
    case LINK_DRIVE_WAITING:
    case LINK_DRIVE_ON:
    case LINK_DRIVE_QUIET:
        if (enter && d->state != LINK_DRIVE_QUIET)
            break;
        if (d->used)
            open_dialog(sh, ASK_DRIVE, say(sh, TEXT_DRIVE_ASK), TEXT_DRIVE_ASK_BODY,
                        TEXT_DRIVE_ASK_LEAVE, TEXT_DRIVE_ASK_TAKE, 0);
        else
            drive_take(sh);
        break;
    case LINK_DRIVE_BACK:
    case LINK_DRIVE_FAILED:
        if (sh->asked_count == SHELL_ASKED_MAX)
            break;
        ask(sh, LINK_DRIVE_CLOSE);
        leave(sh);
        break;
    }
}

void draw_drive(shell_t *sh, gfx_surface_t *s, int64_t at)
{
    /* The facts change without a time, so the card starts to move with the first frame. */
    float to = side(sh);
    if (to != sh->scroll.target)
        ui_spring_to(&sh->scroll, to, at);

    const char *l = sh->settings.language;
    uint32_t what = says(sh);
    const uint16_t *text = SAYS[what & 255];
    char title[40];
    ui_drive_t v = {
        .names = {"Cardputer", say(sh, TEXT_DRIVE_COMPUTER)},
        .side = UI_FRAC(ui_spring_at(&sh->scroll, at)),
        .title = say(sh, (text_t)text[0]),
    };
    if ((what & 255) == WRITING)
        v.title = text_drive_writing(l, title, sizeof title, (int)(what >> 8));
    else if ((what & 255) == WRITTEN)
        v.title = text_drive_written(l, title, sizeof title, (int)(what >> 8));
    for (int i = 0; i < 2 && text[i + 1]; i++)
        v.lines[i] = say(sh, (text_t)text[i + 1]);
    ui_drive(s, &v);
}
