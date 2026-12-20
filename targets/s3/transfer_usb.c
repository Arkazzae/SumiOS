/* USB Serial/JTAG endpoint 1. No port reset and no change of USB mode.
 * Only the open transfer screen calls these routines. */
#include "transfer.h"
#include "app.h"
#include "boot/catalog/xip.h"
#ifdef S3_CARD
#include "usb/hid.h"
#include "net/portal.h"
#endif

#define FIFO (*(volatile uint32_t *)0x60038000)
#define STATUS (*(volatile uint32_t *)0x60038004)

static unsigned receive(uint8_t *bytes, unsigned room)
{
#ifdef S3_CARD
    if (s3_hid_pending() || s3_portal_pending())
        return 0;
#endif
    unsigned n = 0;
    while (n < room && n < 64 && (STATUS & 4))
        bytes[n++] = FIFO;
    return n;
}

static unsigned send(const uint8_t *bytes, unsigned count)
{
#ifdef S3_CARD
    if (s3_hid_pending() || s3_portal_pending())
        return 0;
#endif
    if (!(STATUS & 2))
        return 0;
    unsigned n = count < 63 ? count : 63;
    for (unsigned i = 0; i < n; ++i)
        FIFO = bytes[i];
    STATUS = 1;
    return n;
}

const s3_transfer_link_t s3_transfer_usb = {
    .receive = receive, .send = send, .pin = s3_package_pin,
    .buffer = s3_app_buffer, .stage = s3_package_stage,
};
