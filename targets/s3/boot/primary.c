#include "desktop.h"
#include "uart.h"
#include "loader/trial.h"
#ifdef S3_BOOT_APPS
#include "app.h"
#include "keys.h"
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

static void frame_crc(void)
{
    const unsigned char *p = (const unsigned char *)pixels;
    unsigned crc = ~0u;
    for (unsigned i = 0; i < VISIBLE_BYTES; i++) {
        crc ^= p[i];
        for (unsigned j = 0; j < 8; j++)
            crc = (crc >> 1) ^ (crc & 1 ? 0xedb88320u : 0);
    }
    char line[] = "@frame 00000000\n";
    for (unsigned i = 0; i < 8; ++i)
        line[7 + i] = "0123456789abcdef"[(~crc >> (28 - i * 4)) & 15];
    emit(line);
}

void probe(void)
{
    s3_confirm_boot();
    emit("@desktop\n");
    for (unsigned i = 0; i < 16; ++i)
        stack_guard[i] = 0xace0face;
    /* Use the same System screen fixture as the native reference renderer. */
    desktop_t d = {.battery = -1, .selection = QR, .keyboard = true, .panel = true};
#ifdef S3_BOOT_APPS
    /* Reuse the framebuffer as temporary storage before drawing the first frame. */
    s3_catalog_init(pixels, emit);
    if (!s3_map_app(S3_APP_QR)) {
        if (dispatch(&d, S3_KEY_ENTER) || d.view != HOME) {
            emit("!unexpected-launch\n");
            return;
        }
        emit("@qr-refused\n");
        render(&d, 0);
        if (!stack_ok())
            return;
        frame_crc();
        /* A rejected package must leave the other package usable. */
        for (unsigned step = 12; step <= 14; ++step) {
            if (!exercise(&d, step)) {
                emit("!other-app\n");
                return;
            }
            render(&d, 0);
            frame_crc();
        }
        emit("@desktop-ok\n");
        return;
    }
    emit("@qr-mapped\n");
#endif
    for (unsigned step = 0; step < FRAME_COUNT; ++step) {
#ifdef S3_BOOT_APPS
        if (step == 13 && !s3_map_app(S3_APP_LEVEL)) {
            if (dispatch(&d, S3_KEY_ENTER) || d.view != HOME) {
                emit("!unexpected-launch\n");
                return;
            }
            emit("@level-refused\n@desktop-ok\n");
            return;
        }
#endif
        if (!exercise(&d, step)) {
            emit("!navigation\n");
            return;
        }
        render(&d, 0);
        if (!stack_ok())
            return;
        frame_crc();
    }
#ifdef S3_BOOT_APPS
    for (unsigned i = 0; i < 100; ++i) {
        if (!dispatch(&d, S3_KEY_ENTER) || d.view != QR || !s3_app_typing() || !dispatch(&d, 'A')) {
            emit("!reopen\n");
            return;
        }
        render(&d, 0);
        if (!dispatch(&d, GO_HOME) || d.view != HOME || s3_app_typing()) {
            emit("!close\n");
            return;
        }
        s3_qr_reset();
        if (!exercise(&d, 12) || !exercise(&d, 13) || s3_app_open(S3_APP_QR, d.now)) {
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
