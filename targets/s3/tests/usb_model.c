/* A host on a simulated wire. Exercise the same slave-mode FIFO driver
 * on the desktop and on Xtensa, without a real USB input device. */
#include "usb_model.h"
#include "../usb/otg.h"
#include <string.h>

enum { BASE = 0x60080000, GINT = 0x14, RESET = 0x10, IN0 = 0x900, OUT0 = 0xb00 };
#define REG(off) bus.words[(off) / 4]
#define ENABLE (1u << 31)
#define STALL (1u << 21)
static const uint32_t external[] = {
    0x600c0018, 0x600c0020, 0x60038018, 0x60008120, 0x60039000,
    0x60009050, 0x60009054, 0x6000423c, 0x60004240, 0x60004244, 0x60004248, 0x6000424c,
};
static const uint32_t initial[] = {
    0x012345, 0x800000, 0x6000, 0x200, 0x81, 0x142, 0x251, 2, 4, 8, 16, 32,
};
static struct {
    uint32_t words[0xe04 / 4], pins[12];
    bool invalid, stuck, flush;
    uint32_t status[2], rx[16], tx[3][16];
    unsigned pops, read, put[3], size[3];
    bool toggle[2]; /* bulk IN, bulk OUT */
} bus;

void usb_model_init(void)
{
    memset(&bus, 0, sizeof bus);
    memcpy(bus.pins, initial, sizeof initial);
    REG(0x40) = 0x4f54400a;
    REG(0x804) = 2;
    REG(0x808) = 6;
    REG(RESET) = ENABLE;
    REG(0x918) = REG(0x938) = REG(0x958) = 64;
}

bool usb_model_valid(void)
{
    return !bus.invalid && !bus.pops;
}

bool usb_model_restored(void)
{
    return usb_model_valid() && !memcmp(bus.pins, initial, sizeof initial);
}

bool usb_model_connected(void)
{
    return (bus.pins[0] & (1 << 23)) && !(bus.pins[1] & (1 << 23)) &&
           !(bus.pins[2] & (1 << 14)) && (bus.pins[3] & 0x180000) == 0x180000 &&
           (bus.pins[4] & (1 << 18)) && !(bus.pins[4] & 4) &&
           bus.pins[7] == 0xb8 && bus.pins[8] == 0xbc && bus.pins[9] == 0xb8 &&
           bus.pins[10] == 0xb8 && bus.pins[11] == 0xbc &&
           (REG(12) & (1u << 30)) && !(REG(8) & 32) && !(REG(0x804) & 2);
}

void usb_model_stuck(bool reset, bool flush)
{
    bus.stuck = reset;
    bus.flush = flush;
}

static uint32_t *pin(uint32_t address)
{
    for (unsigned i = 0; i < sizeof external / sizeof *external; ++i)
        if (external[i] == address)
            return &bus.pins[i];
    bus.invalid = true;
    return &bus.pins[0];
}

void otg_delay(unsigned us)
{
    if (!us || us > 10)
        bus.invalid = true;
}

uint64_t otg_chip(void)
{
    return 0x123456789abc;
}

uint32_t otg_read(uint32_t address)
{
    if (address < BASE || address >= BASE + 0x4000)
        return *pin(address);
    unsigned off = address - BASE;
    if (off == 0x20 && bus.pops) {
        uint32_t s = bus.status[2 - bus.pops--];
        if (!bus.pops) {
            REG(GINT) &= ~16u;
            if (s == (1u << 17)) {
                REG(GINT) |= 128;
                return s;
            }
            unsigned reg = OUT0 + (s & 15) * 32;
            REG(reg + 8) |= ((s >> 17) & 15) == 4 ? 8 : 1;
            REG(reg) &= ~ENABLE;
        }
        return s;
    }
    if (off == 0x1000 && bus.read < 16)
        return bus.rx[bus.read++];
    if (off >= sizeof bus.words || (off & 3) || off == 0x20) {
        bus.invalid = true;
        return 0;
    }
    return REG(off);
}

/* A reset of the whole controller, by its own register or by the clock's. */
static void empty(void)
{
    bus.pops = 0;
    REG(GINT) &= ~(16u | 128u);
}

void otg_write(uint32_t address, uint32_t value)
{
    if (address < BASE || address >= BASE + 0x4000) {
        *pin(address) = value;
        if (address == external[1] && value & (1u << 23))
            empty();
        return;
    }
    unsigned off = address - BASE;
    if (off == 0x1000 || off == 0x2000 || off == 0x3000) {
        unsigned ep = off / 4096 - 1;
        if (!(REG(IN0 + ep * 32) & ENABLE) || bus.put[ep] * 4 >= bus.size[ep] ||
            bus.put[ep] >= 16) {
            bus.invalid = true;
            return;
        }
        bus.tx[ep][bus.put[ep]++] = value;
        return;
    }
    if (off >= sizeof bus.words || (off & 3)) {
        bus.invalid = true;
        return;
    }
    switch (off) {
    case RESET:
        REG(off) = ENABLE | (((value & 1) ? bus.stuck : bus.flush) ? value : 0);
        if (value & 1)
            empty();
        if (value & 16 && bus.pops)
            bus.invalid = true; /* The real one takes no SETUP after that. */
        if (value & 32) {
            unsigned n = (value >> 6) & 31;
            for (unsigned i = 0; i < 3; ++i)
                if (n == 16 || n == i)
                    bus.put[i] = 0;
        }
        break;
    case 0x804:
        if (value & (1u << 9)) {
            if (bus.pops)
                bus.invalid = true;
            bus.status[1] = 1u << 17;
            bus.pops = 1;
            REG(GINT) |= 16;
        }
        if (value & (1u << 10))
            REG(GINT) &= ~128u;
        REG(off) = value & ~(3u << 9);
        break;
    case 0xb40:
        if (value & (1u << 28))
            bus.toggle[1] = false;
        if ((value & (1u << 30)) && !(REG(GINT) & 128))
            bus.invalid = true;
        REG(off) = value & (1u << 30) ? 0 : value & ~(7u << 26);
        break;
    case GINT: case 0x908: case 0x928: case 0x948: case 0xb08: case 0xb48:
        REG(off) &= ~value;
        break;
    case 0x900: case 0x920: case 0x940: {
        unsigned n = (off - IN0) / 32;
        if (n == 2 && (value & (1u << 28)))
            bus.toggle[0] = false;
        if (value & (1u << 30)) {
            REG(off) &= ~ENABLE;
            REG(off + 8) |= 2;
            return;
        }
        if (value & ENABLE) {
            unsigned length = REG(off + 16) & 0x7ffff;
            if ((REG(off) & ENABLE) || (REG(off + 16) >> 19) != 1 ||
                length > (n == 1 ? USB_INTERRUPT : 64) || !(value & (1 << 26)))
                bus.invalid = true;
            bus.size[n] = length;
            bus.put[n] = 0;
        }
        REG(off) = value & ~(7u << 26);
        break;
    }
    default:
        REG(off) = value;
    }
}

void usb_model_event(uint32_t bits)
{
    REG(GINT) |= bits;
    /* What nobody has read stays in the receive FIFO, as on a real board. */
    if (bits & (1u << 12)) {
        REG(IN0) = REG(IN0 + 32) = REG(OUT0) = 0;
        /* A stall is the driver's to end. */
        REG(IN0 + 64) &= STALL;
        REG(OUT0 + 64) &= STALL;
    }
}

static void push(unsigned ep, bool setup, const uint8_t *data, unsigned size)
{
    /* A SETUP needs no enabled endpoint. */
    if (bus.pops || size > 64 || !(setup || REG(OUT0 + ep * 32) & ENABLE)) {
        bus.invalid = true;
        return;
    }
    if (setup) {
        REG(IN0) &= ~STALL;
        REG(OUT0) &= ~STALL;
    }
    bus.status[0] = ((setup ? 6u : 2u) << 17) | (size << 4) | ep;
    bus.status[1] = ((setup ? 4u : 3u) << 17) | ep;
    bus.pops = 2;
    bus.read = 0;
    if (size)
        memcpy(bus.rx, data, size);
    REG(GINT) |= 16;
}

void usb_model_setup(unsigned type, unsigned request, unsigned value, unsigned index, unsigned length)
{
    uint8_t b[8] = {type, request, value, value >> 8, index, index >> 8, length, length >> 8};
    push(0, true, b, 8);
}

void usb_model_out(const uint8_t *data, unsigned size)
{
    push(0, false, data, size);
}

bool usb_model_bulk(const uint8_t *data, unsigned size)
{
    if (bus.pops || !usb_model_connected() || !(REG(OUT0 + 64) & ENABLE))
        return false;
    bus.toggle[1] = !bus.toggle[1];
    push(2, false, data, size);
    return true;
}

int usb_model_take(unsigned ep, uint8_t packet[64])
{
    unsigned reg = IN0 + ep * 32;
    if (ep > 2 || !usb_model_connected())
        return -1;
    if (REG(reg) & STALL)
        return -2;
    if (!(REG(reg) & ENABLE))
        return -1;
    if (bus.put[ep] != (bus.size[ep] + 3) / 4 || bus.size[ep] > 64) {
        bus.invalid = true;
        return -1;
    }
    memcpy(packet, bus.tx[ep], bus.size[ep]);
    REG(reg) &= ~ENABLE;
    REG(reg + 8) |= 1;
    if (ep == 2)
        bus.toggle[0] = !bus.toggle[0];
    return bus.size[ep];
}

int usb_model_wire_out(usb_wire_t *host, const uint8_t *data, unsigned size)
{
    if (REG(OUT0 + 64) & STALL)
        return USB_WIRE_STALL;
    if (bus.pops || !usb_model_connected() || !(REG(OUT0 + 64) & ENABLE))
        return USB_WIRE_NAK;
    bool same = host->out == bus.toggle[1];
    host->out = !host->out;
    return same && usb_model_bulk(data, size) ? USB_WIRE_TAKEN : USB_WIRE_DROPPED;
}

int usb_model_wire_in(usb_wire_t *host, uint8_t packet[64])
{
    bool same = host->in == bus.toggle[0];
    int n = usb_model_take(2, packet);
    if (n < 0)
        return n;
    if (!same)
        return USB_WIRE_REPEAT;
    host->in = !host->in;
    return n;
}
