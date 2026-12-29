#include "desktop.h"
#include "uart.h"
#include "loader/trial.h"
#ifdef S3_BOOT_APPS
#include "app.h"
#include "card/apps.h"
#include "keys.h"
#include "notify.h"
#include "catalog/xip.h"
#endif

extern volatile unsigned stack_guard[];

static bool stack_ok(void)
{
    for (unsigned i = 0; i < 16; ++i) {
        if (stack_guard[i] != 0xace0face) {
            emit("!stack\n");
            return false;
        }
    }
    return true;
}

/* The CRC of the prepared picture, composed in strips as the panel gets it,
 * so that no frame is needed. */
static bool frame_crc(const desktop_t *d)
{
    static _Alignas(16) uint16_t strip[16 * GFX_ROWS];
    uint32_t crc = s3_picture_crc(d, strip);
    if (!stack_ok())
        return false;
    char line[] = "@frame 00000000\n";
    for (unsigned i = 0; i < 8; ++i)
        line[7 + i] = "0123456789abcdef"[(crc >> (28 - i * 4)) & 15];
    emit(line);
    return true;
}

#ifdef S3_BOOT_APPS
static bool launch(desktop_t *d, const char *id)
{
    int k = s3_apps_find(id);
    if (k < 0)
        return false;
    s3_select(d, APPS + (unsigned)k);
    return dispatch(d, S3_KEY_ENTER) && d->view == APPS;
}

/* The build's table knows both apps by their ids. With S3_KNOWN=0 it is empty. */
static bool refused(const desktop_t *d)
{
    return d->view == HOME && (d->refused == S3_APPS_UNLISTED || d->refused == S3_APPS_OFF);
}
#endif

void probe(void)
{
    s3_confirm_boot();
    emit("@desktop\n");
    for (unsigned i = 0; i < 16; ++i)
        stack_guard[i] = 0xace0face;
    /* Use the same System screen fixture as the native reference renderer. */
    desktop_t d = {.battery = -1, .selection = START, .keyboard = true, .panel = true};
#ifdef S3_BOOT_APPS
    s3_library_start(emit);
    s3_notify_start();
    if (!launch(&d, "qr")) {
        if (!refused(&d)) {
            emit("!unexpected-launch\n");
            return;
        }
        /* Damaged bytes are taken away. A whole package that nothing here
         * knows stays, but never opens. */
        bool gone = s3_apps_find("qr") < 0;
        emit(gone ? "@qr-refused\n" : "@qr-kept\n");
        if (!gone)
            s3_select(&d, START);
        render(&d, 0);
        if (!frame_crc(&d))
            return;
        /* A rejected package must leave the other package usable. */
        for (unsigned step = 12; step <= 14; ++step) {
            if (!exercise(&d, step)) {
                emit("!other-app\n");
                return;
            }
            render(&d, 0);
            if (!frame_crc(&d))
                return;
        }
        emit("@desktop-ok\n");
        return;
    }
    if (!dispatch(&d, GO_HOME)) {
        emit("!close\n");
        return;
    }
    s3_select(&d, START);
    emit("@qr-mapped\n");
#endif
    for (unsigned step = 0; step < FRAME_COUNT; ++step) {
#ifdef S3_BOOT_APPS
        bool open = exercise(&d, step);
        if (step == 13 && !open && refused(&d)) {
            emit(s3_apps_find("level") < 0 ? "@level-refused\n" : "@level-kept\n");
            emit("@desktop-ok\n");
            return;
        }
        if (!open) {
#else
        if (!exercise(&d, step)) {
#endif
            emit("!navigation\n");
            return;
        }
        render(&d, 0);
        if (!frame_crc(&d))
            return;
    }
#ifdef S3_BOOT_APPS
    for (unsigned i = 0; i < 100; ++i) {
        if (!launch(&d, "qr") || !s3_app_typing() || !dispatch(&d, 'A')) {
            emit("!reopen\n");
            return;
        }
        render(&d, 0);
        if (!dispatch(&d, GO_HOME) || d.view != HOME || s3_app_typing()) {
            emit("!close\n");
            return;
        }
        s3_qr_reset();
        if (!exercise(&d, 12) || !exercise(&d, 13) || !s3_app_open(0, d.now)) {
            emit("!switch\n");
            return;
        }
        d.motion = MOTION_READING;
        render(&d, 0);
        if (d.next_draw != d.now + 33000 || !exercise(&d, 17)) {
            emit("!level\n");
            return;
        }
        d.now = d.next_draw;
        if (!stack_ok())
            return;
    }
    emit("@qr-reopened 100\n@level-reopened 100\n");
#endif
    emit("@desktop-ok\n");
}
