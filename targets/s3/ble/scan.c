/* Passive scan. Facts, sources and evidence levels are in
 * ../radio/notes/ble.md. */
#include "scan.h"
#include <stddef.h>

typedef struct {
    uint32_t address, mask, value;
} field_t;

/* The receiver goes to Bluetooth when the core asks for it and the
 * arbiter in the Wi-Fi MAC lets it win. Without either the first event
 * never ends. A reset of the core clears its side. The arbiter's side
 * outlives the modem's power-off, so stop() puts it back. */
enum { CORE_COEX = BLE_CORE_BASE + 0x150, CORE_COEX_ON = 3 };
static const field_t ARBITER = {0x60035084u, 0x0f000000u, 12u << 24};

/* While this bit is set, software and not the core chooses the frequency. */
enum { HOP_CHANNEL = 0x6000e0c4u, HOP_SOFTWARE = 1u << 25 };

/* All of the baseband that reception needs beyond phy_start(). The gain
 * ladder is the upper 77 of Wi-Fi's 83 steps, so Bluetooth needs no
 * entries of its own in the gain memory. */
enum { LADDER_TOP = 76, LADDER_BASE = 82 - LADDER_TOP };
static const field_t BASEBAND[] = {
    {0x60011008u, 0x1f800000u, 4u << 23},             /* receive path */
    {0x6001c0a4u, 0x003f8000u, LADDER_TOP << 15},
    {0x6001c0d0u, 0x01fe0000u, LADDER_BASE << 17},
    {0x60011848u, 0x00ff0000u, LADDER_BASE << 16},
};

/* The notes explain each of them under "Radio timing". */
static const ble_core_field_t TIMING[] = {
    {0x070, 0xffffffffu, 0},                /* no radio on a serial port */
    {0x074, 0x00003ff0u, 0x00001020u},      /* correlator and radio interface */
    {0x078, 0x00070000u, 0},                /* no wrong bit in the access address */
    {0x080, 0x00ff0000u, 64u << 16},        /* receiver on 64 us before the window */
    {0x0e0, 0x03ff01ffu, 500u << 16 | 300}, /* fetch 150 us before, give up at 250 us */
};

static uint32_t rd(const ble_scan_t *s, uint32_t address)
{
    if (s->config.io)
        return s->config.io->read(s->config.context, address);
    return *(volatile uint32_t *)(uintptr_t)address;
}

static void wr(const ble_scan_t *s, uint32_t address, uint32_t value)
{
    if (s->config.io)
        s->config.io->write(s->config.context, address, value);
    else
        *(volatile uint32_t *)(uintptr_t)address = value;
}

static void put(const ble_scan_t *s, const field_t *f, uint32_t value)
{
    wr(s, f->address, (rd(s, f->address) & ~f->mask) | (value & f->mask));
}

/* The core's hooks. Their context is the scan. */
static uint32_t core_read(void *context, unsigned offset)
{
    return rd(context, BLE_CORE_BASE + offset);
}

static void core_write(void *context, unsigned offset, uint32_t value)
{
    wr(context, BLE_CORE_BASE + offset, value);
}

static uint32_t address(void *context, const volatile void *pointer)
{
    const ble_scan_t *s = context;
    return s->config.address(s->config.context, pointer);
}

static void spin(void *context)
{
    const ble_scan_t *s = context;
    s->config.spin(s->config.context);
}

static bool baseband(void *context)
{
    const ble_scan_t *s = context;
    for (unsigned i = 0; i < sizeof BASEBAND / sizeof BASEBAND[0]; i++)
        put(s, &BASEBAND[i], BASEBAND[i].value);
    return true;
}

static ble_core_status_t off(ble_scan_t *s, ble_core_status_t why)
{
    ble_core_stop(&s->core);
    put(s, &ARBITER, s->arbiter);
    s->on = false;
    return why;
}

static ble_core_status_t next(ble_scan_t *s)
{
    do
        s->channel = s->channel < 37 || s->channel >= 39 ? 37 : s->channel + 1;
    while (!(s->config.channels >> (s->channel - 37) & 1));
    ble_core_status_t r = ble_core_listen(&s->core, s->channel, s->config.slots);
    return r == BLE_CORE_OK ? r : off(s, r);
}

ble_core_status_t ble_scan_start(ble_scan_t *s, const ble_scan_config_t *config,
                                 ble_core_memory_t *memory)
{
    static const ble_core_io_t CORE_IO = {core_read, core_write};

    if (!s)
        return BLE_CORE_BAD_ARGS;
    *s = (ble_scan_t){.on = false};
    if (!config || !memory || !config->channels ||
        config->channels & ~(unsigned)BLE_SCAN_ALL || config->slots < 1 ||
        config->slots > BLE_CORE_SLOTS)
        return BLE_CORE_BAD_ARGS;
    s->config = *config;
    if (rd(s, HOP_CHANNEL) & HOP_SOFTWARE)
        return BLE_CORE_NO_RADIO;
    s->arbiter = rd(s, ARBITER.address);
    const ble_core_config_t core = {
        .context = s,
        .sink = config->sink,
        .io = config->io ? &CORE_IO : NULL,
        .address = config->address ? address : NULL,
        .baseband = baseband,
        .receive = config->receive,
        .spin = config->spin ? spin : NULL,
        .radio = TIMING,
        .radio_count = sizeof TIMING / sizeof TIMING[0],
    };
    ble_core_status_t r = ble_core_start(&s->core, &core, memory);
    if (r != BLE_CORE_OK)
        return off(s, r);
    wr(s, CORE_COEX, rd(s, CORE_COEX) | CORE_COEX_ON);
    put(s, &ARBITER, ARBITER.value);
    s->on = true;
    return next(s);
}

ble_core_status_t ble_scan_poll(ble_scan_t *s)
{
    if (!s->on)
        return BLE_CORE_OFF;
    ble_core_status_t r = ble_core_poll(&s->core);
    if (r != BLE_CORE_OK)
        return off(s, r);
    return s->core.running ? BLE_CORE_OK : next(s);
}

void ble_scan_stop(ble_scan_t *s)
{
    if (s->on)
        off(s, BLE_CORE_OK);
}
