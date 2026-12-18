/* A directly attached host. Its Internet route and DNS must not change. */
#include "../components/portal_usb/dhcp.h"
#include "test.h"

static const uint8_t discover[USB_DHCP_LIMIT] = {
    1, 1, 6, 0, 0x11, 0x22, 0x33, 0x44,
    [28] = 2, 3, 4, 5, 6, 7,
    [236] = 99, 130, 83, 99,
    53, 1, 1, 55, 3, 1, 3, 6, 255,
};

static void response(const uint8_t *p, int type)
{
    CHECK_EQ(p[0], 2);
    CHECK(!memcmp(p + 4, discover + 4, 4));
    CHECK(!memcmp(p + 28, discover + 28, 6));
    CHECK(!memcmp(p + 236, discover + 236, 4));
    const uint8_t host[] = {192, 168, 77, 2}, empty[] = {0, 0, 0, 0};
    CHECK(!memcmp(p + 16, type == 6 ? empty : host, 4));
    CHECK_EQ(p[242], type);
    const uint8_t server[] = {54, 4, 192, 168, 77, 1};
    CHECK(!memcmp(p + 243, server, sizeof server));
    bool mask = false, lease = false, end = false;
    for (size_t i = 240; i < USB_DHCP_REPLY;) {
        int code = p[i++];
        if (code == 255) {
            end = true;
            break;
        }
        CHECK(code != 3 && code != 6 && code != 121 && code != 249);
        if (i >= USB_DHCP_REPLY)
            break;
        size_t n = p[i++];
        if (i + n > USB_DHCP_REPLY)
            break;
        if (code == 1)
            mask = n == 4 && !memcmp(p + i, "\xff\xff\xff\xfc", 4);
        if (code == 51)
            lease = n == 4 && !memcmp(p + i, "\0\0\x0e\x10", 4);
        i += n;
    }
    CHECK(end);
    CHECK_EQ(mask, type != 6);
    CHECK_EQ(lease, type != 6);
}

int main(void)
{
    uint8_t p[USB_DHCP_LIMIT];
    memcpy(p, discover, sizeof p);
    for (size_t n = 0; n < 249; n++)
        CHECK(!usb_dhcp(p, n));
    CHECK(!usb_dhcp(p, sizeof p + 1));
    CHECK(usb_dhcp(p, 249));
    response(p, 2);
    CHECK(!usb_dhcp(p, USB_DHCP_REPLY));

    const uint8_t select[] = {53, 1, 3, 50, 4, 192, 168, 77, 2, 54, 4, 192, 168, 77, 1, 255};
    memcpy(p, discover, sizeof p);
    memcpy(p + 240, select, sizeof select);
    p[254] = 3; /* Asked a different server. */
    CHECK(!usb_dhcp(p, sizeof p));
    p[254] = 1;
    CHECK(usb_dhcp(p, sizeof p));
    response(p, 5);
    memcpy(p, discover, sizeof p);
    memcpy(p + 240, select, sizeof select);
    p[248] = 3;
    CHECK(usb_dhcp(p, sizeof p));
    response(p, 6);

    memcpy(p, discover, sizeof p);
    p[242] = 3;
    memcpy(p + 12, select + 5, 4);
    CHECK(usb_dhcp(p, sizeof p));
    response(p, 5);
    memcpy(p, discover, sizeof p);
    p[24] = 1;
    CHECK(!usb_dhcp(p, sizeof p));
    p[24] = 0;
    p[244] = 255;
    CHECK(!usb_dhcp(p, 249));
    memcpy(p, discover, sizeof p);
    p[243] = 53; /* Duplicate message type. */
    p[244] = 1;
    CHECK(!usb_dhcp(p, 249));
    TEST_END();
}
