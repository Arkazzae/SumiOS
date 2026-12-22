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
     * duration and retries unacknowledged unicast frames. False if busy.
     * With `encrypt`, the hardware encrypts the frame with the pairwise
     * key installed when send() is called, even if a new key is
     * installed before the frame leaves. The station sets `encrypt`
     * only while install_key() has returned true for a pairwise key.
     * Without it the frame goes out exactly as given, also while a
     * hardware key is installed: a repeated message 4 must reach an AP
     * that has not installed the PTK yet. After SAE, unicast deauth,
     * disassoc and action frames come with `encrypt` too: CCMP with the
     * nonce flag and AAD of management frames (12.5.3.3). A driver whose
     * hardware cannot do that must return false from install_key(). */
    bool (*send)(void *context, const uint8_t *frame, unsigned size, bool encrypt);
    /* Tune to a 2.4 GHz channel, 1 to 13. */
    void (*set_channel)(void *context, unsigned channel);
    /* Accept frames to `mac` and group addresses. With a BSSID, accept
     * only that BSS; with NULL, accept beacons and probe responses from all. */
    void (*set_filter)(void *context, const uint8_t mac[6], const uint8_t *bssid);
    /* Install a CCMP key; NULL `key` removes it. `rsc` is the six-octet
     * little-endian receive counter or NULL. Return true only if the
     * hardware will encrypt and decrypt with it. The station then sends
     * plaintext and expects received frames already decrypted, with the
     * Protected bit and the CCMP header and MIC removed, and `decrypted`
     * set. NULL: software. */
    bool (*install_key)(void *context, bool pairwise, unsigned id, const uint8_t *key,
                        const uint8_t *rsc);
    /* Monotonic milliseconds. Wraps after 49 days; only differences count. */
    uint32_t (*milliseconds)(void *context);
    /* Fill `out` with cryptographically random octets. False on failure. */
    bool (*random)(void *context, uint8_t *out, unsigned size);
} wifi_driver_t;

/* Called by the driver for every received frame, without FCS, with the
 * signal strength in dBm and the channel it arrived on.
 *
 * `decrypted` is true only for a frame that arrived with the Protected
 * bit and that the driver decrypted with a key installed through
 * install_key(). The driver must check, before it sets the flag:
 *   - the CCMP MIC;
 *   - the key: the pairwise key for a frame to our address, the group
 *     key with the frame's key ID for a group-addressed frame;
 *   - the replay counter: the packet number must be greater than the
 *     last one accepted with that key on that TID (IEEE 802.11-2020
 *     12.5.3.4.4), starting from the `rsc` given to install_key().
 *     Management frames have one more counter of their own.
 * The station keeps no receive counters for hardware keys. If the
 * hardware does not check replays, the driver must, and must drop the
 * frame. A frame that fails any check is dropped, not passed with
 * `decrypted` false. Every other frame, including all frames that
 * arrived without the Protected bit, is passed with `decrypted` false.
 * The station then accepts plaintext data only on an open network and
 * EAPOL frames, which carry their own MIC. */
void wifi_receive(wifi_station_t *station, const uint8_t *frame, unsigned size, int rssi,
                  unsigned channel, bool decrypted);
