/* The library that vendor/station.c and vendor/network.c start, search, join,
 * send and stop: vendor_wpa_library.c, which has the connection and the frames,
 * in a task of the priority that Espressif gives it, with what that one leaves
 * out. The searches go channel by channel, and a frame that comes on another
 * one is lost. Received data lie in buffers that somebody has to give back.
 *
 * As in the library, a call from another task waits until this one has done it,
 * and events are told in this one. The numbers are those of the configuration
 * in station.c and of ESP-IDF's documentation. */
#include "vendor_model.h"
#include "vendor_host.h"

/* These are here instead, some of them with the types of vendor/wifi_abi.h. */
#define esp_wifi_connect_internal plain_connect
#define esp_wifi_disconnect_internal plain_disconnect
#define esp_wifi_set_config plain_set_config
#define esp_wifi_internal_tx plain_tx
#define esp_wifi_get_max_tx_power plain_power
#define esp_wifi_init_internal their_init
#define esp_wifi_set_country their_country
#define esp_wifi_scan_start their_scan
#define esp_wifi_scan_get_ap_record their_record
#include "vendor_wpa_library.c"
#undef esp_wifi_connect_internal
#undef esp_wifi_disconnect_internal
#undef esp_wifi_set_config
#undef esp_wifi_internal_tx
#undef esp_wifi_get_max_tx_power
#undef esp_wifi_init_internal
#undef esp_wifi_set_country
#undef esp_wifi_scan_start
#undef esp_wifi_scan_get_ap_record
#include "../vendor/osi.h"
#include "../vendor/power.h"

enum {
    CHANNELS = 13, HOME = 30 * 1000, BEACONS = 6000 * 1000, /* us */
    RECEIVE = 6, TRANSMIT = 6, FOUND = 64, TURN = 5,
    NOT_NOW = 0x3006, NOT_JOINED = 0x300f, GONE = 0x300f,   /* ESP_ERR_WIFI_STATE, _NOT_CONNECT */
};

typedef struct {
    int (*fn)(void *arg);
    void *arg;
    unsigned point;
    int result;
    vk_queue_t *done;
} call_t;

/* As they lie in the library's heap. The address that goes back is not that of
 * the frame. */
typedef struct buffer {
    struct buffer *next;
    uint8_t data[];
} buffer_t;
typedef struct outgoing {
    struct outgoing *next;
    uint16_t size;
    uint8_t data[];
} outgoing_t;

typedef struct {
    uint8_t bssid[6], channel, element[ELEMENTS];
    size_t size;
    int8_t rssi;
    bool privacy;
} found_t;

static struct {
    void *work, *ended;                 /* queues */
    vk_task_t *task;
    void *dma[3];
    bool on, stop;
    int (*receive)(void *data, uint16_t size, void *buffer);
    buffer_t *held;
    outgoing_t *first;
    unsigned holds, waiting;
    unsigned channel;
    int8_t rssi;
    uint64_t beacon;                    /* when the last one came */
} m;
static struct {
    enum { REST, LOOKS, JOINS } what;
    uint8_t list[CHANNELS], at, most;
    bool ask, home, first;              /* first: the first network that fits will do */
    uint32_t dwell;                     /* us */
    uint64_t until;
    found_t *found[FOUND];
    unsigned count;
} scan;

/* ---- Calls from other tasks */

static int in_task(unsigned point, int (*fn)(void *), void *arg)
{
    call_t c = {.fn = fn, .arg = arg, .point = point}, *p = &c;
    if (!m.task)
        return ESP_FAIL;
    if (vk_task_self() == m.task)
        return model_trouble(point) ? ESP_FAIL : fn(arg);
    c.done = vo_osi.wifi_thread_semphr_get();
    vo_osi.queue_send(m.work, &p, VK_FOREVER);
    vo_osi.semphr_take(c.done, VK_FOREVER);
    return c.result;
}

void library_interrupt(void *unused)
{
    (void)unused;
    call_t *nothing = NULL;
    if (m.work)
        vo_osi.queue_send_from_isr(m.work, &nothing, NULL);
}

/* ---- The air */

static void tune(unsigned channel)
{
    m.channel = channel;
    model_tunes(channel);
}

static unsigned channel_of(const network_t *n)
{
    const uint8_t *e = element(n, WLAN_EID_DS_PARAMS);
    return e && e[1] == 1 ? e[2] : 6;
}

void library_sent(const uint8_t *frame, size_t size)
{
    unsigned back = m.channel;
    if ((frame[0] == AUTH && model_trouble(AT_AUTH)) || (frame[0] == ASSOC && model_trouble(AT_ASSOC)))
        return;
    if (network && channel_of(network) != back)
        tune(channel_of(network));
    model_sends(frame, size);
    if (scan.what == LOOKS && !scan.home)
        tune(back);
}

void library_key(bool two, unsigned alg, unsigned id, const uint8_t *key, size_t size, const uint8_t *seq)
{
    (void)two, (void)alg, (void)id, (void)key, (void)size, (void)seq;
    model_trouble(AT_KEY);
}

/* Silent until it is asked to say something, as the library is. */
static int log_level;
int esp_wifi_internal_set_log_level(int level);
int esp_wifi_internal_set_log_level(int level)
{
    log_level = level;
    return ESP_OK;
}

static void says(unsigned level, const char *format, ...)
{
    va_list args;
    if ((int)level > log_level)
        return;
    vo_osi.log_write(level, "wifi", "%c (%d) %s:", 'I', vo_osi.log_timestamp(), "wifi");
    va_start(args, format);
    vo_osi.log_writev(level, "wifi", format, args);
    va_end(args);
    vo_osi.log_write(level, "wifi", "\n");
}

void library_state(const char *from, const char *to, unsigned code)
{
    says(3, "new:<%d,0>, old:<1,0>, ap:<255,255>, sta:<%d,0>, prof:%d", m.channel, m.channel, 1);
    says(3, "state: %s -> %s (0x%x)", from, to, code);
}

void library_event(int32_t id, const void *data, size_t size)
{
    if (id == WIFI_EVENT_STA_DISCONNECTED && model_unsaid) {
        model_unsaid = false;
        return;
    }
    if (id == WIFI_EVENT_STA_CONNECTED) {
        model_trouble(AT_JOINED);
        ++model_counts.joins;
        says(3, "connected with %s, aid = %d, channel %d, bssid = %02x:%02x:%02x:%02x:%02x:%02x", (const char *)ssid.ssid, 1,
             m.channel, network->bssid[0], network->bssid[1], network->bssid[2], network->bssid[3], network->bssid[4],
             network->bssid[5]);
    }
    vo_osi.event_post("WIFI_EVENT", id, (void *)(uintptr_t)data, size, VK_FOREVER);
}

void library_delivered(const uint8_t *ether, size_t size)
{
    if (model_trouble(AT_RECEIVE) || !m.receive)
        return;
    buffer_t *b = m.holds < RECEIVE ? vo_osi.wifi_malloc(sizeof *b + size) : NULL;
    if (!b) {
        ++model_counts.no_buffer;
        return;
    }
    memcpy(b->data, ether, size);
    b->next = m.held;
    m.held = b;
    ++model_counts.delivered;
    if (++m.holds > model_counts.most_held)
        model_counts.most_held = m.holds;
    m.receive(b->data, (uint16_t)size, b);
}

void esp_wifi_internal_free_rx_buffer(void *buffer);
void esp_wifi_internal_free_rx_buffer(void *buffer)
{
    model_trouble(AT_FREE);
    for (buffer_t **p = &m.held; *p; p = &(*p)->next)
        if (*p == buffer) {
            *p = (*p)->next;
            --m.holds;
            ++model_counts.freed;
            vo_osi.free(buffer);
            return;
        }
    model_wrong("a received frame was given back twice");
}

/* ---- Searching */

static void probe(void)
{
    uint8_t f[24 + 2 + 32 + 6];
    /* With the channels of station.c, which are set by hand, on 12 and 13 too. */
    if (!scan.ask)
        return;
    memset(f, 0, 24);
    f[0] = 0x40;
    memset(f + 4, 0xff, 6);
    memcpy(f + 10, own, 6);
    memset(f + 16, 0xff, 6);
    size_t size = scan.what == JOINS ? (size_t)ssid.len : 0;
    f[25] = (uint8_t)size;
    f[24] = 0;
    memcpy(f + 26, ssid.ssid, size);
    memcpy(f + 26 + size, "\1\4\x82\x84\x8b\x96", 6);
    model_sends(f, 32 + size);
}

static void scan_forget(void)
{
    while (scan.count)
        vo_osi.free(scan.found[--scan.count]);
}

static void scan_begin(int what, unsigned first, bool one, bool ask, uint32_t ms)
{
    scan_forget();
    scan.what = what;
    scan.first = one;
    scan.ask = ask;
    scan.dwell = ms * 1000;
    scan.at = 0;
    scan.home = false;
    unsigned n = 0;
    if (first)
        scan.list[n++] = (uint8_t)first;
    for (unsigned c = 1; c <= CHANNELS; ++c)
        if (c != first)
            scan.list[n++] = (uint8_t)c;
    tune(scan.list[0]);
    scan.until = vk_now() + scan.dwell;
    probe();
}

static void scan_over(int status)
{
    wifi_event_sta_scan_done_t e = {.status = (uint32_t)status, .number = (uint8_t)scan.count};
    bool looked = scan.what == LOOKS;
    scan.what = REST;
    if (network)
        tune(channel_of(network));
    if (looked)
        library_event(WIFI_EVENT_SCAN_DONE, &e, sizeof e);
    else
        deadline = vk_now();                    /* library_run() chooses */
}

static bool one_fits(void)
{
    for (network_t *n = networks; n < networks + NETWORKS; ++n)
        if (n->heard && fits(n))
            return true;
    return false;
}

static void scan_step(void)
{
    if (!scan.what || vk_now() < scan.until || model_trouble(AT_SCANNING))
        return;
    if (scan.home) {
        scan.home = false;
    } else if (++scan.at == CHANNELS || (scan.what == JOINS && scan.first && one_fits())) {
        scan_over(0);
        return;
    } else if (scan.what == LOOKS && state == JOINED) {
        scan.home = true;
        scan.until = vk_now() + HOME;
        tune(channel_of(network));
        return;
    }
    tune(scan.list[scan.at]);
    scan.until = vk_now() + scan.dwell;
    probe();
}

static void record(const model_frame_t *f)
{
    if (f->size < 36 || f->size - 36 > ELEMENTS)
        return;
    found_t *n = NULL;
    for (unsigned i = 0; i < scan.count; ++i)
        if (!memcmp(scan.found[i]->bssid, f->data + 16, 6))
            n = scan.found[i];
    if (!n) {
        if (scan.count == scan.most || !(n = vo_osi.wifi_zalloc(sizeof *n)))
            return;
        n->rssi = -128;
        scan.found[scan.count++] = n;
    }
    if (f->rssi < n->rssi)
        return;
    n->rssi = (int8_t)f->rssi;
    n->channel = (uint8_t)f->channel;
    memcpy(n->bssid, f->data + 16, 6);
    n->size = f->size - 36;
    memcpy(n->element, f->data + 36, n->size);
    n->privacy = f->data[34] & 0x10;
}

static const uint8_t *found_element(const found_t *n, uint8_t id, const char *vendor)
{
    for (size_t i = 0; i + 2 <= n->size && i + 2 + n->element[i + 1] <= n->size; i += 2u + n->element[i + 1])
        if (n->element[i] == id && (!vendor || (n->element[i + 1] >= 4 && !memcmp(n->element + i + 2, vendor, 4))))
            return n->element + i;
    return NULL;
}

/* As wifi_ap_record_t has it. */
static int take_record(void *arg)
{
    wa_ap_t *to = arg;
    unsigned best = 0;
    for (unsigned i = 1; i < scan.count; ++i)
        if (scan.found[i]->rssi > scan.found[best]->rssi)
            best = i;
    if (!scan.count)
        return ESP_FAIL;
    found_t *n = scan.found[best];
    scan.found[best] = scan.found[--scan.count];
    memset(to, 0, sizeof *to);
    memcpy(to->bssid, n->bssid, 6);
    to->channel = n->channel;
    to->rssi = n->rssi;
    const uint8_t *e = found_element(n, WLAN_EID_SSID, NULL);
    if (e && e[1] <= 32)
        memcpy(to->ssid, e + 2, e[1]);
    e = found_element(n, WLAN_EID_DS_PARAMS, NULL);
    if (e && e[1] == 1)
        to->channel = e[2];
    e = found_element(n, WLAN_EID_COUNTRY, NULL);
    if (e && e[1] >= 2)
        memcpy(to->country, e + 2, 2);
    const uint8_t *rsn = found_element(n, WLAN_EID_RSN, NULL), *wpa = found_element(n, 221, "\0\x50\xf2\1");
    wifi_wpa_ie_t ie = {0};
    to->auth = n->privacy ? WIFI_AUTH_WEP : WIFI_AUTH_OPEN;
    if (wpa)
        to->auth = WIFI_AUTH_WPA_PSK;
    if (rsn && !hooks->wpa_parse_wpa_ie(rsn, rsn[1] + 2u, &ie)) {
        bool psk = ie.key_mgmt & (WPA_KEY_MGMT_PSK | WPA_KEY_MGMT_PSK_SHA256 | WPA_KEY_MGMT_FT_PSK);
        bool sae = ie.key_mgmt & (WPA_KEY_MGMT_SAE | WPA_KEY_MGMT_FT_SAE);
        to->auth = sae ? psk ? WIFI_AUTH_WPA2_WPA3_PSK : WIFI_AUTH_WPA3_PSK
                 : !psk ? WIFI_AUTH_ENTERPRISE : wpa ? WIFI_AUTH_WPA_WPA2_PSK : WIFI_AUTH_WPA2_PSK;
        to->pairwise = (uint32_t)ie.pairwise_cipher;
        to->group = (uint32_t)ie.group_cipher;
    }
    vo_osi.free(n);
    return ESP_OK;
}

/* ---- The task */

static void frames(void)
{
    for (const model_frame_t *f; (f = model_hears());) {
        if (!m.on || f->channel != m.channel || f->size < 24)
            continue;
        bool beacon = f->data[0] == BEACON || f->data[0] == PROBE;
        if (network && !memcmp(f->data + 16, network->bssid, 6)) {
            m.rssi = (int8_t)f->rssi;
            if (beacon)
                m.beacon = vk_now();
        }
        if (scan.what == LOOKS && !scan.home && beacon)
            record(f);
        /* As large as it is, so that reading on is seen. */
        uint8_t *copy = malloc(f->size);
        memcpy(copy, f->data, f->size);
        library_receive(copy, f->size, (int8_t)f->rssi);
        free(copy);
    }
}

static void flush(void)
{
    while (m.first && !model_jam && (scan.what != LOOKS || scan.home)) {
        outgoing_t *o = m.first;
        m.first = o->next;
        --m.waiting;
        if (state == JOINED)
            plain_tx(WIFI_IF_STA, o->data, o->size);
        vo_osi.free(o);
    }
}

static void library_task(void *unused)
{
    (void)unused;
    while (!m.stop) {
        call_t *c = NULL;
        bool rests = state <= IDLE && !scan.what && !m.first;
        vo_osi.queue_recv(m.work, &c, rests ? VK_FOREVER : TURN);
        if (!model_supplied())
            model_wrong("the library runs without its supply");
        if (c) {
            c->result = model_trouble(c->point) ? ESP_FAIL : c->fn(c->arg);
            vo_osi.semphr_give(c->done);
        }
        frames();
        if (m.on) {
            library_run();
            scan_step();
            library_run();
        }
        if (state != JOINED)
            m.beacon = vk_now();
        else if (vk_now() - m.beacon > BEACONS)
            finish(WIFI_REASON_BEACON_TIMEOUT);
        flush();
    }
    vo_osi.semphr_give(m.ended);
    vo_osi.task_delete(NULL);
}

/* ---- What vendor/station.c calls */

int esp_wifi_init_internal(const wa_init_t *config_);
int esp_wifi_init_internal(const wa_init_t *c)
{
    if (model_trouble(AT_INIT))
        return ESP_ERR_NO_MEM;
    if (c->magic != WA_INIT_MAGIC || c->osi != &vo_osi || c->osi->magic != WA_OSI_MAGIC || c->features != WA_FEATURE_WPA3)
        model_wrong("the library's configuration");
    if (m.task || state != OFF)
        model_wrong("the library is started twice, or finds the data of its last run");
    m.work = vo_osi.queue_create(32, sizeof(call_t *));
    m.ended = vo_osi.semphr_create(1, 0);
    bool ok = m.work && m.ended;
    for (unsigned i = 0; i < 3; ++i)
        ok = (m.dma[i] = vo_osi.malloc_internal(1600)) && ok;
    ok = ok && vo_osi.task_create_pinned_to_core((void *)(uintptr_t)library_task, "wifi", (uint32_t)c->stack, NULL, 23,
                                                 &m.task, 0);
    ++model_counts.starts;
    return ok ? ESP_OK : ESP_ERR_NO_MEM;
}

static int nothing(void *unused) { (void)unused; m.stop = true; return ESP_OK; }

int esp_wifi_deinit_internal(void);
int esp_wifi_deinit_internal(void)
{
    if (m.on)
        return NOT_NOW;
    if (m.holds)
        model_wrong("the library ends while CPU0 still reads its frames");
    if (m.task) {
        int error = in_task(AT_DEINIT, nothing, NULL);
        if (error)
            return error;
        vo_osi.semphr_take(m.ended, VK_FOREVER);
        m.task = NULL;
    }
    scan_forget();
    while (m.first) {
        outgoing_t *o = m.first;
        m.first = o->next;
        vo_osi.free(o);
    }
    for (unsigned i = 0; i < 3; ++i)
        vo_osi.free(m.dma[i]);
    vo_osi.queue_delete(m.work);
    vo_osi.semphr_delete(m.ended);
    memset(&m, 0, sizeof m);
    return ESP_OK;
}

int esp_wifi_set_country(const wa_country_t *c);
int esp_wifi_set_country(const wa_country_t *c)
{
    return c->n == CHANNELS && c->manual == 1 && c->most_dbm == VENDOR_DBM ? ESP_OK : ESP_FAIL;
}
esp_err_t esp_wifi_set_storage(wifi_storage_t where) { return where == WIFI_STORAGE_RAM ? ESP_OK : ESP_FAIL; }
esp_err_t esp_wifi_set_mode(wifi_mode_t mode)
{
    return model_trouble(AT_MODE) || mode != WIFI_MODE_STA ? ESP_FAIL : ESP_OK;
}
esp_err_t esp_wifi_set_ps(wifi_ps_type_t type) { return type == WIFI_PS_NONE ? ESP_OK : ESP_FAIL; }

/* The PHY has steps, and answers with what it really takes. What goes wrong is
 * that it takes nothing of it. */
static int8_t strongest = 80;
esp_err_t esp_wifi_set_max_tx_power(int8_t quarters)
{
    static const int8_t steps[] = {80, 72, 66, 60, 56, 52, 44, 34, 28, 20, 8};
    unsigned i = 0;
    if (!m.on || quarters < 8 || quarters > 84)
        return ESP_ERR_INVALID_ARG;
    if (model_trouble(AT_POWER))
        return ESP_OK;
    while (steps[i] > quarters)
        ++i;
    strongest = steps[i];
    return ESP_OK;
}
esp_err_t esp_wifi_get_max_tx_power(int8_t *quarters);
esp_err_t esp_wifi_get_max_tx_power(int8_t *quarters)
{
    *quarters = strongest;
    return m.on ? ESP_OK : ESP_FAIL;
}

static int start(void *unused)
{
    uint8_t mac[6];
    (void)unused;
    vo_osi.phy_enable();
    vendor_host_spend(100000);                  /* the calibration */
    vo_osi.read_mac(mac, 0);
    m.on = true;
    if (!library_start(mac))
        return ESP_FAIL;
    tune(1);
    library_event(WIFI_EVENT_STA_START, NULL, 0);
    return ESP_OK;
}
esp_err_t esp_wifi_start(void) { return m.on ? NOT_NOW : in_task(AT_START, start, NULL); }

static int stop(void *unused)
{
    (void)unused;
    if (!m.on)
        return NOT_NOW;
    if (scan.what == LOOKS)
        scan_over(1);
    scan.what = REST;
    library_stop();
    m.on = false;
    tune(0);
    vo_osi.phy_disable();
    library_event(WIFI_EVENT_STA_STOP, NULL, 0);
    return ESP_OK;
}
esp_err_t esp_wifi_stop(void) { return in_task(AT_STOP, stop, NULL); }

/* ---- And vendor/network.c, through vendor/station.c or by itself */

static int look(void *arg)
{
    const wa_scan_t *what = arg;
    if (!m.on || (state > IDLE && state != JOINED) || scan.what || what->ssid || what->channel || !what->most)
        return NOT_NOW;
    scan.most = what->most > FOUND ? FOUND : what->most;
    ++model_counts.searches;
    scan_begin(LOOKS, 0, false, what->type == WA_SCAN_ACTIVE, what->type == WA_SCAN_ACTIVE ? what->time.active_max : what->time.passive);
    return ESP_OK;
}
int esp_wifi_scan_start(const wa_scan_t *what, bool wait);
int esp_wifi_scan_start(const wa_scan_t *what, bool wait)
{
    return wait ? ESP_FAIL : in_task(AT_SCAN, look, (void *)(uintptr_t)what);
}

static int look_no_more(void *unused)
{
    (void)unused;
    if (scan.what == LOOKS)
        scan_over(1);
    return ESP_OK;
}
esp_err_t esp_wifi_scan_stop(void) { return in_task(AT_NONE, look_no_more, NULL); }

int esp_wifi_scan_get_ap_record(wa_ap_t *ap);
int esp_wifi_scan_get_ap_record(wa_ap_t *ap) { return in_task(AT_RECORD, take_record, ap); }

static int forget(void *unused) { (void)unused; scan_forget(); return ESP_OK; }
esp_err_t esp_wifi_clear_ap_list(void) { return in_task(AT_NONE, forget, NULL); }

static int configure(void *arg) { return plain_set_config(WIFI_IF_STA, arg); }
esp_err_t esp_wifi_set_config(wifi_interface_t interface, wifi_config_t *c);
esp_err_t esp_wifi_set_config(wifi_interface_t interface, wifi_config_t *c)
{
    return interface == WIFI_IF_STA ? in_task(AT_CONFIG, configure, c) : ESP_FAIL;
}

static int connect(void *unused)
{
    (void)unused;
    if (scan.what)
        return NOT_NOW;
    int error = plain_connect();
    deadline = UINT64_MAX;                      /* until the search is over */
    if (!error)
        scan_begin(JOINS, config.sta.channel, config.sta.scan_method == WIFI_FAST_SCAN, true, 120);
    return error;
}
esp_err_t esp_wifi_connect_internal(void);
esp_err_t esp_wifi_connect_internal(void) { return in_task(AT_CONNECT, connect, NULL); }

static int disconnect(void *unused)
{
    (void)unused;
    if (scan.what == JOINS)
        scan.what = REST;
    return plain_disconnect();
}
esp_err_t esp_wifi_disconnect_internal(void);
esp_err_t esp_wifi_disconnect_internal(void) { return in_task(AT_LEAVE, disconnect, NULL); }

static int signal_(void *to)
{
    *(int *)to = m.rssi;
    return state == JOINED ? ESP_OK : GONE;
}
esp_err_t esp_wifi_sta_get_rssi(int *rssi) { return in_task(AT_SIGNAL, signal_, rssi); }

typedef int (*receive_t)(void *data, uint16_t size, void *buffer);
int esp_wifi_internal_reg_rxcb(wifi_interface_t interface, receive_t fn);
int esp_wifi_internal_reg_rxcb(wifi_interface_t interface, receive_t fn)
{
    m.receive = fn;
    return interface == WIFI_IF_STA ? ESP_OK : ESP_FAIL;
}

/* Copies the frame at once. What waits goes when the link is on its channel. */
int esp_wifi_internal_tx(wifi_interface_t interface, void *data, uint16_t size);
int esp_wifi_internal_tx(wifi_interface_t interface, void *data, uint16_t size)
{
    if (vk_task_self() == m.task)               /* the supplicant's */
        return plain_tx(interface, data, size);
    if (model_trouble(AT_SEND))
        return ESP_FAIL;
    if (interface != WIFI_IF_STA || state != JOINED)
        return NOT_JOINED;
    outgoing_t *o = m.waiting < TRANSMIT ? vo_osi.wifi_malloc(sizeof *o + size) : NULL;
    if (!o) {
        ++model_counts.full;
        return ESP_ERR_NO_MEM;
    }
    o->next = NULL;
    o->size = size;
    memcpy(o->data, data, size);
    outgoing_t **p = &m.first;
    while (*p)
        p = &(*p)->next;
    *p = o;
    ++m.waiting;
    ++model_counts.taken;
    call_t *none = NULL;
    vo_osi.queue_send(m.work, &none, 0);
    return ESP_OK;
}
