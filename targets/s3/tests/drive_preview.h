/* After the reference tour: the card lent and taken back in the whole system,
 * with the real shell, library, Portal, recorder and transfer. Nothing may
 * start meanwhile, whatever screen asks for it. */
#pragma once
#include "../card/apps.h"
#include "../card/blocks.h"
#include "../drive.h"
#include "usb_model.h"

static bool drive_steps(uint32_t *ms, link_drive_state_t until)
{
    for (unsigned i = 0; i < 4000 && s3_drive()->state != until; ++i)
        if (s3_drive_step((*ms)++) && !s3_home_drive())
            return false;
    return s3_drive()->state == until && !s3_home_drive();
}

static bool drive_refused(desktop_t *d)
{
    /* The library's look would be due again, and an app opens from flash. */
    int64_t now = d->now;
    d->now += 120000000;
    if (!recovery_type(d, "qr") || !dispatch(d, S3_KEY_ENTER) || d->view != HOME || *s3_app_id() ||
        !dispatch(d, S3_KEY_ENTER) || *s3_app_id())
        return false;
    for (int k = 0; k < s3_apps_count(); ++k)
        if (s3_app_open(k, d->now) != S3_APPS_NO_CARD)
            return false;
    d->now = now;
    s3_portal_open();
    bool portal = s3_portal()->state == USB_FAILED && !s3_portal_pending();
    s3_portal_close();
    s3_transfer_open(0);
    bool transfer = s3_transfer()->state == LINK_CLOSED;
    s3_voice_open();
    bool voice = s3_voice()->state == VOICE_CARD_ERROR;
    s3_voice_close();
    s3_play_scan();
    return portal && transfer && voice && !s3_play_scanning();
}

/* As the owner does it: found by its name, Enter to lend, G0 to take back and
 * Enter once more. The shell's screen and the drive have to agree each time. */
static bool drive_by_keys(desktop_t *d, uint32_t *ms)
{
    bool polish = s3_preferences()->language[0] == 'p';
    if (!recovery_type(d, polish ? "pendrive" : "usb drive") || !dispatch(d, S3_KEY_ENTER) ||
        s3_drive()->state != LINK_DRIVE_OFF || !recovery_picture(d, "drive-off") ||
        !dispatch(d, S3_KEY_ENTER) || s3_drive()->state != LINK_DRIVE_STARTING)
        return false;
    /* Neither Enter nor G0 does anything until the card is lent. */
    if (!dispatch(d, S3_KEY_ENTER) || !dispatch(d, GO_HOME) ||
        !drive_steps(ms, LINK_DRIVE_WAITING) || !blocks_lent() ||
        !recovery_picture(d, "drive-waiting") || !dispatch(d, S3_KEY_ENTER) ||
        s3_drive()->state != LINK_DRIVE_WAITING)
        return false;
    /* No computer has read it, so G0 takes it at once, and the screen stays. */
    if (!dispatch(d, GO_HOME) || !d->shell || s3_drive()->state != LINK_DRIVE_RETURNING ||
        !drive_steps(ms, LINK_DRIVE_BACK) || blocks_lent() || !recovery_picture(d, "drive-back") ||
        !dispatch(d, S3_KEY_ENTER) || s3_drive()->state != LINK_DRIVE_OFF)
        return false;
    /* Enter led back to the row, and from there it can be lent again. */
    if (!recovery_picture(d, "drive-row") || !dispatch(d, S3_KEY_ENTER) ||
        !dispatch(d, S3_KEY_ENTER) || !drive_steps(ms, LINK_DRIVE_WAITING) ||
        !dispatch(d, S3_KEY_ESC) || !drive_steps(ms, LINK_DRIVE_BACK) ||
        !dispatch(d, GO_HOME) || !d->shell)
        return false;
    return s3_drive()->state == LINK_DRIVE_OFF && !blocks_lent() && usb_model_restored();
}

static bool drive_preview(desktop_t *d)
{
    uint8_t record[S3_HOME_BYTES];
    unsigned selection = d->selection;
    size_t had = s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, record, sizeof record);
    if (!s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, (uint8_t[]){1, 1, 1, 0, 0, 0}, S3_HOME_BYTES))
        return false;
    files_fixture(true);
    usb_model_init();
    s3_home_start(d, false);
    uint32_t ms = 1;
    if (!d->shell || !recovery_type(d, "q") || !dispatch(d, GO_HOME))
        return false;
    s3_drive_give();
    /* The card is lent and the port still free: the Portal keeps off it. */
    while (!blocks_lent() && ms < 100)
        s3_drive_step(ms++);
    s3_portal_open();
    bool kept = blocks_lent() && s3_portal()->state == USB_FAILED && !s3_portal_pending() &&
                usb_model_restored();
    s3_portal_close();
    if (!kept)
        return false;
    if (!drive_steps(&ms, LINK_DRIVE_WAITING) || !blocks_lent())
        return false;
    unsigned moved = model.transfers;
    if (!drive_refused(d) || model.transfers != moved || !model.started || model.fault ||
        !usb_model_connected() || !blocks_lent())
        return false;
    s3_drive_take();
    if (!drive_steps(&ms, LINK_DRIVE_BACK) || blocks_lent() || !usb_model_restored() ||
        model.started)
        return false;
    s3_drive_close();
    /* The list of apps is read again at once, and an app opens. */
    moved = model.transfers;
    if (!s3_home_drive() || !d->shell || !recovery_type(d, "qr") ||
        model.transfers == moved || !dispatch(d, S3_KEY_ENTER) || strcmp(s3_app_id(), "qr") ||
        !dispatch(d, GO_HOME) || model.fault || !drive_by_keys(d, &ms))
        return false;
    s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, had ? record : NULL, had);
    s3_home_start(d, false);
    d->selection = selection;
    return !d->shell;
}
