/* The interface between the station and a MAC/PHY driver. The station
 * never touches registers. A driver fills in these calls and passes every
 * received frame to wifi_receive(). All calls run on one task. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct wifi_station wifi_station_t;

typedef struct {
    void *context;
    /* Queue one MPDU without FCS. The driver adds the FCS, fills in
     * duration and retries unacknowledged unicast frames. False if busy. */
    bool (*send)(void *context, const uint8_t *frame, unsigned size);
    /* Tune to a 2.4 GHz channel, 1 to 13. */
    void (*set_channel)(void *context, unsigned channel);
    /* Accept frames to `mac` and group addresses. With a BSSID, accept
     * only that BSS; with NULL, accept beacons and probe responses from all. */
    void (*set_filter)(void *context, const uint8_t mac[6], const uint8_t *bssid);
    /* Install a CCMP key; NULL `key` removes it. `rsc` is the six-octet
     * little-endian receive counter or NULL. Return true only if the
     * hardware will encrypt and decrypt with it. The station then sends
     * plaintext and expects received frames already decrypted, with the
     * Protected bit and the CCMP header and MIC removed. NULL: software. */
    bool (*install_key)(void *context, bool pairwise, unsigned id, const uint8_t *key,
                        const uint8_t *rsc);
    /* Monotonic milliseconds. Wraps after 49 days; only differences count. */
    uint32_t (*milliseconds)(void *context);
    /* Fill `out` with cryptographically random octets. False on failure. */
    bool (*random)(void *context, uint8_t *out, unsigned size);
} wifi_driver_t;

/* Called by the driver for every received frame, without FCS, with the
 * signal strength in dBm and the channel it arrived on. */
void wifi_receive(wifi_station_t *station, const uint8_t *frame, unsigned size, int rssi,
                  unsigned channel);
