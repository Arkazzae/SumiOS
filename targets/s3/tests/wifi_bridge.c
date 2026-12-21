/* The station behind a simulated driver on stdin and stdout. Records
 * are one type octet, a little-endian 16-bit length and the payload.
 * Each command is answered by everything the station did, then 'Z'. */
#include "../wifi/station.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static wifi_station_t station;
static uint32_t clock_ms;
static uint8_t counter;
static bool offload;

static void put(int type, const void *data, unsigned size)
{
    putchar(type);
    putchar(size & 255);
    putchar(size >> 8);
    if (size)
        fwrite(data, 1, size, stdout);
}

/* 'F' for frames sent as given, 'X' for frames the hardware encrypts. */
static bool send(void *context, const uint8_t *frame, unsigned size, bool encrypt)
{
    (void)context;
    put(encrypt ? 'X' : 'F', frame, size);
    return true;
}

static void set_channel(void *context, unsigned channel)
{
    (void)context;
    uint8_t c = channel;
    put('H', &c, 1);
}

static void set_filter(void *context, const uint8_t mac[6], const uint8_t *bssid)
{
    (void)context;
    (void)mac;
    put('L', bssid, bssid ? 6 : 0);
}

static bool install_key(void *context, bool pairwise, unsigned id, const uint8_t *key,
                        const uint8_t *rsc)
{
    (void)context;
    (void)rsc;
    uint8_t record[18] = {pairwise, id};
    if (key)
        memcpy(record + 2, key, 16);
    put('K', record, key ? 18 : 2);
    return offload;
}

static uint32_t milliseconds(void *context)
{
    (void)context;
    return clock_ms;
}

/* Deterministic for the test. Never use this source for real keys. */
static bool random_bytes(void *context, uint8_t *out, unsigned size)
{
    (void)context;
    while (size--)
        *out++ = 0x40 + counter++;
    return true;
}

static void deliver(void *context, const uint8_t *ether, unsigned size)
{
    (void)context;
    put('P', ether, size);
}

static void notify(void *context, wifi_event_t event, unsigned detail)
{
    (void)context;
    uint8_t record[5] = {event, detail, detail >> 8, detail >> 16, detail >> 24};
    put('V', record, 5);
}

static const wifi_driver_t driver = {
    .send = send,
    .set_channel = set_channel,
    .set_filter = set_filter,
    .install_key = install_key,
    .milliseconds = milliseconds,
    .random = random_bytes,
};

static const wifi_upper_t upper = {.deliver = deliver, .notify = notify};

static bool take(void *data, size_t size)
{
    return fread(data, 1, size, stdin) == size;
}

int main(void)
{
    static uint8_t in[65536];
    uint8_t head[3];
    /* Start near the 32-bit wrap so deadlines cross it. */
    clock_ms = UINT32_MAX - 3000;
    while (take(head, 3)) {
        unsigned size = head[1] | head[2] << 8;
        if (!take(in, size))
            return 1;
        switch (head[0]) {
        case 'I': {
            wifi_config_t config = wifi_default_config;
            config.kdf_budget = 8192;
            config.active = size > 6 && in[6];
            offload = size > 7 && in[7];
            wifi_init(&station, &driver, &upper, &config, in);
            break;
        }
        case 'C': {
            char pass[64] = {0};
            unsigned ssid = in[0];
            if (size - 1 - ssid < sizeof pass)
                memcpy(pass, in + 1 + ssid, size - 1 - ssid);
            uint8_t ok = wifi_connect(&station, in + 1, ssid, pass);
            put('B', &ok, 1);
            break;
        }
        case 'S': {
            uint8_t ok = wifi_scan(&station);
            put('B', &ok, 1);
            break;
        }
        case 'D':
            wifi_disconnect(&station);
            break;
        case 'R':
            /* RSSI, channel, 1 if the simulated hardware decrypted it. */
            if (size < 3)
                return 1;
            wifi_receive(&station, in + 3, size - 3, (int8_t)in[0], in[1], in[2] & 1);
            break;
        case 'T':
            clock_ms += in[0] | in[1] << 8 | in[2] << 16 | (uint32_t)in[3] << 24;
            wifi_tick(&station);
            break;
        case 'E': {
            uint8_t ok = wifi_send(&station, in, size);
            put('B', &ok, 1);
            break;
        }
        case 'Q': {
            uint8_t state[2] = {station.state, station.channel};
            put('Q', state, 2);
            break;
        }
        default:
            return 1;
        }
        put('Z', NULL, 0);
        fflush(stdout);
    }
    return 0;
}
