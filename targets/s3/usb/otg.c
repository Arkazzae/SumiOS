/* ESP32-S3 TRM ch. 32. Full speed device, CPU FIFO access, no DMA.
 * Poll from one scheduler task. Only reset and FIFO handshakes spin. */
#include "otg.h"
#include <string.h>

#define BIT(n) (1u << (n))
#define DWC 0x60080000u
#define R(off) otg_read(DWC + (off))
#define W(off, value) otg_write(DWC + (off), (value))
#define IN(ep) (0x900 + (ep) * 32)
#define OUT 0xb00
#define BULK_OUT (OUT + 64)
#define FIFO(ep) (0x1000 * (1 + (ep)))
enum {
    AHB = 8, USB = 12, RESET = 16, STATUS = 20, MASK = 24, POP = 32, RX = 36,
    TX0 = 40, ID = 64, TX1 = 0x104, TX2 = 0x108, CONFIG = 0x800, CONTROL = 0x804, STATE = 0x808,
    INT = 8, SIZE = 16, SPACE = 24,
    SOF = BIT(3), DATA = BIT(4), SUSPEND = BIT(11), BUS_RESET = BIT(12),
    ENUMERATED = BIT(13), DISCONNECT = BIT(29),
    CLEAR_NAK = BIT(26), SET_NAK = BIT(27), DATA0 = BIT(28), STALL = BIT(21),
    ACTIVE = BIT(15), DISABLE = BIT(30), ONE_PACKET = BIT(19), COMPLETE = 1,
    DETACH = BIT(1), FLUSH_RX = BIT(4), FLUSH_TX = BIT(5),
    WORDS = 128, /* The receive FIFO. */
};
#define ENABLE BIT(31)
#define RESUME BIT(31)
#define EVENTS (SOF | DATA | SUSPEND | BUS_RESET | ENUMERATED | DISCONNECT | RESUME)

static const otg_function_t *owner;
static struct {
    uint8_t command[8], reply[USB_CONTROL], packet[8];
    unsigned offset, remain, received;
    bool setup, output, zero, busy, enabled, fault, sleeping;
    bool bulk, sending, listening;
} ep;

static bool await_bits(unsigned reg, uint32_t mask, uint32_t bits)
{
    for (unsigned i = 0; i < 2048; ++i)
        if ((R(reg) & mask) == bits)
            return true;
    ep.fault = true;
    return false;
}

static bool flush(unsigned direction, unsigned fifo)
{
    W(RESET, direction | fifo << 6);
    if (!await_bits(RESET, direction, 0))
        return false;
    otg_delay(1);
    return true;
}

/* Before the pull-up, when nothing can arrive. A flush of the receiver with a
 * packet in it puts its pointers out of step for good: on a real board no
 * SETUP ended after that, whatever the computer tried. So a bus reset does not
 * flush the receiver, see drain(). */
static bool fifos(void)
{
    /* Share the last 64 words between notifications and bulk IN. */
    W(RX, WORDS);
    W(TX0, WORDS | (64u << 16));
    W(TX1, 192 | ((owner->receive ? 32u : 64u) << 16));
    if (owner->receive)
        W(TX2, 224 | (32u << 16));
    return flush(FLUSH_TX, 16) && flush(FLUSH_RX, 0);
}

/* Reads and drops what came before a bus reset, or after one that is only
 * noticed now. The computer asks again. Each entry takes a word or more. */
static bool drain(void)
{
    for (unsigned i = 0; i < WORDS; ++i) {
        if (!(R(STATUS) & DATA))
            return true;
        unsigned bytes = R(POP) >> 4 & 2047;
        if (bytes > 64)
            return false;
        for (unsigned at = 0; at < bytes; at += 4)
            (void)R(FIFO(0));
    }
    return false;
}

static void restore(uint32_t address, uint32_t mask, uint32_t saved)
{
    otg_write(address, (otg_read(address) & ~mask) | (saved & mask));
}

/* The internal D-/D+ pair is shared with USB Serial/JTAG. Save its
 * routing and the five dedicated matrix inputs, including session end.
 * Never drive VBUS or modify eFuses. */
enum {
    GATE = 0x600c0018, RST = 0x600c0020, CLOCK = BIT(23),
    SERIAL = 0x60038018, ROUTE = 0x60008120, WRAP = 0x60039000,
    MATRIX = 0x6000423c, DM = 0x60009050, DP = 0x60009054,
    MUX = BIT(20) | BIT(19), PAD = BIT(14), PULLS = BIT(7) | BIT(8),
};
static struct {
    uint32_t gate, reset, serial, route, wrap, matrix[5], dm, dp;
} pins;

void otg_release(void)
{
    if (!owner)
        return;
    otg_write(RST, otg_read(RST) | CLOCK);
    otg_write(RST, otg_read(RST) & ~CLOCK);
    otg_write(WRAP, pins.wrap);
    for (unsigned i = 0; i < 5; ++i)
        otg_write(MATRIX + 4 * i, pins.matrix[i]);
    restore(DM, PULLS, pins.dm);
    restore(DP, PULLS, pins.dp);
    restore(ROUTE, MUX, pins.route);
    restore(SERIAL, PAD, pins.serial);
    restore(RST, CLOCK, pins.reset);
    restore(GATE, CLOCK, pins.gate);
    memset(&ep, 0, sizeof ep);
    owner = NULL;
}

void otg_connect(bool on)
{
    W(CONTROL, on ? R(CONTROL) & ~DETACH : R(CONTROL) | DETACH);
}

bool otg_start(const otg_function_t *function)
{
    if (owner || !function)
        return false;
    owner = function;
    memset(&ep, 0, sizeof ep);
    pins.gate = otg_read(GATE);
    pins.reset = otg_read(RST);
    pins.route = otg_read(ROUTE);
    pins.serial = otg_read(SERIAL);
    pins.dm = otg_read(DM);
    pins.dp = otg_read(DP);
    otg_write(GATE, pins.gate | CLOCK);
    otg_write(RST, pins.reset & ~CLOCK);
    pins.wrap = otg_read(WRAP);
    otg_write(RST, pins.reset | CLOCK);
    otg_write(RST, pins.reset & ~CLOCK);
    otg_write(SERIAL, pins.serial & ~PAD);
    otg_write(DM, pins.dm & ~PULLS);
    otg_write(DP, pins.dp & ~PULLS);
    /* IDDIG high, AVALID low, BVALID and VBUSVALID high, SESSEND low. */
    for (unsigned i = 0; i < 5; ++i) {
        pins.matrix[i] = otg_read(MATRIX + 4 * i);
        otg_write(MATRIX + 4 * i, i == 1 || i == 4 ? 0xbc : 0xb8);
    }
    otg_write(WRAP, BIT(18) | BIT(19) | BIT(20) | BIT(22) | BIT(31));
    otg_write(ROUTE, pins.route | MUX);
    otg_delay(10);
    if ((R(ID) >> 16) != 0x4f54 || (otg_read(ROUTE) & MUX) != MUX)
        goto fail;
    W(0xe00, 0); /* PCGCCTL */
    if (!await_bits(RESET, BIT(31), BIT(31)))
        goto fail;
    W(RESET, 1);
    if (!await_bits(RESET, 1, 0))
        goto fail;
    otg_delay(5);
    W(AHB, 0);
    W(USB, BIT(30) | BIT(6) | (6u << 10)); /* Force device, FS PHY, TRDT. */
    W(CONTROL, DETACH);
    W(CONFIG, 3 | BIT(2)); /* 48 MHz full speed, reject nonempty OUT status. */
    if (!fifos())
        goto fail;
    W(MASK, EVENTS);
    W(STATUS, ~0u);
    return true;
fail:
    otg_release();
    return false;
}

void otg_address(unsigned value)
{
    W(CONFIG, (R(CONFIG) & ~(127u << 4)) | value << 4);
}

static void listen(void)
{
    /* EP0 max packet size is 64 (encoded as zero). */
    W(OUT + SIZE, (3u << 29) | ONE_PACKET | 64);
    W(OUT, ACTIVE | ENABLE | CLEAR_NAK);
}

static bool reset(void)
{
    memset(&ep, 0, sizeof ep);
    owner->reset();
    otg_address(0);
    if (!drain() || !flush(FLUSH_TX, 16))
        return false;
    W(IN(1), SET_NAK);
    W(IN(0), ACTIVE | SET_NAK);
    W(OUT, ACTIVE | SET_NAK);
    W(IN(0) + INT, ~0u);
    W(IN(1) + INT, ~0u);
    W(OUT + INT, ~0u);
    W(0x810, COMPLETE | BIT(3)); /* DIEPMSK */
    W(0x814, COMPLETE | BIT(3)); /* DOEPMSK */
    if (owner->receive) {
        W(IN(2), SET_NAK);
        W(BULK_OUT, SET_NAK);
        W(IN(2) + INT, ~0u);
        W(BULK_OUT + INT, ~0u);
    }
    W(0x81c, BIT(16) | 3 | (owner->receive ? BIT(18) | BIT(2) : 0)); /* DAINTMSK */
    listen();
    return true;
}

static bool abort_in(unsigned n)
{
    unsigned reg = IN(n);
    if (R(reg) & ENABLE) {
        W(reg, R(reg) | SET_NAK | DISABLE);
        if (!await_bits(reg, ENABLE, 0))
            return false;
    }
    W(reg + INT, ~0u);
    return flush(FLUSH_TX, n);
}

bool otg_interrupt(bool on, bool halted)
{
    if (!abort_in(1))
        return false;
    ep.busy = false;
    ep.enabled = on && !halted;
    uint32_t ctl = USB_INTERRUPT | ACTIVE | (3u << 18) | BIT(22);
    W(IN(1), SET_NAK | (on ? ctl | (halted ? STALL : DATA0) : 0));
    return true;
}

bool otg_ready(void)
{
    return ep.enabled && !ep.busy && !ep.sleeping && !(R(IN(1)) & ENABLE) &&
           (R(IN(1) + SPACE) & 0xffff) >= USB_INTERRUPT / 4;
}

static void send_packet(unsigned n, const uint8_t *bytes, unsigned count)
{
    unsigned reg = IN(n);
    W(reg + SIZE, ONE_PACKET | count);
    W(reg, (R(reg) & ~(STALL | SET_NAK | DISABLE)) | ENABLE | CLEAR_NAK);
    while (count) {
        uint32_t v = 0;
        unsigned take = count < 4 ? count : 4;
        memcpy(&v, bytes, take);
        W(FIFO(n), v);
        bytes += take;
        count -= take;
    }
}

void otg_send(const uint8_t *packet, unsigned count)
{
    ep.busy = true;
    send_packet(1, packet, count);
}

static bool receive(void);

static bool abort_out(void)
{
    if (R(BULK_OUT) & ENABLE) {
        W(CONTROL, R(CONTROL) | BIT(9)); /* Global OUT NAK during disable. */
        /* Slave mode posts the global OUT NAK in the receive FIFO. */
        for (unsigned i = 0; i < 2048 && !(R(STATUS) & BIT(7)); ++i)
            if ((R(STATUS) & DATA) && !receive()) {
                ep.fault = true;
                return false;
            }
        if (!(R(STATUS) & BIT(7))) {
            ep.fault = true;
            return false;
        }
        W(BULK_OUT, R(BULK_OUT) | DISABLE | SET_NAK);
        bool ok = await_bits(BULK_OUT, ENABLE, 0);
        W(CONTROL, R(CONTROL) | BIT(10));
        if (!ok)
            return false;
    }
    ep.listening = false;
    W(BULK_OUT + INT, ~0u);
    return true;
}

bool otg_bulk(bool on)
{
    if (!owner || !owner->receive || !abort_in(2) || !abort_out())
        return false;
    ep.bulk = on;
    ep.sending = false;
    uint32_t ctl = ACTIVE | 64 | (2u << 18) | DATA0;
    W(IN(2), SET_NAK | (on ? ctl | (2u << 22) : 0));
    W(BULK_OUT, SET_NAK | (on ? ctl : 0));
    return true;
}

/* Stall one direction, or clear its stall and start at DATA0. The other
 * direction keeps its transfer, its stall and its data toggle. */
bool otg_bulk_halt(bool in, bool halted)
{
    if (!ep.bulk || !(in ? abort_in(2) : abort_out()))
        return false;
    uint32_t ctl = SET_NAK | ACTIVE | 64 | (2u << 18) | (halted ? STALL : DATA0);
    if (in)
        ep.sending = false;
    W(in ? IN(2) : BULK_OUT, in ? ctl | (2u << 22) : ctl);
    return true;
}

bool otg_bulk_ready(void)
{
    return ep.bulk && !ep.sending && !ep.sleeping && !(R(IN(2)) & (ENABLE | STALL)) &&
           (R(IN(2) + SPACE) & 0xffff) >= 16;
}

void otg_bulk_send(const uint8_t *packet, unsigned count)
{
    ep.sending = true;
    send_packet(2, packet, count);
}

void otg_bulk_listen(void)
{
    if (ep.bulk && !ep.sleeping && !ep.listening && !(R(BULK_OUT) & (ENABLE | STALL))) {
        W(BULK_OUT + SIZE, ONE_PACKET | 64);
        W(BULK_OUT, R(BULK_OUT) | ENABLE | CLEAR_NAK);
        ep.listening = true;
    }
}

static void stall(void)
{
    ep.remain = 0;
    ep.zero = false;
    ep.output = false;
    listen();
    W(IN(0), ACTIVE | STALL);
    W(OUT, R(OUT) | STALL);
}

static void next(void)
{
    unsigned n = ep.remain < 64 ? ep.remain : 64;
    if (!n)
        ep.zero = false;
    if ((R(IN(0) + SPACE) & 0xffff) < (n + 3) / 4) {
        ep.fault = true;
        return;
    }
    send_packet(0, ep.reply + ep.offset, n);
    ep.offset += n;
    ep.remain -= n;
}

static void control(void)
{
    if (!abort_in(0))
        return;
    W(IN(0), ACTIVE | SET_NAK);
    ep.offset = ep.remain = 0;
    ep.output = ep.zero = false;
    ep.received = 0;
    int n = owner->setup(ep.command, ep.reply);
    if (n == USB_STALL) {
        stall();
        return;
    }
    listen();
    if (n == USB_OUTPUT) {
        ep.output = true;
        return;
    }
    unsigned requested = ep.command[6] | ep.command[7] << 8;
    if (ep.command[0] & 128) {
        if (!requested)
            return;
        ep.remain = (unsigned)n < requested ? (unsigned)n : requested;
        ep.zero = ep.remain < requested && !(ep.remain % 64);
    }
    next();
}

static bool receive(void)
{
    unsigned status = R(POP), kind = (status >> 17) & 15, bytes = (status >> 4) & 2047;
    bool ours = !(status & 15);
    if (bytes > 64)
        return false;
    uint8_t packet[64];
    for (unsigned at = 0; at < bytes; at += 4) {
        uint32_t v = R(FIFO(0));
        memcpy(packet + at, &v, 4);
    }
    if ((status & 15) == 2 && kind == 2 && ep.bulk && ep.listening)
        owner->receive(packet, bytes);
    if (!ours)
        return true;
    if (kind == 6) { /* SETUP data */
        ep.setup = bytes == 8;
        if (ep.setup)
            memcpy(ep.command, packet, 8);
        else
            stall();
    } else if (kind == 2) {
        ep.received = bytes;
        if (bytes <= sizeof ep.packet)
            memcpy(ep.packet, packet, bytes);
    }
    return true;
}

bool otg_poll(void)
{
    uint32_t events = R(STATUS);
    W(STATUS, events & (EVENTS & ~DATA));
    if ((events & BUS_RESET) && !reset())
        return false;
    if (events & ENUMERATED) {
        if ((R(STATE) & 6) != 6)
            return false;
        W(CONTROL, R(CONTROL) | BIT(8)); /* Clear global IN NAK. */
    }
    if (events & (SUSPEND | DISCONNECT)) {
        if (ep.busy && !abort_in(1))
            return false;
        ep.sleeping = true;
        ep.busy = false;
        owner->suspend(true);
    } else if (ep.sleeping && (events & (RESUME | SOF))) {
        ep.sleeping = false;
        owner->suspend(false);
    }
    /* Reading GRXSTSP consumes exactly one entry. Hardware raises
     * STUP and XFRC after the corresponding status entry is popped. */
    for (unsigned i = 0; i < 16 && (R(STATUS) & DATA); ++i)
        if (!receive())
            return false;
    unsigned out = R(OUT + INT), in = R(IN(0) + INT), interrupt = R(IN(1) + INT);
    W(OUT + INT, out);
    W(IN(0) + INT, in);
    W(IN(1) + INT, interrupt);
    if (owner->receive) {
        unsigned sent = R(IN(2) + INT), got = R(BULK_OUT + INT);
        W(IN(2) + INT, sent);
        W(BULK_OUT + INT, got);
        if (sent & COMPLETE)
            ep.sending = false;
        if (got & COMPLETE)
            ep.listening = false;
    }
    if (out & BIT(3)) {
        if (ep.setup)
            control();
        else
            stall();
        ep.setup = false;
    } else if (out & COMPLETE) {
        ep.remain = 0;
        ep.zero = false;
        if (ep.output) {
            ep.output = false;
            if (ep.received <= sizeof ep.packet && owner->output(ep.packet, ep.received)) {
                listen();
                send_packet(0, ep.reply, 0);
            } else {
                stall();
            }
        } else {
            listen(); /* Status OUT. */
        }
    } else if (in & COMPLETE) {
        if (ep.remain || ep.zero)
            next();
    }
    if (interrupt & COMPLETE)
        ep.busy = false;
    return !ep.fault && !(in & BIT(3)); /* EP0 timeout */
}
