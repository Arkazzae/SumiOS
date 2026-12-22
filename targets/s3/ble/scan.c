/* Passive scan. Facts, sources and evidence levels are in
 * ../radio/notes/ble.md. */
#include "scan.h"
#include <stddef.h>

/* The core's side of the coexistence. A reset of the core clears it. */
enum {
    CORE_COEX = BLE_CORE_BASE + 0x150,
    CORE_COEX_LOW = 0x03, CORE_COEX_HIGH = 0xf0,
    CORE_PRIORITY = BLE_CORE_BASE + 0x15c,  /* one digit per kind of packet */
    CORE_PRIORITY_2 = BLE_CORE_BASE + 0x160,
};

/* The arbiter's side, in the Wi-Fi MAC. It outlives the modem's
 * power-off, so stop() puts it back. Without both sides Bluetooth never
 * gets the receiver. The device has only judged each side as a whole, so
 * the order is also the one of the trials that heard. */
static const ble_scan_field_t ARBITER[BLE_SCAN_ARBITER_FIELDS] = {
    {0x60035084u, 0x000fff00u, 60u << 8},
    {0x6003509cu, 0xffffffffu, 20u << 16 | 100},
    {0x60035098u, 0xffff0000u, 1600u << 16},
    {0x60035084u, 0x0f000001u, 12u << 24 | 1},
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

static void put(const ble_scan_t *s, const ble_scan_field_t *f, uint32_t value)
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

static bool tune(void *context, unsigned mhz)
{
    const ble_scan_t *s = context;
    return s->config.tune(s->config.context, mhz + BLE_SCAN_OFFSET_MHZ);
}

static bool baseband(void *context)
{
    const ble_scan_t *s = context;
    for (unsigned i = 0; i < s->config.baseband_count; i++)
        put(s, &s->config.baseband[i], s->config.baseband[i].value);
    return true;
}

static bool receive_only(const ble_scan_field_t *f)
{
    uint32_t a = f->address;
    if (a & 3 || f->value & ~f->mask)
        return false;
    /* What the library's transmit set-up writes. */
    if (a == 0x6001100cu || a == 0x60011018u || (a == 0x60011008u && f->mask & 0x007e0000u))
        return false;
    return (a >= 0x60011000u && a < 0x600110e0u) || (a >= 0x60011800u && a < 0x600118b4u) ||
           (a >= 0x6001c000u && a < 0x6001c1ccu);
}

static ble_core_status_t off(ble_scan_t *s, ble_core_status_t why)
{
    ble_core_stop(&s->core);
    for (unsigned i = 0; i < BLE_SCAN_ARBITER_FIELDS; i++)
        put(s, &ARBITER[i], s->arbiter[i]);
    s->on = false;
    return why;
}

static void take_front_end(ble_scan_t *s)
{
    wr(s, CORE_COEX, rd(s, CORE_COEX) | CORE_COEX_LOW);
    wr(s, CORE_PRIORITY, 0x8888888fu);
    wr(s, CORE_PRIORITY_2, 0);
    wr(s, CORE_COEX, rd(s, CORE_COEX) | CORE_COEX_HIGH);
    for (unsigned i = 0; i < BLE_SCAN_ARBITER_FIELDS; i++)
        put(s, &ARBITER[i], ARBITER[i].value);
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
    if (!config || !memory || !config->tune || !config->channels ||
        config->channels & ~(unsigned)BLE_SCAN_ALL || config->slots < 1 ||
        config->slots > BLE_CORE_SLOTS || (config->baseband_count && !config->baseband))
        return BLE_CORE_BAD_ARGS;
    for (unsigned i = 0; i < config->baseband_count; i++)
        if (!receive_only(&config->baseband[i]))
            return BLE_CORE_BAD_ARGS;
    s->config = *config;
    for (unsigned i = 0; i < BLE_SCAN_ARBITER_FIELDS; i++)
        s->arbiter[i] = rd(s, ARBITER[i].address);
    const ble_core_config_t core = {
        .context = s,
        .sink = config->sink,
        .io = config->io ? &CORE_IO : NULL,
        .address = config->address ? address : NULL,
        .baseband = baseband,
        .tune = tune,
        .receive = config->receive,
        .spin = config->spin ? spin : NULL,
        .radio = TIMING,
        .radio_count = sizeof TIMING / sizeof TIMING[0],
    };
    ble_core_status_t r = ble_core_start(&s->core, &core, memory);
    if (r != BLE_CORE_OK)
        return off(s, r);
    take_front_end(s);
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
