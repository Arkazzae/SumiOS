#include "test.h"
#define S3_IR_MODEL
#define S3_BOOT_APPS
#include "../ir.c"

static const char *app;
const char *s3_app_id(void) { return app; }

static void frame(bool samsung)
{
    const uint8_t bytes[] = {7, samsung ? 7 : 248, 0x85, 0x7a};
    ir_model.cycles = UINT32_MAX - 100;
    RMT(0x70) = 0;
    CHECK(os_ir(7, 0x85, samsung));
    CHECK(!os_ir(0, 0, false));
    CHECK_EQ(s3_ir_poll(), IR_BUSY);
    CHECK_EQ(ROUTE, 1024 + 81);
    CHECK_EQ(GPIO(0x30), 1 << 12);
    CHECK_EQ((RMT(0x20) >> 8) & 255, 40);
    CHECK_EQ(RMT(0x80), 350 * 65536 + 701);
    CHECK_EQ(WORD(0), (4500 << 16) + 32768 + (samsung ? 4500 : 9000));
    for (unsigned j = 0; j < 32; ++j) {
        uint32_t code = WORD(j + 1);
        CHECK_EQ(code & 65535, 32768 + 560);
        CHECK_EQ(code >> 16, bytes[j / 8] & (1 << (j & 7)) ? 1690 : 560);
    }
    CHECK_EQ(WORD(33), 32768 + 560);
    ir_model.cycles += 2500000;
    CHECK_EQ(s3_ir_poll(), IR_BUSY);
    RMT(0x70) = TX_END;
    CHECK_EQ(s3_ir_poll(), IR_SENT);
    CHECK_EQ(s3_ir_poll(), IR_IDLE);
    CHECK_EQ(GPIO(0x34), 1 << 12);
    CHECK_EQ(ROUTE, 256);
    CHECK_EQ(MUX, 512);
    CHECK_EQ(CLOCK_ENABLE, 16);
    CHECK_EQ(RESET_ENABLE, 1 << 9);
}

int main(void)
{
    app = "qr";
    CHECK(!os_ir(0, 8, false));
    CHECK_EQ(CLOCK_ENABLE, 0);
    app = "remote";
    GPIO(0x2c) = 1 << 12;
    CHECK(!os_ir(0, 8, false));
    GPIO(0x2c) = 0;
    MUX = 512;
    ROUTE = 256;
    CLOCK_ENABLE = 16;
    RESET_ENABLE = 1 << 9;
    frame(false);
    frame(true);
    RMT(0x70) = 0;
    CHECK(os_ir(0, 0, false));
    ir_model.cycles += 4000000;
    CHECK_EQ(s3_ir_poll(), IR_ERROR);
    CHECK_EQ(ROUTE, 256);
    CHECK(os_ir(255, 255, true));
    RMT(0x70) = TX_END | TX_ERROR;
    CHECK_EQ(s3_ir_poll(), IR_ERROR);
    CHECK(os_ir(1, 2, false));
    s3_ir_close();
    CHECK_EQ(s3_ir_poll(), IR_IDLE);
    CHECK_EQ(MUX, 512);
    TEST_END();
}
