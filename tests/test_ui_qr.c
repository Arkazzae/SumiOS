/* The QR code on the Portal's page, module by module against the encoder of the QR app, which has
 * the size and the mask as arguments. */
#include <string.h>

#include "../apps/qr/qr.c"
#include "test.h"
#include "ui/setup.h"

static void same(const char *text)
{
    static qr_t q;
    uint32_t rows[UI_QR];
    CHECK(ui_qr(rows, text));
    CHECK(qr_encode(&q, text, strlen(text), 1, QR_L, 0));
    CHECK_EQ(q.size, UI_QR);
    int other = 0;
    for (int y = 0; y < UI_QR; y++) {
        CHECK_EQ(rows[y] >> UI_QR, 0);
        for (int x = 0; x < UI_QR; x++)
            other += (rows[y] >> x & 1) != qr_dark(&q, x, y);
    }
    CHECK_EQ(other, 0);
}

int main(void)
{
    char text[UI_QR_TEXT + 2] = "HTTP://";
    uint32_t rows[UI_QR];
    same("HTTP://192.168.1.23");
    same("HTTP://10.0.0.7");
    same("HTTP://255.255.255.255");
    /* Odd and even lengths up to the longest, which has no room for the four zeros of the end. */
    for (size_t n = strlen(text); n < UI_QR_TEXT; n++) {
        text[n] = "0123456789.ABCXYZ $%*+-/:"[n * 7 % 25];
        same(text);
    }
    text[UI_QR_TEXT] = '1';
    CHECK(!ui_qr(rows, text));
    CHECK(!ui_qr(rows, "http://10.0.0.7"));
    CHECK(!ui_qr(rows, "HTTP://10.0.0.7?"));
    TEST_END();
}
