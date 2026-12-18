#include "desktop.h"
#include "uart.h"
#ifdef S3_BOOT_APPS
#include "catalog/scan.h"
#endif

extern volatile unsigned stack_guard[];

static void frame_crc(void)
{
    const unsigned char *p = (const unsigned char *)pixels;
    unsigned crc = ~0u;
    for (unsigned i = 0; i < sizeof pixels; i++) {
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
    emit("@desktop\n");
    for (unsigned i = 0; i < 16; ++i)
        stack_guard[i] = 0xace0face;
#ifdef S3_BOOT_APPS
    /* Reuse the framebuffer as temporary storage before drawing the first frame. */
    s3_scan(pixels, emit);
#endif
    /* Use the same System screen fixture as the native reference renderer. */
    desktop_t d = {.selection = QR, .keyboard = true, .panel = true};
    for (unsigned step = 0; step < FRAME_COUNT; ++step) {
        if (!exercise(&d, step)) {
            emit("!navigation\n");
            return;
        }
        render(&d, 0);
        for (unsigned i = 0; i < 16; ++i) {
            if (stack_guard[i] != 0xace0face) {
                emit("!stack\n");
                return;
            }
        }
        frame_crc();
    }
    emit("@desktop-ok\n");
}
