/* Station state machine: scan, open system or SAE authentication,
 * association, the 4-way handshake, data and protected management frames
 * (IEEE 802.11-2020 11.1 to 11.3, 11.13, 12.4 and 12.7). Every wait has
 * a deadline; every retry has a bound. */
#include "station.h"
#include "wpa3.h"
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
    .sae_budget = 40000,
    .sae_reply = 1000,
    .tries = 3,
    .attempts = 6,
    .handshakes = 2,
    .active = false,
};

/* Reason codes, table 9-49. */
enum { LEAVING = 3, NOT_AUTHENTICATED = 6, NOT_ASSOCIATED = 7, HANDSHAKE_TIMEOUT = 15,
       ELEMENT_MISMATCH = 17 };

enum {
    TOKENS_MAX = 3,         /* anti-clogging tokens in one attempt */
    DRAWS_MAX = 4,          /* attempts at a usable pair of SAE secrets */
    QUERY_INTERVAL = 201,   /* ms between SA Queries */
    QUERY_LIMIT = 1000,     /* ms without an answer before the link is lost */
};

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

static bool with_sae(const wifi_station_t *s)
{
    return s->target.bss.security == WIFI_WPA3_SAE;
}

static bool secure(const wifi_station_t *s)
{
    return s->target.bss.security == WIFI_WPA2_PSK || with_sae(s);
}

/* We require management frame protection with SAE, so an association with
 * SAE always has it, from the moment the keys are installed. */
static bool protected(const wifi_station_t *s)
{
    return s->state == WIFI_CONNECTED && with_sae(s);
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
    wifi_wipe(&s->supplicant, sizeof s->supplicant);
    wifi_wipe(&s->sae, sizeof s->sae);
    s->queries = 0;
}

/* A management frame in s->frame, encrypted where it has to be. */
static bool transmit_management(wifi_station_t *s, unsigned size)
{
    bool clear = !protected(s);
    if (size && !clear && !s->hw_pairwise)
        size = wifi_ccmp_seal(&s->pairwise, s->frame, size, sizeof s->frame);
    return transmit_frame(s, size, !clear && s->hw_pairwise);
}

static void deauthenticate(wifi_station_t *s, unsigned reason)
{
    transmit_management(s, wifi_build_deauth(s->frame, sizeof s->frame, s->mac, s->target.bss.bssid,
                                             reason, next_sequence(s)));
}

/* Nothing that opens a network stays behind. */
static void rest(wifi_station_t *s)
{
    forget_keys(s);
    wifi_wipe(s->password, sizeof s->password);
    wifi_wipe(s->psk, sizeof s->psk);
    s->have_pmk = false;
    s->state = WIFI_IDLE;
    s->driver->set_filter(s->driver->context, s->mac, NULL);
}

static void stop(wifi_station_t *s, wifi_event_t event, unsigned detail)
{
    rest(s);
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

/* The access point refused what only the password decides. Once may be an
 * accident. */
static void refused(wifi_station_t *s, wifi_state_t where)
{
    if (++s->handshakes >= s->config.handshakes)
        stop(s, WIFI_EVENT_WRONG_PASSWORD, 0);
    else
        retry(s, WIFI_EVENT_FAILED, where);
}

/* The connection has ended. */
static void lost(wifi_station_t *s, unsigned reason)
{
    if (with_sae(s)) {
        stop(s, WIFI_EVENT_DISCONNECTED, reason);
        return;
    }
    notify(s, WIFI_EVENT_DISCONNECTED, reason);
    s->attempts = 0;
    retry(s, WIFI_EVENT_FAILED, WIFI_CONNECTED);
}

static void handshake_failed(wifi_station_t *s, bool tell_ap)
{
    if (tell_ap)
        deauthenticate(s, HANDSHAKE_TIMEOUT);
    /* Without message 3 after message 2, the AP rejected our MIC: almost
     * always a wrong passphrase. Give up early instead of being blocked.
     * After SAE both sides have proven the passphrase already. */
    if (s->sent_m2 && !with_sae(s))
        refused(s, WIFI_HANDSHAKE);
    else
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
                                 with_sae(s) ? s->sae.pmkid : NULL, next_sequence(s)));
    arm(s, s->config.reply);
}

/* Group, token and commit, or with hash-to-element group, commit and the
 * token in an element (9.3.3.11, 9.4.2.246). */
static void send_commit(wifi_station_t *s)
{
    const wifi_sae_t *e = &s->sae;
    uint8_t *body = s->frame + WIFI_HEADER + 6;
    unsigned at = 0;
    body[at++] = WIFI_SAE_GROUP;
    body[at++] = 0;
    if (!e->h2e) {
        memcpy(body + at, e->token, e->token_size);
        at += e->token_size;
    }
    memcpy(body + at, e->own, WIFI_SAE_COMMIT);
    at += WIFI_SAE_COMMIT;
    if (e->h2e && e->token_size) {
        body[at++] = 255;
        body[at++] = e->token_size + 1;
        body[at++] = 93;
        memcpy(body + at, e->token, e->token_size);
        at += e->token_size;
    }
    ++s->tries;
    transmit(s, wifi_build_sae(s->frame, sizeof s->frame, s->mac, s->target.bss.bssid, 1,
                               e->h2e ? WIFI_STATUS_H2E : 0, body, at, next_sequence(s)));
    arm(s, s->config.sae_reply);
}

static void send_confirm(wifi_station_t *s)
{
    uint8_t *body = s->frame + WIFI_HEADER + 6;
    wifi_sae_confirm(&s->sae, body);
    ++s->tries;
    transmit(s, wifi_build_sae(s->frame, sizeof s->frame, s->mac, s->target.bss.bssid, 2, 0, body,
                               WIFI_SAE_CONFIRM, next_sequence(s)));
    arm(s, s->config.sae_reply);
}

static void begin_sae(wifi_station_t *s)
{
    uint8_t seed[64];
    bool ok = false;
    for (unsigned i = 0; i < DRAWS_MAX && !ok; ++i)
        ok = s->driver->random(s->driver->context, seed, sizeof seed) &&
             wifi_sae_begin(&s->sae, s->password, s->ssid, s->ssid_size, s->mac,
                            s->target.bss.bssid, s->target.bss.h2e || s->target.bss.h2e_only, seed);
    wifi_wipe(seed, sizeof seed);
    s->state = WIFI_SAE;
    s->tokens = 0;
    if (!ok)
        retry(s, WIFI_EVENT_FAILED, WIFI_SAE);
}

static void sae_tick(wifi_station_t *s)
{
    wifi_sae_t *e = &s->sae;
    if (e->stage != WIFI_SAE_COMMITTED && e->stage != WIFI_SAE_CONFIRMED) {
        if (!wifi_sae_step(e, s->config.sae_budget))
            return;
        s->tries = 0;
        if (e->stage == WIFI_SAE_COMMITTED) {
            send_commit(s);
        } else if (e->stage == WIFI_SAE_CONFIRMED) {
            s->limit = now(s);
            send_confirm(s);
        } else {
            retry(s, WIFI_EVENT_FAILED, WIFI_SAE);
        }
        return;
    }
    if (!due(s))
        return;
    if (s->tries < s->config.tries) {
        e->stage == WIFI_SAE_COMMITTED ? send_commit(s) : send_confirm(s);
    } else if (e->stage == WIFI_SAE_CONFIRMED && (int32_t)(s->last_beacon - s->limit) > 0) {
        /* It answered our commit and is still there, but does not take our
         * confirm: some access points say nothing to a wrong password. */
        refused(s, WIFI_SAE);
    } else {
        retry(s, WIFI_EVENT_FAILED, WIFI_SAE);
    }
}

/* The token of status 76: the rest of the body, or an element of it. */
static void take_token(wifi_station_t *s, const uint8_t *p, unsigned size)
{
    wifi_sae_t *e = &s->sae;
    if (e->h2e) {
        if (size < 3 || p[0] != 255 || p[1] < 1 || p[1] > size - 2 || p[2] != 93)
            return;
        size = p[1] - 1;
        p += 3;
    }
    if (!size || size > WIFI_SAE_TOKEN_MAX || s->tokens == TOKENS_MAX)
        return;
    ++s->tokens;
    memcpy(e->token, p, size);
    e->token_size = size;
    s->tries = 0;
    send_commit(s);
}

/* An SAE frame of the access point. None has a signature except a genuine
 * confirm, so a frame that does not fit is dropped and the wait goes on. */
static void sae_receive(wifi_station_t *s, const wifi_header_t *h)
{
    wifi_sae_t *e = &s->sae;
    unsigned algorithm, transaction, status;
    if ((e->stage != WIFI_SAE_COMMITTED && e->stage != WIFI_SAE_CONFIRMED) ||
        !wifi_parse_auth(h, &algorithm, &transaction, &status) || algorithm != 3)
        return;
    const uint8_t *p = h->body + 6;
    unsigned size = h->size - 6, commit = e->h2e ? WIFI_STATUS_H2E : 0;
    if (e->stage == WIFI_SAE_COMMITTED && (status == WIFI_STATUS_ALGORITHM ||
                                           (transaction == 1 && status == WIFI_STATUS_GROUP))) {
        /* It announces SAE but does not have group 19, or no SAE at all. */
        retry(s, WIFI_EVENT_UNSUPPORTED, WIFI_WPA3);
        return;
    }
    if (transaction == 1 && (status == commit || status == WIFI_STATUS_TOKEN)) {
        if (size < 2 || p[0] != WIFI_SAE_GROUP || p[1])
            return;
        p += 2;
        size -= 2;
        if (status == WIFI_STATUS_TOKEN) {
            if (e->stage == WIFI_SAE_COMMITTED)
                take_token(s, p, size);
            return;
        }
        if (size < WIFI_SAE_COMMIT)
            return;
        /* We never offer a group that could be rejected (element 92). */
        if (e->h2e && size >= WIFI_SAE_COMMIT + 3 && p[WIFI_SAE_COMMIT] == 255 &&
            p[WIFI_SAE_COMMIT + 2] == 92)
            return;
        if (e->stage == WIFI_SAE_COMMITTED)
            wifi_sae_peer(e, p);
        else if (!memcmp(p, e->peer, WIFI_SAE_COMMIT) && s->tries < s->config.tries)
            send_confirm(s); /* It has not seen our confirm. */
        return;
    }
    if (e->stage == WIFI_SAE_CONFIRMED && transaction == 2) {
        if (status == WIFI_STATUS_CHALLENGE) {
            refused(s, WIFI_SAE);
        } else if (status) {
            retry(s, WIFI_EVENT_FAILED, WIFI_SAE);
        } else if (size >= WIFI_SAE_CONFIRM && wifi_sae_verify(e, p)) {
            s->state = WIFI_ASSOCIATING;
            s->tries = 0;
            send_assoc(s);
        }
    } else if (e->stage == WIFI_SAE_COMMITTED && status && status != WIFI_STATUS_H2E) {
        retry(s, WIFI_EVENT_FAILED, WIFI_SAE);
    }
}

static int8_t in_range(int rssi)
{
    return rssi < -127 ? -127 : rssi > 0 ? 0 : rssi;
}

/* A quarter of the way to each beacon, so that an odd one does little, and
 * at least 1 dB, so that it arrives. */
static void follow(wifi_station_t *s, int rssi)
{
    int away = in_range(rssi) - s->signal, step = away / 4;
    s->signal += step ? step : (away > 0) - (away < 0);
}

static void finish_scan(wifi_station_t *s)
{
    if (s->scan_only) {
        s->state = WIFI_IDLE;
        notify(s, WIFI_EVENT_SCAN_DONE, s->seen_count);
        return;
    }
    int best = -1, best_rank = 0;
    unsigned problems = 0;
    bool mismatch = false;
    for (unsigned i = 0; i < s->seen_count; ++i) {
        const wifi_seen_t *e = &s->seen[i];
        if (e->bss.ssid_size != s->ssid_size || memcmp(e->bss.ssid, s->ssid, s->ssid_size))
            continue;
        bool sae = s->have_pmk && e->bss.security == WIFI_WPA3_SAE;
        if (!sae && e->bss.security != (s->have_pmk ? WIFI_WPA2_PSK : WIFI_OPEN)) {
            problems |= e->bss.problems;
            mismatch = true;
            continue;
        }
        /* Joined with WPA2 once, the passphrase is gone. */
        if (sae && !s->password[0])
            continue;
        /* SAE before PSK at any strength: a WPA2 copy of the network would
         * let its owner guess the passphrase offline. */
        int rank = e->rssi + (sae ? 1000 : 0);
        if (best < 0 || rank > best_rank) {
            best = i;
            best_rank = rank;
        }
    }
    if (best < 0) {
        if (mismatch)
            stop(s, WIFI_EVENT_UNSUPPORTED, problems);
        else
            retry(s, WIFI_EVENT_NOT_FOUND, 0);
        return;
    }
    s->target = s->seen[best];
    s->signal = in_range(s->target.rssi);
    tune(s, s->target.bss.channel);
    s->driver->set_filter(s->driver->context, s->mac, s->target.bss.bssid);
    if (with_sae(s)) {
        begin_sae(s);
        return;
    }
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
    wifi_wipe(s->password, sizeof s->password);
    if (with_sae(s))
        wifi_wipe(s->psk, sizeof s->psk);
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
        /* wifi_psk_begin has checked its length. */
        memcpy(s->password, pass, strlen(pass));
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
    wifi_wipe(s->ether, sizeof s->ether);
    rest(s);
}

/* SA Query (11.13): is the access point that says we are not associated
 * the one that has our keys? */
static void send_query(wifi_station_t *s, unsigned action, unsigned id)
{
    transmit_management(s, wifi_build_sa_query(s->frame, sizeof s->frame, s->mac,
                                               s->target.bss.bssid, action, id, next_sequence(s)));
}

static void ask(wifi_station_t *s)
{
    send_query(s, WIFI_SA_QUERY_REQUEST, (uint16_t)(s->query + s->queries++));
    arm(s, QUERY_INTERVAL);
}

static void query_tick(wifi_station_t *s)
{
    if ((int32_t)(now(s) - s->limit) >= 0)
        lost(s, 0);
    else if (due(s))
        ask(s);
}

static void doubt(wifi_station_t *s)
{
    uint8_t id[2] = {0};
    if (s->queries)
        return;
    s->driver->random(s->driver->context, id, sizeof id);
    s->query = id[0] | id[1] << 8;
    s->limit = now(s) + QUERY_LIMIT;
    ask(s);
}

void wifi_tick(wifi_station_t *s)
{
    switch (s->state) {
    case WIFI_DERIVING:
        if (wifi_pbkdf2_step(&s->kdf, s->config.kdf_budget)) {
            memcpy(s->psk, s->kdf.out, 32);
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
    case WIFI_SAE:
        sae_tick(s);
        break;
    case WIFI_HANDSHAKE:
        if (due(s))
            handshake_failed(s, true);
        break;
    case WIFI_CONNECTED:
        if ((int32_t)(now(s) - s->last_beacon) > (int32_t)s->config.beacon_loss)
            lost(s, 0);
        else if (s->queries)
            query_tick(s);
        break;
    case WIFI_WAITING:
        if (due(s))
            start_scan(s);
        break;
    case WIFI_IDLE:
        break;
    }
}

/* A raw element of a beacon or probe response, for message 3. Zero if it
 * is not there, `room` + 1 if it does not fit. */
static unsigned element(const wifi_header_t *h, unsigned id, uint8_t *out, unsigned room)
{
    const uint8_t *p = h->body + 12, *end = h->body + h->size;
    while (end - p >= 2 && end - p - 2 >= p[1]) {
        if (p[0] == id) {
            if (p[1] + 2u > room)
                return room + 1;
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
    unsigned rsn = element(h, 48, e.rsn_element, WIFI_RSN_MAX), rsnx = 0;
    if (rsn <= WIFI_RSN_MAX && e.bss.security == WIFI_WPA3_SAE)
        rsnx = element(h, 244, e.rsn_element + rsn, WIFI_RSN_MAX - rsn);
    e.rsn_size = rsn;
    e.rsnx_size = rsnx;
    if (rsn + rsnx > WIFI_RSN_MAX) {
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
        if (protected(s))
            lost(s, 0);
        else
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

/* Whether a robust management frame comes from the holder of our keys.
 * Leaves the plaintext frame parsed in `h`. */
static bool genuine(wifi_station_t *s, const uint8_t *frame, unsigned size, wifi_header_t *h,
                    bool decrypted)
{
    const wifi_supplicant_t *p = &s->supplicant;
    if (h->a1[0] & 1)
        return p->igtk_valid && wifi_bip_open(p->igtk, p->igtk_id, &s->supplicant.ipn, frame, size);
    if (!(h->flags & WIFI_PROTECTED))
        return decrypted && s->hw_pairwise;
    if (size > sizeof s->frame)
        return false;
    memcpy(s->frame, frame, size);
    size = wifi_ccmp_open(&s->pairwise, s->frame, size);
    return size && wifi_parse_header(s->frame, size, h);
}

static void goodbye(wifi_station_t *s, unsigned reason)
{
    if (s->state == WIFI_HANDSHAKE)
        handshake_failed(s, false);
    else if (s->state == WIFI_CONNECTED)
        lost(s, reason);
    else if (s->state == WIFI_AUTHENTICATING || s->state == WIFI_ASSOCIATING ||
             s->state == WIFI_SAE)
        retry(s, WIFI_EVENT_FAILED, s->state);
}

static void action(wifi_station_t *s, const wifi_header_t *h)
{
    if (h->size < 4 || (h->a1[0] & 1) || h->body[0] != WIFI_CATEGORY_SA_QUERY)
        return;
    uint16_t id = h->body[2] | h->body[3] << 8;
    if (h->body[1] == WIFI_SA_QUERY_REQUEST)
        send_query(s, WIFI_SA_QUERY_RESPONSE, id);
    else if (h->body[1] == WIFI_SA_QUERY_RESPONSE && (uint16_t)(id - s->query) < s->queries)
        s->queries = 0;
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
        else if (!memcmp(h.a3, s->target.bss.bssid, 6) && !memcmp(h.a2, s->target.bss.bssid, 6)) {
            s->last_beacon = now(s);
            follow(s, rssi);
        }
        break;
    case WIFI_AUTH:
        if (s->state == WIFI_SAE && ours)
            sae_receive(s, &h);
        else if (s->state == WIFI_AUTHENTICATING && ours &&
                 wifi_parse_auth(&h, &a, &b, &status) && a == 0 && b == 2) {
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
            const wifi_seen_t *t = &s->target;
            bool sae = with_sae(s), ok = true;
            wifi_supplicant_begin(&s->supplicant, sae ? s->sae.pmk : s->psk, t->bss.bssid, s->mac,
                                  t->rsn_element, t->rsn_size, snonce);
            if (sae)
                ok = wifi_supplicant_sae(&s->supplicant, s->sae.pmkid, s->sae.h2e,
                                         t->rsn_element + t->rsn_size, t->rsnx_size);
            wifi_wipe(&s->sae, sizeof s->sae);
            wifi_wipe(snonce, sizeof snonce);
            if (!ok) {
                deauthenticate(s, LEAVING);
                retry(s, WIFI_EVENT_FAILED, WIFI_HANDSHAKE);
                break;
            }
            s->state = WIFI_HANDSHAKE;
            s->sent_m2 = false;
            s->limit = now(s) + 3u * s->config.handshake;
            arm(s, s->config.handshake);
        }
        break;
    case WIFI_DEAUTH:
    case WIFI_DISASSOC:
        if (!ours)
            break;
        if (protected(s)) {
            bool plain = !(h.flags & WIFI_PROTECTED) && !(h.a1[0] & 1);
            if (!genuine(s, frame, size, &h, decrypted)) {
                /* Anyone can send this. If the access point has lost our
                 * keys, it can only say so in the clear: ask it. */
                if (plain && wifi_parse_reason(&h, &reason) &&
                    (reason == NOT_AUTHENTICATED || reason == NOT_ASSOCIATED))
                    doubt(s);
                break;
            }
        }
        if (wifi_parse_reason(&h, &reason))
            goodbye(s, reason);
        break;
    case WIFI_ACTION:
        if (ours && protected(s) && genuine(s, frame, size, &h, decrypted))
            action(s, &h);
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
