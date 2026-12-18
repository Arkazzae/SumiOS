/* One directly attached host on a /30. ESP-IDF's AP DHCP server would
 * advertise the device itself as DNS even with OFFER_DNS cleared. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define USB_ADDRESS 0xc0a84d01u
#define USB_PEER    0xc0a84d02u

enum { USB_DHCP_REPLY = 300, USB_DHCP_LIMIT = 576 };

/* DISCOVER and REQUEST only, no relay, router or DNS service. Caller sends
 * replies only on the USB netif. The packet buffer is reused in place. */
static inline bool usb_dhcp(uint8_t *p, size_t n)
{
    static const uint8_t server[] = {192, 168, 77, 1}, host[] = {192, 168, 77, 2};
    static const uint8_t cookie[] = {99, 130, 83, 99};
    if (n < 244 || n > USB_DHCP_LIMIT || p[0] != 1 || p[1] != 1 || p[2] != 6 ||
        p[3] || memcmp(p + 236, cookie, 4) || memcmp(p + 24, "\0\0\0\0", 4))
        return false;
    bool end = false, wrong = false;
    unsigned type = 0;
    for (size_t i = 240; i < n;) {
        uint8_t option = p[i++];
        if (!option)
            continue;
        if (option == 255) {
            end = true;
            break;
        }
        if (i == n)
            return false;
        size_t len = p[i++];
        if (len > n - i)
            return false;
        if (option == 53) {
            if (len != 1 || type || (p[i] != 1 && p[i] != 3))
                return false;
            type = p[i];
        } else if (option == 54 && (len != 4 || memcmp(p + i, server, 4))) {
            return false;
        } else if (option == 50) {
            if (len != 4)
                return false;
            wrong |= memcmp(p + i, host, 4) != 0;
        }
        i += len;
    }
    if (!type || !end)
        return false;
    wrong |= memcmp(p + 12, "\0\0\0\0", 4) && memcmp(p + 12, host, 4);
    uint8_t answer = type == 1 ? 2 : wrong ? 6 : 5;
    p[0] = 2;
    memset(p + 8, 0, 20);
    memset(p + 34, 0, USB_DHCP_REPLY - 34);
    memcpy(p + 236, cookie, 4);
    uint8_t options[] = {53, 1, answer, 54, 4, server[0], server[1], server[2], server[3],
                         51, 4, 0, 0, 14, 16, 1, 4, 255, 255, 255, 252, 255};
    if (answer == 6)
        options[9] = 255;
    else
        memcpy(p + 16, host, 4);
    memcpy(p + 240, options, sizeof options);
    return true;
}
