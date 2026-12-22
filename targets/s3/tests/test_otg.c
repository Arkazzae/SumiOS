/* The bulk pair by itself: one direction stalled and cleared while the other
 * goes on, with the data toggles both sides keep. */
#include "test.h"
#include "usb_model.h"
#include "../usb/otg.h"
#include <string.h>

static unsigned got, last;
static uint8_t bytes[64];
static usb_wire_t host;

static int setup(const uint8_t command[8], uint8_t reply[USB_CONTROL])
{
    (void)command;
    (void)reply;
    return 0;
}

static bool output(const uint8_t *packet, unsigned count)
{
    (void)packet;
    (void)count;
    return true;
}

static void reset(void) {}
static void suspend(bool on) { (void)on; }

static void receive(const uint8_t *packet, unsigned count)
{
    (void)packet;
    ++got;
    last = count;
}

static void tick(void)
{
    CHECK(otg_poll());
    CHECK(usb_model_valid());
}

static void attach(void)
{
    static const otg_function_t function = {setup, output, reset, suspend, receive};
    CHECK(otg_start(&function));
    otg_connect(true);
    usb_model_event(3u << 12);
    tick();
    CHECK(!otg_bulk_halt(true, true) && !otg_bulk_halt(false, false));
    CHECK(otg_bulk(true));
    host = (usb_wire_t){0};
}

static void out(unsigned size)
{
    unsigned before = got;
    otg_bulk_listen();
    CHECK_EQ(usb_model_wire_out(&host, bytes, size), USB_WIRE_TAKEN);
    tick();
    CHECK(got == before + 1 && last == size);
}

static void in(unsigned size)
{
    CHECK(otg_bulk_ready());
    otg_bulk_send(bytes, size);
    CHECK_EQ(usb_model_wire_in(&host, bytes), size);
    tick();
}

/* One clear, in each state and with either toggle in the other direction. */
static void one_way(void)
{
    out(31);
    otg_bulk_send(bytes, 64);
    CHECK(otg_bulk_halt(true, true));
    CHECK_EQ(usb_model_wire_in(&host, bytes), USB_WIRE_STALL);
    CHECK(!otg_bulk_ready());
    out(64); /* OUT lives on. */
    out(8);  /* An odd count: its toggle is not where a restart puts it. */
    otg_bulk_listen();
    CHECK(otg_bulk_halt(true, false));
    CHECK_EQ(usb_model_wire_out(&host, bytes, 9), USB_WIRE_TAKEN);
    tick();
    CHECK_EQ(last, 9);
    out(10);
    host.in = false;
    CHECK_EQ(usb_model_wire_in(&host, bytes), USB_WIRE_NAK);
    in(13);
    out(31);
    in(0);
    in(64);

    otg_bulk_listen();
    CHECK(otg_bulk_halt(false, true));
    CHECK_EQ(usb_model_wire_out(&host, bytes, 64), USB_WIRE_STALL);
    otg_bulk_listen();
    CHECK_EQ(usb_model_wire_out(&host, bytes, 64), USB_WIRE_STALL);
    CHECK(!(otg_read(0x60080b40) >> 31)); /* Stalled, not enabled behind it. */
    otg_bulk_send(bytes, 13); /* IN lives on, with an odd count as well. */
    CHECK(otg_bulk_halt(false, false));
    host.out = false;
    CHECK_EQ(usb_model_wire_in(&host, bytes), 13);
    tick();
    CHECK_EQ(usb_model_wire_out(&host, bytes, 7), USB_WIRE_NAK);
    out(7);

    /* Clearing without a stall: the listening ends and has to start again. */
    otg_bulk_listen();
    CHECK(otg_bulk_halt(false, false) && otg_bulk_halt(true, false));
    host = (usb_wire_t){0};
    out(5);
    in(13);
}

static void both(bool halted)
{
    CHECK(otg_bulk_halt(true, halted) && otg_bulk_halt(false, halted));
    int want = halted ? USB_WIRE_STALL : USB_WIRE_NAK;
    CHECK_EQ(usb_model_wire_in(&host, bytes), want);
    CHECK_EQ(usb_model_wire_out(&host, bytes, 1), want);
}

/* What else ends a stall, both ways and with the toggles back at DATA0. */
static void ends(void)
{
    out(1);
    in(1);
    both(true);
    CHECK(otg_bulk(true)); /* SET_CONFIGURATION and SET_INTERFACE */
    host = (usb_wire_t){0};
    out(2);
    in(2);
    both(true);
    CHECK(otg_bulk(false));
    CHECK_EQ(usb_model_wire_in(&host, bytes), USB_WIRE_NAK);
    CHECK_EQ(usb_model_wire_out(&host, bytes, 1), USB_WIRE_NAK);
    CHECK(!otg_bulk_halt(true, true));
    CHECK(otg_bulk(true));
    both(true);
    usb_model_event(3u << 12);
    tick();
    CHECK_EQ(usb_model_wire_in(&host, bytes), USB_WIRE_NAK);
    CHECK_EQ(usb_model_wire_out(&host, bytes, 1), USB_WIRE_NAK);
    CHECK(otg_bulk(true));
    host = (usb_wire_t){0};
    out(3);
    in(3);
    both(true);
    otg_release();
    CHECK(usb_model_restored());
    attach();
    out(4);
    in(4);
}

int main(void)
{
    usb_model_init();
    attach();
    one_way();
    ends();
    otg_release();
    CHECK(usb_model_restored());
    TEST_END();
}
