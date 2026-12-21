/* The station on the transmit driver on the MAC model, on stdin and
 * stdout. The records are those of wifi_bridge.c, so the same access
 * point can drive it. 'F' is now a frame that arrived over the
 * simulated air, once however often it was repeated.
 *
 * Two more commands: 'W' sets the outcomes of the next attempts, used
 * in a circle, and 'N' reads the counters. The program fails if a rule
 * of the model was broken. */
#include "../wifi/station.h"
#include "wifi_tx_model.h"
#include <stdlib.h>

static wifi_station_t station;
/* The station runs on the access point's clock, so that deadlines are
 * exact in the tests. The driver runs on the model's, which also counts
 * the time that frames take. */
static uint64_t due;
static uint32_t unanswered;     /* unicast frames without an automatic ACK */
static uint8_t previous[WIFI_FRAME_MAX];
static unsigned previous_size;

static void put(int type, const void *data, unsigned size)
{
    putchar(type);
    putchar(size & 255);
    putchar(size >> 8);
    if (size)
        fwrite(data, 1, size, stdout);
}

/* The receiver drops a repeat of the frame it had last, as an access
 * point does (IEEE 802.11-2020 10.3.2.14). */
static void heard(const on_air_t *a)
{
    uint8_t f[WIFI_FRAME_MAX];
    memcpy(f, a->bytes, a->size);
    bool retry = f[1] & 0x08;
    f[1] &= (uint8_t)~0x08;
    /* The duration may differ, as a repeat can use another rate. */
    if (retry && a->size == previous_size && !memcmp(f, previous, 2) &&
        !memcmp(f + 4, previous + 4, a->size - 4))
        return;
    memcpy(previous, f, a->size);
    previous_size = a->size;
    put('F', f, a->size);
}

static void tune(void *context, unsigned channel)
{
    model_tune(context, channel);
    uint8_t c = channel;
    put('H', &c, 1);
}

/* Reports the key and leaves it to the software, like NULL. */
static bool install_key(void *context, bool pairwise, unsigned id, const uint8_t *key,
                        const uint8_t *rsc)
{
    (void)context;
    (void)rsc;
    uint8_t record[18] = {pairwise, id};
    if (key)
        memcpy(record + 2, key, 16);
    put('K', record, key ? 18 : 2);
    return false;
}

static uint32_t station_ms(void *context)
{
    (void)context;
    return (uint32_t)(due / 1000);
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

static const wifi_upper_t upper = {.deliver = deliver, .notify = notify};

static bool begin(const uint8_t *in, unsigned size)
{
    wifi_tx_config_t c = model_config();
    c.data = WIFI_RATE_11M;
    if (!model_start(wifi_mac_to_station, &station, &c))
        return false;
    mac.config.tune = tune;
    hw.heard = heard;
    due = hw.us;
    if (!model_arm(WIFI_TX_PER_RUN, WIFI_TX_PER_SECOND, WIFI_TX_RUN_MS))
        return false;
    /* The ninth octet asks for the driver exactly as wifi_tx_driver()
     * fills it in: no key records, and the model's clock. */
    if (size < 9 || !in[8]) {
        driver.install_key = install_key;
        driver.milliseconds = station_ms;
    }
    wifi_config_t config = wifi_default_config;
    config.kdf_budget = 8192;
    config.active = size > 6 && in[6];
    wifi_init(&station, &driver, &upper, &config, in);
    return true;
}

static bool take(void *data, size_t size)
{
    return fread(data, 1, size, stdin) == size;
}

int main(void)
{
    static uint8_t in[65536];
    uint8_t head[3];
    while (take(head, 3)) {
        unsigned size = head[1] | head[2] << 8;
        int answer = -1;
        if (!take(in, size))
            return 1;
        switch (head[0]) {
        case 'I':
            if (!begin(in, size))
                return 1;
            break;
        case 'C': {
            char pass[64] = {0};
            unsigned ssid = in[0];
            if (size - 1 - ssid < sizeof pass)
                memcpy(pass, in + 1 + ssid, size - 1 - ssid);
            answer = wifi_connect(&station, in + 1, ssid, pass);
            break;
        }
        case 'S':
            answer = wifi_scan(&station);
            break;
        case 'D':
            wifi_disconnect(&station);
            break;
        case 'R':
            /* The third octet, "decrypted", has no hardware here. */
            if (size < 3)
                return 1;
            if (!arrive(in + 3, size - 3, (int8_t)in[0]) && !(in[7] & 1))
                unanswered++;
            wifi_tx_poll(&tx, 4);
            break;
        case 'T':
            due += (in[0] | in[1] << 8 | in[2] << 16 | (uint64_t)in[3] << 24) * 1000;
            if (hw.us < due)
                hw.us = due;
            wifi_tx_poll(&tx, 4);
            wifi_tick(&station);
            break;
        case 'E':
            answer = wifi_send(&station, in, size);
            break;
        case 'Q': {
            uint8_t state[2] = {station.state, station.channel};
            put('Q', state, 2);
            break;
        }
        case 'W': {
            outcome_t list[16];
            if (size > 16)
                return 1;
            for (unsigned i = 0; i < size; i++)
                list[i] = (outcome_t)in[i];
            script(size, list);
            break;
        }
        case 'N': {
            uint32_t n[] = {tx.stats.attempts, tx.stats.sent, tx.stats.failed, tx.stats.busy,
                            tx.stats.expired, hw.acks, unanswered};
            put('N', n, sizeof n);
            break;
        }
        default:
            return 1;
        }
        settle();
        if (answer >= 0) {
            uint8_t ok = (uint8_t)answer;
            put('B', &ok, 1);
        }
        put('Z', NULL, 0);
        fflush(stdout);
    }
    wifi_tx_disarm(&tx);
    return hw.broken || !wifi_mac_quiet(&mac);
}
