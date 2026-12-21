/* Station state machine: scan, open system authentication,
 * association, the 4-way handshake and data (IEEE 802.11-2020 11.1 to
 * 11.3 and 12.7). Every wait has a deadline; every retry has a bound. */
#include "station.h"
#include <string.h>

const wifi_config_t wifi_default_config = {
    .channels = 0x1fff,
    .dwell = 120,
    .reply = 300,
    .handshake = 2000,
    .beacon_loss = 10000,
    .backoff = 1000,
    .backoff_max = 32000,
    .kdf_budget = 64,
    .tries = 3,
    .attempts = 6,
    .handshakes = 2,
    .active = false,
};

/* Reason codes, table 9-49. */
enum { LEAVING = 3, HANDSHAKE_TIMEOUT = 15, ELEMENT_MISMATCH = 17 };

static uint32_t now(const wifi_station_t *s)
{
    return s->driver->milliseconds(s->driver->context);
}

static void arm(wifi_station_t *s, unsigned ms)
{
    s->deadline = now(s) + ms;
}

static bool due(const wifi_station_t *s)
{
    return (int32_t)(now(s) - s->deadline) >= 0;
}

static void notify(wifi_station_t *s, wifi_event_t event, unsigned detail)
{
    if (s->upper.notify)
        s->upper.notify(s->upper.context, event, detail);
}

static uint16_t next_sequence(wifi_station_t *s)
{
    return s->sequence++ & 0xfff;
}

/* Management frames and plaintext EAPOL go out as given. */
static bool transmit_frame(wifi_station_t *s, unsigned size, bool encrypt)
{
    return size && s->driver->send(s->driver->context, s->frame, size, encrypt);
}

static bool transmit(wifi_station_t *s, unsigned size)
{
    return transmit_frame(s, size, false);
}

static void tune(wifi_station_t *s, unsigned channel)
{
    s->channel = channel;
    s->driver->set_channel(s->driver->context, channel);
}

static bool secure(const wifi_station_t *s)
{
    return s->target.bss.security == WIFI_WPA2_PSK;
}

static void install(wifi_station_t *s, bool pairwise, unsigned id, const uint8_t *key,
                    const uint8_t *rsc)
{
    const wifi_driver_t *d = s->driver;
    bool hardware = d->install_key && d->install_key(d->context, pairwise, id, key, rsc) && key;
    wifi_key_t *k = pairwise ? &s->pairwise : &s->group;
    if (pairwise) {
        s->hw_pairwise = hardware;
    } else {
        s->hw_group = hardware;
        s->group_id = id;
        if (key)
            memcpy(s->group_tk, key, 16);
        else
            wifi_wipe(s->group_tk, sizeof s->group_tk);
    }
    if (key && !hardware)
        wifi_key_set(k, key, id, rsc);
    else
        wifi_key_clear(k);
}

/* Installs a GTK and removes the old one by its own ID. A GTK already
 * installed with the same ID and octets stays as it is: reinstalling it
 * would reset its receive counter and let old broadcasts be replayed. */
static void install_group(wifi_station_t *s, unsigned id, const uint8_t key[16], const uint8_t *rsc)
{
    bool installed = s->group.valid || s->hw_group;
    if (installed && s->group_id == id && wifi_equal(s->group_tk, key, 16))
        return;
    if (installed)
        install(s, false, s->group_id, NULL, NULL);
    install(s, false, id, key, rsc);
}

static void forget_keys(wifi_station_t *s)
{
    if (s->pairwise.valid || s->hw_pairwise)
        install(s, true, 0, NULL, NULL);
    if (s->group.valid || s->hw_group)
        install(s, false, s->group_id, NULL, NULL);
    wifi_key_clear(&s->pairwise);
    wifi_key_clear(&s->group);
    wifi_wipe(s->group_tk, sizeof s->group_tk);
    s->hw_pairwise = s->hw_group = false;
    uint8_t keep[32];
    memcpy(keep, s->supplicant.pmk, 32);
    wifi_wipe(&s->supplicant, sizeof s->supplicant);
    memcpy(s->supplicant.pmk, keep, 32);
    wifi_wipe(keep, sizeof keep);
}

static void deauthenticate(wifi_station_t *s, unsigned reason)
{
    transmit(s, wifi_build_deauth(s->frame, sizeof s->frame, s->mac, s->target.bss.bssid, reason,
                                  next_sequence(s)));
}

static void stop(wifi_station_t *s, wifi_event_t event, unsigned detail)
{
    forget_keys(s);
    wifi_wipe(s->supplicant.pmk, sizeof s->supplicant.pmk);
    s->have_pmk = false;
    s->state = WIFI_IDLE;
    s->driver->set_filter(s->driver->context, s->mac, NULL);
    notify(s, event, detail);
}

/* A failed attempt waits, doubling each time, then scans again. */
static void retry(wifi_station_t *s, wifi_event_t event, unsigned detail)
{
    forget_keys(s);
    if (++s->attempts >= s->config.attempts) {
        stop(s, event, detail);
        return;
    }
    uint32_t wait = s->config.backoff;
    for (unsigned i = 1; i < s->attempts && wait < s->config.backoff_max; ++i)
        wait *= 2;
    s->backoff = wait < s->config.backoff_max ? wait : s->config.backoff_max;
    s->state = WIFI_WAITING;
    arm(s, s->backoff);
}

static void handshake_failed(wifi_station_t *s, bool tell_ap)
{
    if (tell_ap)
        deauthenticate(s, HANDSHAKE_TIMEOUT);
    /* Without message 3 after message 2, the AP rejected our MIC: almost
     * always a wrong passphrase. Give up early instead of being blocked. */
    if (s->sent_m2 && ++s->handshakes >= s->config.handshakes) {
        stop(s, WIFI_EVENT_WRONG_PASSWORD, 0);
        return;
    }
    retry(s, WIFI_EVENT_FAILED, WIFI_HANDSHAKE);
}

static unsigned next_channel(const wifi_station_t *s, unsigned after)
{
    for (unsigned c = after + 1; c <= WIFI_CHANNELS; ++c)
        if (s->config.channels >> (c - 1) & 1)
            return c;
    return 0;
}

static void dwell_on(wifi_station_t *s, unsigned channel)
{
    tune(s, channel);
    if (s->config.active) {
        const uint8_t *ssid = s->scan_only ? NULL : s->ssid;
        unsigned size = s->scan_only ? 0 : s->ssid_size;
        transmit(s, wifi_build_probe(s->frame, sizeof s->frame, s->mac, ssid, size,
                                     next_sequence(s)));
    }
    arm(s, s->config.dwell);
}

static void start_scan(wifi_station_t *s)
{
    unsigned first = next_channel(s, 0);
    s->seen_count = 0;
    if (!first) {
        stop(s, s->scan_only ? WIFI_EVENT_SCAN_DONE : WIFI_EVENT_NOT_FOUND, 0);
        return;
    }
    s->state = WIFI_SCANNING;
    s->driver->set_filter(s->driver->context, s->mac, NULL);
    dwell_on(s, first);
}

static void send_auth(wifi_station_t *s)
{
    ++s->tries;
    transmit(s, wifi_build_auth(s->frame, sizeof s->frame, s->mac, s->target.bss.bssid,
                                next_sequence(s)));
    arm(s, s->config.reply);
}

static void send_assoc(wifi_station_t *s)
{
    ++s->tries;
    transmit(s, wifi_build_assoc(s->frame, sizeof s->frame, s->mac, &s->target.bss,
                                 NULL, next_sequence(s)));
    arm(s, s->config.reply);
}

static void finish_scan(wifi_station_t *s)
{
    if (s->scan_only) {
        s->state = WIFI_IDLE;
        notify(s, WIFI_EVENT_SCAN_DONE, s->seen_count);
        return;
    }
    int best = -1;
    unsigned problems = 0;
    bool mismatch = false;
    wifi_security_t want = s->have_pmk ? WIFI_WPA2_PSK : WIFI_OPEN;
    for (unsigned i = 0; i < s->seen_count; ++i) {
        const wifi_seen_t *e = &s->seen[i];
        if (e->bss.ssid_size != s->ssid_size || memcmp(e->bss.ssid, s->ssid, s->ssid_size))
            continue;
        if (e->bss.security != want) {
            problems |= e->bss.problems;
            mismatch = true;
            continue;
        }
        if (best < 0 || e->rssi > s->seen[best].rssi)
            best = i;
    }
    if (best < 0) {
        if (mismatch)
            stop(s, WIFI_EVENT_UNSUPPORTED, problems);
        else
            retry(s, WIFI_EVENT_NOT_FOUND, 0);
        return;
    }
    s->target = s->seen[best];
    tune(s, s->target.bss.channel);
    s->driver->set_filter(s->driver->context, s->mac, s->target.bss.bssid);
    s->state = WIFI_AUTHENTICATING;
    s->tries = 0;
    send_auth(s);
}

static void connected(wifi_station_t *s)
{
    s->state = WIFI_CONNECTED;
    s->attempts = 0;
    s->handshakes = 0;
    s->last_beacon = now(s);
    notify(s, WIFI_EVENT_CONNECTED, 0);
}

void wifi_init(wifi_station_t *s, const wifi_driver_t *driver, const wifi_upper_t *upper,
               const wifi_config_t *config, const uint8_t mac[6])
{
    memset(s, 0, sizeof *s);
    s->driver = driver;
    if (upper)
        s->upper = *upper;
    s->config = config ? *config : wifi_default_config;
    memcpy(s->mac, mac, 6);
    driver->set_filter(driver->context, mac, NULL);
}

bool wifi_scan(wifi_station_t *s)
{
    if (s->state != WIFI_IDLE)
        return false;
    s->scan_only = true;
    start_scan(s);
    return true;
}

bool wifi_connect(wifi_station_t *s, const uint8_t *ssid, unsigned ssid_size, const char *pass)
{
    if (!ssid || !ssid_size || ssid_size > WIFI_SSID_MAX)
        return false;
    wifi_disconnect(s);
    memcpy(s->ssid, ssid, ssid_size);
    s->ssid_size = ssid_size;
    s->scan_only = false;
    s->attempts = s->handshakes = 0;
    if (pass && *pass) {
        if (!wifi_psk_begin(&s->kdf, pass, ssid, ssid_size))
            return false;
        s->have_pmk = true;
        s->state = WIFI_DERIVING;
        return true;
    }
    s->have_pmk = false;
    start_scan(s);
    return true;
}

void wifi_disconnect(wifi_station_t *s)
{
    if (s->state == WIFI_ASSOCIATING || s->state == WIFI_HANDSHAKE || s->state == WIFI_CONNECTED)
        deauthenticate(s, LEAVING);
    forget_keys(s);
    wifi_wipe(&s->kdf, sizeof s->kdf);
    wifi_wipe(s->supplicant.pmk, sizeof s->supplicant.pmk);
    s->have_pmk = false;
    s->state = WIFI_IDLE;
    s->driver->set_filter(s->driver->context, s->mac, NULL);
}

void wifi_tick(wifi_station_t *s)
{
    switch (s->state) {
    case WIFI_DERIVING:
        if (wifi_pbkdf2_step(&s->kdf, s->config.kdf_budget)) {
            memcpy(s->supplicant.pmk, s->kdf.out, 32);
            wifi_wipe(&s->kdf, sizeof s->kdf);
            start_scan(s);
        }
        break;
    case WIFI_SCANNING:
        if (due(s)) {
            unsigned next = next_channel(s, s->channel);
            if (next)
                dwell_on(s, next);
            else
                finish_scan(s);
        }
        break;
    case WIFI_AUTHENTICATING:
    case WIFI_ASSOCIATING:
        if (due(s)) {
            if (s->tries < s->config.tries)
                s->state == WIFI_AUTHENTICATING ? send_auth(s) : send_assoc(s);
            else
                retry(s, WIFI_EVENT_FAILED, s->state);
        }
        break;
    case WIFI_HANDSHAKE:
        if (due(s))
            handshake_failed(s, true);
        break;
    case WIFI_CONNECTED:
        if ((int32_t)(now(s) - s->last_beacon) > (int32_t)s->config.beacon_loss) {
            notify(s, WIFI_EVENT_DISCONNECTED, 0);
            s->attempts = 0;
            retry(s, WIFI_EVENT_FAILED, WIFI_CONNECTED);
        }
        break;
    case WIFI_WAITING:
        if (due(s))
            start_scan(s);
        break;
    case WIFI_IDLE:
        break;
    }
}

/* The raw RSN element of a beacon or probe response, for message 3. */
static unsigned rsn_element(const wifi_header_t *h, uint8_t out[WIFI_RSN_MAX])
{
    const uint8_t *p = h->body + 12, *end = h->body + h->size;
    while (end - p >= 2 && end - p - 2 >= p[1]) {
        if (p[0] == 48) {
            if (p[1] + 2u > WIFI_RSN_MAX)
                return 0;
            memcpy(out, p, p[1] + 2u);
            return p[1] + 2u;
        }
        p += 2 + p[1];
    }
    return 0;
}

static void remember(wifi_station_t *s, const uint8_t *frame, unsigned size, const wifi_header_t *h,
                     int rssi, unsigned channel)
{
    wifi_seen_t e;
    if (!wifi_parse_bss(frame, size, &e.bss))
        return;
    if (!e.bss.channel)
        e.bss.channel = channel;
    if (!e.bss.channel || e.bss.channel > WIFI_CHANNELS)
        return;
    /* While connecting, other networks must not push the target out. */
    if (!s->scan_only &&
        (e.bss.ssid_size != s->ssid_size || memcmp(e.bss.ssid, s->ssid, s->ssid_size)))
        return;
    e.rssi = rssi < -128 ? -128 : rssi > 0 ? 0 : rssi;
    e.rsn_size = rsn_element(h, e.rsn_element);
    if (e.bss.has_rsn && !e.rsn_size) {
        e.bss.problems |= WIFI_BAD_RSN;
        e.bss.security = WIFI_UNSUPPORTED;
    }
    unsigned slot = s->seen_count;
    for (unsigned i = 0; i < s->seen_count; ++i)
        if (!memcmp(s->seen[i].bss.bssid, e.bss.bssid, 6))
            slot = i;
    if (slot == WIFI_SCAN_MAX) {
        /* Full: replace the weakest if this one is stronger. */
        for (unsigned i = 0; i < WIFI_SCAN_MAX; ++i)
            if (slot == WIFI_SCAN_MAX ? s->seen[i].rssi < e.rssi : s->seen[i].rssi < s->seen[slot].rssi)
                slot = i;
        if (slot == WIFI_SCAN_MAX)
            return;
    } else if (slot == s->seen_count) {
        ++s->seen_count;
    }
    s->seen[slot] = e;
}

static bool from_ap(const wifi_station_t *s, const wifi_header_t *h)
{
    return !memcmp(h->a2, s->target.bss.bssid, 6) &&
           (!memcmp(h->a1, s->mac, 6) || (h->a1[0] & 1));
}

static bool send_data(wifi_station_t *s, const uint8_t *ether, unsigned size, bool clear)
{
    unsigned n = wifi_from_ether(s->frame, sizeof s->frame - WIFI_CCMP_OVERHEAD,
                                 s->target.bss.bssid, ether, size, next_sequence(s));
    if (n && !clear && s->pairwise.valid && !s->hw_pairwise)
        n = wifi_ccmp_seal(&s->pairwise, s->frame, n, sizeof s->frame);
    return transmit_frame(s, n, !clear && s->hw_pairwise);
}

static void eapol(wifi_station_t *s, const uint8_t *in, unsigned size)
{
    uint8_t *ether = s->ether;
    unsigned n = 0;
    wifi_eapol_result_t r = wifi_eapol_input(&s->supplicant, in, size, ether + 14,
                                             sizeof s->ether - 14, &n);
    if (r == WIFI_EAPOL_IGNORED)
        return;
    if (r == WIFI_EAPOL_MISMATCH) {
        deauthenticate(s, ELEMENT_MISMATCH);
        retry(s, WIFI_EVENT_FAILED, WIFI_HANDSHAKE);
        return;
    }
    memcpy(ether, s->target.bss.bssid, 6);
    memcpy(ether + 6, s->mac, 6);
    ether[12] = WIFI_EAPOL_TYPE >> 8;
    ether[13] = WIFI_EAPOL_TYPE & 255;
    /* A repeated message 3 means the AP lost message 4 and has not
     * installed the PTK yet, so it can only read message 4 in the clear. */
    bool pairwise = in[6] & WIFI_KEY_PAIRWISE;
    send_data(s, ether, 14 + n, r == WIFI_EAPOL_AGAIN && pairwise);
    const wifi_supplicant_t *p = &s->supplicant;
    switch (r) {
    case WIFI_EAPOL_REPLY:
        /* Message 1 has no MIC, so repeats may extend the wait only up
         * to the overall limit set at association. */
        if (s->state == WIFI_HANDSHAKE) {
            s->sent_m2 = true;
            arm(s, s->config.handshake);
            if ((int32_t)(s->deadline - s->limit) > 0)
                s->deadline = s->limit;
        }
        break;
    case WIFI_EAPOL_PAIRWISE:
        install(s, true, 0, p->ptk + 32, NULL);
        /* A PTK rekey usually carries the GTK in use again. */
        install_group(s, p->gtk_id, p->gtk, p->gtk_rsc);
        if (s->state == WIFI_HANDSHAKE)
            connected(s);
        break;
    case WIFI_EAPOL_GROUP:
        install_group(s, p->gtk_id, p->gtk, p->gtk_rsc);
        break;
    default:
        break;
    }
}

static void data(wifi_station_t *s, const uint8_t *frame, unsigned size, bool decrypted)
{
    if (size > sizeof s->frame)
        return;
    /* Decrypt in place in the frame buffer. An EAPOL reply is built
     * there only after its input has been copied out. */
    memcpy(s->frame, frame, size);
    wifi_header_t h;
    if (!wifi_parse_header(s->frame, size, &h))
        return;
    bool group = h.a1[0] & 1;
    /* The AP relays our own group frames back to the BSS. */
    if (group && !memcmp(h.a3, s->mac, 6))
        return;
    if (h.flags & WIFI_PROTECTED) {
        wifi_key_t *k = group ? &s->group : &s->pairwise;
        if (!k->valid || wifi_ccmp_key_id(s->frame, size) != k->id)
            return;
        size = wifi_ccmp_open(k, s->frame, size);
        if (!size || !wifi_parse_header(s->frame, size, &h))
            return;
    } else if (h.size >= 8 && !memcmp(h.body + 6, "\x88\x8e", 2) && !group) {
        /* EAPOL travels in the clear until the PTK is installed and
         * when the AP repeats message 3; its MIC protects it. */
    } else if (!(s->state == WIFI_CONNECTED &&
                 (!secure(s) || (decrypted && (group ? s->hw_group : s->hw_pairwise))))) {
        /* Plaintext data is accepted only on an open network, or when the
         * driver says the hardware decrypted it with the key in use.
         * Anyone can inject a frame with the AP's address. */
        return;
    }
    if (h.size < 8 || memcmp(h.body, "\xaa\xaa\x03\x00\x00\x00", 6))
        return;
    if (h.body[6] == 0x88 && h.body[7] == 0x8e) {
        if (secure(s) && !group && h.size - 8 <= WIFI_EAPOL_MAX) {
            uint8_t in[WIFI_EAPOL_MAX];
            memcpy(in, h.body + 8, h.size - 8);
            eapol(s, in, h.size - 8);
            wifi_wipe(in, sizeof in);
        }
        return;
    }
    if (s->state != WIFI_CONNECTED)
        return;
    unsigned n = wifi_to_ether(&h, h.body, h.size, s->ether, sizeof s->ether);
    if (n && s->upper.deliver)
        s->upper.deliver(s->upper.context, s->ether, n);
}

void wifi_receive(wifi_station_t *s, const uint8_t *frame, unsigned size, int rssi, unsigned channel,
                  bool decrypted)
{
    wifi_header_t h;
    if (s->state == WIFI_IDLE || s->state == WIFI_DERIVING || s->state == WIFI_WAITING ||
        !wifi_parse_header(frame, size, &h))
        return;
    bool ours = s->state >= WIFI_AUTHENTICATING && from_ap(s, &h);
    unsigned a = 0, b = 0, status = 0, reason = 0;
    switch (h.kind) {
    case WIFI_BEACON:
    case WIFI_PROBE_RESPONSE:
        if (s->state == WIFI_SCANNING)
            remember(s, frame, size, &h, rssi, channel);
        else if (!memcmp(h.a3, s->target.bss.bssid, 6) && !memcmp(h.a2, s->target.bss.bssid, 6))
            s->last_beacon = now(s);
        break;
    case WIFI_AUTH:
        if (s->state == WIFI_AUTHENTICATING && ours && wifi_parse_auth(&h, &a, &b, &status) &&
            a == 0 && b == 2) {
            if (status) {
                retry(s, WIFI_EVENT_FAILED, WIFI_AUTHENTICATING);
                break;
            }
            s->state = WIFI_ASSOCIATING;
            s->tries = 0;
            send_assoc(s);
        }
        break;
    case WIFI_ASSOC_RESPONSE:
        if (s->state == WIFI_ASSOCIATING && ours && wifi_parse_assoc(&h, &status, &a)) {
            if (status) {
                retry(s, WIFI_EVENT_FAILED, WIFI_ASSOCIATING);
                break;
            }
            s->aid = a;
            if (!secure(s)) {
                connected(s);
                break;
            }
            uint8_t snonce[32];
            if (!s->driver->random(s->driver->context, snonce, sizeof snonce)) {
                deauthenticate(s, LEAVING);
                retry(s, WIFI_EVENT_FAILED, WIFI_HANDSHAKE);
                break;
            }
            uint8_t pmk[32];
            memcpy(pmk, s->supplicant.pmk, 32);
            wifi_supplicant_begin(&s->supplicant, pmk, s->target.bss.bssid, s->mac,
                                  s->target.rsn_element, s->target.rsn_size, snonce);
            wifi_wipe(pmk, sizeof pmk);
            wifi_wipe(snonce, sizeof snonce);
            s->state = WIFI_HANDSHAKE;
            s->sent_m2 = false;
            s->limit = now(s) + 3u * s->config.handshake;
            arm(s, s->config.handshake);
        }
        break;
    case WIFI_DEAUTH:
    case WIFI_DISASSOC:
        if (ours && wifi_parse_reason(&h, &reason)) {
            if (s->state == WIFI_HANDSHAKE) {
                handshake_failed(s, false);
            } else if (s->state == WIFI_CONNECTED) {
                notify(s, WIFI_EVENT_DISCONNECTED, reason);
                s->attempts = 0;
                retry(s, WIFI_EVENT_FAILED, WIFI_CONNECTED);
            } else if (s->state == WIFI_AUTHENTICATING || s->state == WIFI_ASSOCIATING) {
                retry(s, WIFI_EVENT_FAILED, s->state);
            }
        }
        break;
    case WIFI_DATA:
    case WIFI_QOS_DATA:
        if ((s->state == WIFI_HANDSHAKE || s->state == WIFI_CONNECTED) && ours &&
            (h.flags & (WIFI_TO_DS | WIFI_FROM_DS)) == WIFI_FROM_DS)
            data(s, frame, size, decrypted);
        break;
    default:
        break;
    }
}

bool wifi_send(wifi_station_t *s, const uint8_t *ether, unsigned size)
{
    if (s->state != WIFI_CONNECTED || size < 14 || size > WIFI_ETHER_MAX ||
        (secure(s) && !s->pairwise.valid && !s->hw_pairwise))
        return false;
    return send_data(s, ether, size, false);
}
