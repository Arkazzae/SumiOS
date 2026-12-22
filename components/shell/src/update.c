/* The page of a system update: the version now or the one found, what it brings or what happened,
 * and the one thing Enter does. */
#include "ui/update.h"
#include "internal.h"

/* Why an update failed, by link_update_why_t. */
static const uint16_t WHY[] = {
    [LINK_UPDATE_STOPPED] = TEXT_UPDATE_STOPPED,
    [LINK_UPDATE_NO_KEYS] = TEXT_UPDATE_NO_KEYS,
    [LINK_UPDATE_UNTRUSTED] = TEXT_UPDATE_UNTRUSTED,
    [LINK_UPDATE_DAMAGED] = TEXT_UPDATE_DAMAGED,
    [LINK_UPDATE_OTHER_BOARD] = TEXT_UPDATE_OTHER_BOARD,
    [LINK_UPDATE_TOO_LARGE] = TEXT_UPDATE_TOO_LARGE,
    [LINK_UPDATE_FLASH] = TEXT_UPDATE_FLASH,
    [LINK_UPDATE_BATTERY] = TEXT_UPDATE_BATTERY,
    [LINK_UPDATE_OFFLINE] = TEXT_UPDATE_OFFLINE,
    [LINK_UPDATE_DOWNLOAD] = TEXT_UPDATE_DOWNLOAD,
    [LINK_UPDATE_NOT_NOW] = TEXT_UPDATE_NOT_NOW,
    [LINK_UPDATE_STALE] = TEXT_UPDATE_STALE,
    [LINK_UPDATE_NO_FILE] = TEXT_UPDATE_NO_FILE,
    [LINK_UPDATE_NO_CARD] = TEXT_UPDATE_NO_CARD,
    [LINK_UPDATE_CARD_FORMAT] = TEXT_UPDATE_CARD_FORMAT,
    [LINK_UPDATE_INVALID] = TEXT_UPDATE_INVALID,
};

/* "SumiOS 1.3", or only the version where that is too wide for a title in `room` px. */
static const char *version_title(const shell_t *sh, char *out, size_t size, const char *version,
                                 bool installing, int room)
{
    const char *l = sh->settings.language;
    if (installing)
        text_installing(l, out, size, version);
    else
        text_system_version(l, out, size, version);
    return gfx_text_width(UI_FONT_TITLE, out, strlen(out), 0) <= room ? out : version;
}

static const link_update_t *facts(const shell_t *sh)
{
    return &sh->config->link->update;
}

void update_key(shell_t *sh, os_key_t key)
{
    const link_update_t *u = facts(sh);
    if (key.kind != OS_PRESS)
        return;
    if (key.code == OS_KEY_ESC) {
        if (u->state == LINK_UPDATE_INSTALLING)
            ask(sh, LINK_UPDATE_STOP);
        else if (u->state != LINK_UPDATE_RESTARTING)
            page_back(sh);
    } else if (key.code == OS_KEY_ENTER) {
        if (u->state == LINK_UPDATE_FOUND)
            ask(sh, LINK_UPDATE_INSTALL);
        else if (u->state == LINK_UPDATE_IDLE || u->state == LINK_UPDATE_NEWEST ||
                 u->state == LINK_UPDATE_FAILED)
            ask(sh, LINK_UPDATE_LOOK);
    }
}

void draw_update(const shell_t *sh, gfx_surface_t *s)
{
    const link_update_t *u = facts(sh);
    char title[LINK_VERSION_MAX + 32];
    if (u->state == LINK_UPDATE_INSTALLING || u->state == LINK_UPDATE_RESTARTING) {
        bool done = u->state == LINK_UPDATE_RESTARTING;
        ui_progress(s, &(ui_progress_t){
                           version_title(sh, title, sizeof title, u->version, true, 216),
                           done ? 100 : u->percent,
                           {say(sh, done ? TEXT_RESTARTING : TEXT_ESC_STOPS_INSTALL),
                            done ? NULL : say(sh, TEXT_OLD_VERSION_STAYS)},
                       });
        return;
    }
    ui_update_t v = {.status = status(sh, NULL), .icon = &gfx_icon_install};
    if (u->state == LINK_UPDATE_FOUND) {
        v.title = version_title(sh, title, sizeof title, u->version, false, 180);
        for (int i = 0; i < 2 && i < u->notes; i++)
            v.lines[i] = u->note[i];
        v.alert = u->failed;
        v.note = u->failed ? say(sh, TEXT_DID_NOT_START_BEFORE)
                 : u->card ? say(sh, TEXT_FROM_CARD)
                           : NULL;
        v.button = say(sh, u->failed ? TEXT_INSTALL_AGAIN : TEXT_INSTALL_NOW);
    } else {
        v.title = version_title(sh, title, sizeof title, sh->config->version, false, 180);
        v.lines[0] = u->state == LINK_UPDATE_LOOKING  ? say(sh, TEXT_LOOKING_FOR_UPDATES)
                     : u->state == LINK_UPDATE_NEWEST ? say(sh, TEXT_NEWEST)
                     : u->state == LINK_UPDATE_FAILED ? say(sh, (text_t)WHY[u->why])
                     : sh->config->link->card_update  ? say(sh, TEXT_UPDATE_PUT)
                                                      : NULL;
        v.icon = &gfx_icon_search;
        if (u->state != LINK_UPDATE_LOOKING)
            v.button = say(sh, TEXT_LOOK_FOR_UPDATES);
    }
    ui_update(s, &v);
}
