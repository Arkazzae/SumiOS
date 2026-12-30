/* The Wi-Fi manager on the native network stack and scheduler, with a
 * simulated radio on stdin and stdout. test_wifi_manager.py plays the
 * access points and the UDP servers. A second IP stack in this process is
 * the TCP server behind them. Records are those of wifi_bridge.c: a type
 * octet, a 16-bit length and the payload, ended by 'Z'.
 *
 * With WIFI_PATH the radio is not simulated here: below the manager are
 * wifi/system.c, both drivers and the PHY code, on the chip of wifi_path.h.
 * test_wifi_path.py runs that one. With S3_VENDOR_ON as well it is the closed
 * driver with its own CPU, and test_vendor_network.py. */
#include "ip_wire.h"
#include "../../../components/radio/src/machine.h"
#include "../scheduler.h"
#include "../store.h"
#include "../svc/net.h"
#include "../svc/room.h"
#include "../svc/svc.h"
#include "../svc/system.h"
#include "../svc/tasks.h"
#include "../svc/toolkit.h"
#include "../wifi/manager.h"
#ifdef WIFI_PATH
#include "../wifi/system.h"
#include "wifi_path.h"
#endif
#if S3_VENDOR_ON
#include "vendor_tls.h"
#endif
#include "freertos/task.h"
#include "sumios/connect.h"
#include "system/settings.h"

enum { ROUTER = 0x0a000001, MASK = 0xffffff00, RING = 64, DRIVER = 256, BODY = 6000 };
static const uint8_t ROUTER_MAC[6] = {2, 1, 2, 3, 4, 5};

#ifdef WIFI_PATH
#define page s3_wifi_model_memory
#else
static _Alignas(16) uint8_t page[65536];
#endif
static link_t links;
static uint32_t clock_ms = UINT32_MAX - 3000; /* so that deadlines cross the wrap */
static int64_t utc;

static void die(const char *what)
{
    fprintf(stderr, "wifi_manager_bridge: %s at %u\n", what, clock_ms);
    exit(1);
}

static void put(int type, const void *data, unsigned size)
{
    putchar(type);
    putchar(size & 255);
    putchar(size >> 8);
    if (size)
        fwrite(data, 1, size, stdout);
}

/* ---- The radio ------------------------------------------------------------- */

static struct {
    bool on, broken, busy, mute, sending; /* A frame takes until the next step. */
    unsigned starting, head, count, dropped;
    uint8_t *memory;
    struct {
        uint8_t frame[1600];
        unsigned size, channel;
        int rssi;
    } ring[RING];
} radio;

#ifndef WIFI_PATH
static bool rf_send(void *c, const uint8_t *frame, unsigned size, bool encrypt)
{
    (void)c;
    /* Only a goodbye may come while a frame is on its way. */
    if (!radio.on || encrypt || (frame[0] != 0xc0 && (radio.busy || radio.sending)))
        die("a frame for a radio that cannot send it");
    if (radio.mute)
        return false;
    radio.sending = true;
    put('F', frame, size);
    return true;
}

static void rf_channel(void *c, unsigned channel)
{
    (void)c;
    if (!radio.on || channel < 1 || channel > 13)
        die("a bad channel");
    uint8_t v = channel;
    put('H', &v, 1);
}

static void rf_filter(void *c, const uint8_t mac[6], const uint8_t *bssid)
{
    (void)c;
    (void)mac;
    put('L', bssid, bssid ? 6 : 0);
}

static uint32_t rf_time(void *c)
{
    (void)c;
    return clock_ms;
}

#endif

/* Deterministic for the test. Never use this source for real keys. */
static bool rf_random(void *c, uint8_t *out, unsigned size)
{
    (void)c;
    static uint8_t counter;
    while (size--)
        *out++ = 0x40 + counter++;
    return true;
}

#ifdef WIFI_PATH
bool vault_random(uint8_t *out, size_t size);
bool vault_random(uint8_t *out, size_t size)
{
    return rf_random(NULL, out, (unsigned)size);
}

/* Tell what changed since the last look: the channel, and on or off. */
static void look(void)
{
    static uint8_t channel;
    uint8_t now = (uint8_t)path_channel(), on = path_on();
    if (on && now && now != channel) {
        channel = now;
        put('H', &channel, 1);
    }
    if (on != radio.on) {
        radio.on = on;
        put('O', &on, 1);
    }
}

void path_sent(const uint8_t *frame, unsigned size)
{
    look();
    put('F', frame, size);
}
#else
static int rf_start(void *c, void *memory, size_t size)
{
    (void)c;
    if ((uintptr_t)memory & 15 || size != DRIVER)
        die("bad driver memory");
    if (radio.broken)
        return -1;
    /* A calibration in steps. */
    if (++radio.starting < 3)
        return 0;
    radio.starting = 0;
    radio.on = true;
    radio.head = radio.count = 0;
    radio.memory = memory;
    memset(memory, 0xee, size);
    put('O', "\1", 1);
    return 1;
}

static void rf_stop(void *c)
{
    (void)c;
    radio.on = false;
    radio.starting = 0;
    put('O', "\0", 1);
}

static unsigned rf_poll(void *c, unsigned budget)
{
    (void)c;
    if (!radio.on || radio.busy || radio.sending)
        die("polled while off or sending");
    unsigned n = 0;
    for (; n < budget && radio.count; ++n) {
        unsigned i = radio.head;
        radio.head = (radio.head + 1) % RING;
        --radio.count;
        s3_wifi_receive(radio.ring[i].frame, radio.ring[i].size, radio.ring[i].rssi,
                        radio.ring[i].channel, false);
    }
    return n;
}

static bool rf_ready(void *c)
{
    (void)c;
    return !radio.busy && !radio.sending;
}

static s3_wifi_radio_t rf = {
    .driver = {.send = rf_send, .set_channel = rf_channel, .set_filter = rf_filter,
               .milliseconds = rf_time, .random = rf_random},
    .memory = DRIVER,
    .start = rf_start, .stop = rf_stop, .poll = rf_poll, .ready = rf_ready,
};
#endif

/* ---- The TCP server and the cable -------------------------------------------- */

static ip_stack_t router;
static wire_t wire, cable;
static ip_listen_t listener;
static ip_tcp_t peers[2], *const pool[2] = {&peers[0], &peers[1]};
static uint8_t peer_rx[2][2048], peer_tx[2][4096];
static unsigned sent[2];
static bool asked[2];

static uint8_t pattern(unsigned i)
{
    return i * 7 + (i >> 8);
}

static void serve(void)
{
    for (unsigned i = 0; i < 2; ++i) {
        ip_tcp_t *c = &peers[i];
        if (ip_tcp_state(c) == IP_TCP_CLOSED) {
            ip_tcp_release(c);
            sent[i] = asked[i] = 0;
        }
        const uint8_t *data;
        size_t n = ip_tcp_peek(c, &data);
        if (!asked[i] && n > 4 && !memcmp(data + n - 4, "\r\n\r\n", 4)) {
            char head[96];
            int size = snprintf(head, sizeof head,
                                "HTTP/1.1 200 OK\r\nContent-Length: %u\r\n\r\n", BODY);
            put('G', data, n);
            ip_tcp_consume(c, n);
            ip_tcp_write(c, head, size);
            asked[i] = true;
        }
        while (asked[i] && sent[i] < BODY) {
            uint8_t b = pattern(sent[i]);
            if (!ip_tcp_write(c, &b, 1))
                break;
            ++sent[i];
        }
        if (asked[i] && sent[i] == BODY && ip_tcp_state(c) == IP_TCP_CLOSE_WAIT)
            ip_tcp_shutdown(c);
    }
}

/* ---- A service, with the calls the release services make --------------------- */

void svc_random(void *out, size_t size)
{
    rf_random(NULL, out, size);
}

int64_t svc_utc(void)
{
    return utc;
}

uint32_t svc_count(void)
{
    return 0;
}

uint32_t svc_turn(void)
{
    return 0;
}

static void set_time(void *c, int64_t us)
{
    (void)c;
    utc = us / 1000000;
}

/* As weather.c waits. */
static bool online(void)
{
    static wifi_facts_t f;
    for (int i = 0; i < 200; i++) {
        f.version = 0;
        wifi_facts(&f);
        if (f.state == RADIO_ONLINE)
            return true;
        if (i > 10 && f.state == RADIO_FAILED)
            return false;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return false;
}

static void service(void *arg)
{
    const char *url = arg ? "https://weather.test/now" : "http://weather.test/now";
    int32_t result[3] = {-100, 0, 1};
    static svc_http_t h;
    wifi_hold();
    if (online()) {
        const svc_request_t r = {.url = url, .timeout = 9000};
        result[0] = svc_http_open(&h, &r);
        if (!result[0]) {
            uint8_t b[512];
            int n;
            result[0] = h.status;
            while ((n = svc_http_read(&h, b, sizeof b)) > 0)
                for (int i = 0; i < n; ++i)
                    result[2] &= b[i] == pattern(result[1]++);
            if (n < 0)
                result[0] = n;
        }
        svc_http_close(&h);
    }
    wifi_release();
    put('S', result, sizeof result);
    vTaskDelete(NULL);
}

/* ---- Toolkit's requests, through the real job layer ----------------------------- */

static _Alignas(16) uint8_t app_page[16384];

void s3_app_account(int says);
void s3_app_account(int says) { (void)says; }
bool s3_app_account_ask(void);
bool s3_app_account_ask(void) { return false; }

const char *app_caller(void);
const char *app_caller(void)
{
    return SVC_TOOLKIT;
}

const char *app_network(size_t *room, bool *official);
const char *app_network(size_t *room, bool *official)
{
    *room = 0;
    *official = true;
    return NULL;
}

bool direct_app(const char *id);
bool direct_app(const char *id)
{
    (void)id;
    return false;
}

typedef struct direct direct_t;
int direct_run(direct_t *d);
int direct_run(direct_t *d)
{
    (void)d;
    die("another service");
    return 0;
}

void erase_bytes(void *memory, size_t count);
void erase_bytes(void *memory, size_t count)
{
    memset(memory, 0, count);
}

#ifndef WIFI_PATH
/* As in system.c, which this test does without. */
static bool hidden; /* As a build in which the rows are not shown. */
bool s3_wifi_system_ask(link_request_t *request);
bool s3_wifi_system_ask(link_request_t *request)
{
    if (s3_fiber_self())
        die("asked on a fiber");
    return !hidden && s3_wifi_ask(request);
}
#endif

/* ---- The loop, as in runtime.c ------------------------------------------------ */

enum { WIFI, SERVICES, TASKS };
static s3_task_t tasks[TASKS];
static unsigned turns;
#if S3_VENDOR_ON
static bool reader = true;
#endif

static void wifi_task(void *c, uint32_t now)
{
    (void)c;
    ++turns;
#ifdef WIFI_PATH
    s3_wifi_system_run(NULL, now);
#if S3_VENDOR_ON
    /* As runtime.c does it. */
    char line[S3_WIFI_LINE];
    if (reader && s3_wifi_line(line))
        put('L', line, strlen(line));
#endif
#else
    s3_wifi_run(now);
#endif
}

static void services_task(void *c, uint32_t now)
{
    svc_net_run(c, now);
}

static void step(void)
{
    ++clock_ms;
    radio.sending = false;
#ifdef WIFI_PATH
    path_step(clock_ms);
    look();
    s3_wifi_system_arm(&tasks[WIFI], clock_ms);
#else
    s3_wifi_arm(&tasks[WIFI], clock_ms);
#endif
    svc_net_arm(&tasks[SERVICES], clock_ms);
    if (!s3_wait(tasks, TASKS, clock_ms))
        s3_run(tasks, TASKS, NULL, clock_ms);
    ip_input(&router, clock_ms);
    serve();
#if S3_VENDOR_ON
    tls_server_turn();
#endif
    ip_output(&router, clock_ms);
    uint8_t frame[WIRE_SIZE];
    unsigned size;
    while ((size = wire_take(&wire, frame)))
        put('P', frame, size);
}

static void begin(const uint8_t *mac)
{
    static const uint8_t seed[33] = {1, 2, 3};
#ifndef WIFI_PATH
    memcpy(rf.mac, mac, 6);
#endif
    memset(&links, 0, sizeof links);
    svc_net_start(seed, set_time, clock_ms);
    ip_init(&router, seed + 1, clock_ms);
    wire_init(&wire, ROUTER_MAC);
    ip_attach(&router, &wire.link);
    ip_configure(&router, &wire.link, ROUTER, MASK, 0);
    for (unsigned i = 0; i < 2; ++i)
        ip_tcp_init(&peers[i], peer_rx[i], sizeof peer_rx[i], peer_tx[i], sizeof peer_tx[i]);
    ip_tcp_listen(&router, &listener, NULL, 80, pool, 2);
#if S3_VENDOR_ON
    tls_server_begin(&router, "weather.test", 1798000000); /* NOW of test_wifi_manager.py */
#endif
    tasks[WIFI].run = wifi_task;
    tasks[SERVICES].run = services_task;
#ifdef WIFI_PATH
    s3_wifi_close(S3_WIFI_FOR_ARENA);
    const s3_radio_port_t port = path_port(mac);
    path_step(clock_ms);
    s3_wifi_system_start(&port, &links, clock_ms);
    s3_wifi_close(S3_WIFI_FOR_ARENA);      /* until the test lends the memory */
#else
    s3_wifi_start(&rf, &links, clock_ms);
#endif
}

static void facts(void)
{
    const settings_t *s = settings_current();
    uint8_t v[24] = {
        links.wifi.state, links.wifi.reason, links.wifi.connected, links.wifi.on,
        links.wifi.known_count, links.wifi.near_count, links.wifi.country[0], links.wifi.country[1],
        s3_wifi_changed(), s3_wifi_refused(), s3_wifi_unsaved(), s3_wifi_bars(),
        s3_wifi_holds(), svc_net_online(), radio.on, s->wifi, svc_net_link() != NULL,
        svc_room_stats().used, cable.submitted, s3_wifi_automatic(),
    };
    put('Q', v, sizeof v);
    put('Y', &links.synced, 8);
    for (unsigned i = 0; i < links.wifi.near_count; ++i)
        put('N', &links.wifi.near[i], sizeof links.wifi.near[i]);
    for (unsigned i = 0; i < links.wifi.known_count; ++i)
        put('n', links.wifi.known[i].bytes, links.wifi.known[i].len);
}

static void put_net(int type, const s3_wifi_net_t *n)
{
    uint8_t v[3 + LINK_NAME_MAX] = {n->channel, (uint8_t)n->rssi, n->security};
    memcpy(v + 3, n->name.bytes, n->name.len);
    put(type, v, 3 + n->name.len);
}

/* What the manager tells about the networks. */
static void networks(void)
{
    s3_wifi_net_t n;
    put('v', (uint8_t[]){s3_wifi_searching(), s3_wifi_searched()}, 2);
    if (s3_wifi_joined(&n))
        put_net('J', &n);
    for (unsigned i = 0; s3_wifi_near(i, &n); ++i)
        put_net('V', &n);
    for (unsigned c = 0; c < 256; ++c)
        if (s3_wifi_loudest(c, &n))
            put_net('W', &n);
}

/* A cable on the same stack: private, with an address, no service on it. */
static void plug(void)
{
    static const uint8_t mac[6] = {2, 9, 9, 9, 9, 9};
    wire_init(&cable, mac);
    cable.link.private = true;
    if (!ip_attach(svc_net_stack(), &cable.link))
        die("no room for the cable");
    ip_configure(svc_net_stack(), &cable.link, 0xc0a84d01, 0xfffffffc, 0);
    uint8_t refused = !svc_net_attach(&cable.link, clock_ms);
    put('B', &refused, 1);
}

static bool take(void *data, size_t size)
{
    return fread(data, 1, size, stdin) == size;
}

int main(void)
{
    static uint8_t in[65536];
    uint8_t head[3];
    svc_room_lend(app_page, sizeof app_page);
#ifdef WIFI_PATH
    path_reset();
#endif
    while (take(head, 3)) {
        unsigned size = head[1] | head[2] << 8;
        if (!take(in, size))
            return 1;
        in[size] = 0;
        switch (head[0]) {
        case 'I':
            begin(in);
            break;
        case 'T':
            for (unsigned n = in[0] | in[1] << 8; n; --n)
                step();
            break;
        case 'j': /* The clock alone, with a turn at each end: days pass. */
            clock_ms += in[0] | in[1] << 8 | in[2] << 16 | (uint32_t)in[3] << 24;
            step();
            break;
        case 'R': {
#ifdef WIFI_PATH
            path_arrives(in + 2, size - 2, (int8_t)in[0], in[1]);
            break;
#endif
            if (!radio.on || radio.count == RING || size - 2 > sizeof radio.ring[0].frame) {
                ++radio.dropped;
                break;
            }
            unsigned at = (radio.head + radio.count++) % RING;
            radio.ring[at].rssi = (int8_t)in[0];
            radio.ring[at].channel = in[1];
            radio.ring[at].size = size - 2;
            memcpy(radio.ring[at].frame, in + 2, size - 2);
            break;
        }
        case 'E':
            wire_put(&wire, in, size);
            break;
        case 'A': { /* ask, on, name length, name, password */
            link_request_t r = {.ask = in[0], .on = in[1], .name.len = in[2]};
            memcpy(r.name.bytes, in + 3, in[2]);
            memcpy(r.password, in + 3 + in[2], size - 3 - in[2]);
#ifdef WIFI_PATH
            uint8_t ok = s3_wifi_system_ask(&r);
#else
            uint8_t ok = s3_wifi_ask(&r);
#endif
            for (unsigned i = 0; i < sizeof r.password; ++i)
                if (r.password[i])
                    die("a password left in the request");
            put('B', &ok, 1);
            break;
        }
        case 'N':   /* the Portal: a network to remember, name length, name, password */
        case 'F': { /* and a name to forget */
            link_name_t name = {.len = head[0] == 'N' ? in[0] : size};
            memcpy(name.bytes, head[0] == 'N' ? in + 1 : in, name.len);
            uint8_t kept = head[0] == 'N' ? s3_wifi_remember(&name, (const char *)in + 1 + name.len) : s3_wifi_forget(&name);
            put('B', &kept, 1);
            break;
        }
        case 'L': { /* the names as the Portal lists them, with a lock */
            link_name_t name;
            bool locked;
            for (unsigned i = 0; s3_wifi_known(i, &name, &locked); ++i) {
                uint8_t one[1 + LINK_NAME_MAX] = {locked};
                memcpy(one + 1, name.bytes, name.len);
                put('L', one, 1 + name.len);
            }
            break;
        }
        case '+':
            wifi_hold();
            break;
        case '-':
            wifi_release();
            break;
        case 'G': {
            uint8_t ok = xTaskCreatePinnedToCore(service, "service", 8192, size ? &clock_ms : NULL, 3, NULL, 0) == pdPASS;
            put('B', &ok, 1);
            break;
        }
        case 'l':
#ifdef WIFI_PATH
            s3_wifi_open(S3_WIFI_FOR_ARENA);
            s3_wifi_system_ask(&(link_request_t){.ask = LINK_CLOCK}); /* nothing, but it takes the memory */
#else
            s3_wifi_lend(page + 4, in[0] ? s3_wifi_need() + 12 : s3_wifi_need() + 11);
#endif
            break;
        case 'r':
#ifdef WIFI_PATH
            for (unsigned ms = 0; !s3_wifi_close(S3_WIFI_FOR_ARENA); ++ms) {
                if (!S3_VENDOR_ON || ms == 1000) /* what arena.c waits */
                    die("the memory was not given back");
                step();
            }
#else
            s3_wifi_recall();
#endif
            for (unsigned i = 0; i < sizeof page; ++i)
                if (page[i])
                    die("something left in the page");
            memset(page, 0xa5, sizeof page); /* its next owner */
            break;
        case 'c': /* the page belongs to nobody again */
            memset(page, 0, sizeof page);
            break;
        case 'f': { /* how often the bytes are in the lent memory */
            uint8_t n = 0;
            for (unsigned i = 0; i + size <= sizeof page; ++i)
                n += !memcmp(page + i, in, size);
#if S3_VENDOR_ON
            n += path_holds(in, size);
#endif
            put('B', &n, 1);
            break;
        }
        case 'K': { /* store and read the list as the release does */
            static wifi_known_t k;
            if (size)
                s3_app_save("!radio", "known", in, size);
            size_t have = s3_app_load("!radio", "known", &k, sizeof k);
            uint8_t before[sizeof k];
            memcpy(before, &k, sizeof k);
            uint8_t n = wifi_known_check(&k), same = !memcmp(before, &k, sizeof k);
            put('k', (uint8_t[]){n, same, have == sizeof k}, 3);
            put('K', before, have < sizeof before ? have : sizeof before);
            break;
        }
        case 'k': /* any other value: id length, id, name length, name, value */
            in[size] = 0;
            {
                char id[16] = {0}, name[16] = {0};
                unsigned a = in[0], b = in[1 + a];
                memcpy(id, in + 1, a);
                memcpy(name, in + 2 + a, b);
                unsigned at = 2 + a + b;
                if (size > at)
                    s3_app_save(id, name, in + at, size - at);
                static uint8_t v[1024];
                put('K', v, s3_app_load(id, name, v, sizeof v));
            }
            break;
        case 'u':
            memcpy(&utc, in, 8);
            put('U', &utc, 8);
            break;
        case 'U':
            put('U', &utc, 8);
            break;
        case 'a':
#ifdef WIFI_PATH
            s3_wifi_dark(!in[0]);
#else
            s3_wifi_awake(in[0]);
#endif
            break;
        case 'm':
#ifdef WIFI_PATH
            s3_wifi_system_clock(in[0]);
#else
            s3_wifi_clock(in[0]);
#endif
            break;
        case 'x':
            radio.broken = in[0] & 1;
            radio.busy = in[0] & 2;
            radio.mute = in[0] & 4;
            break;
#ifdef WIFI_PATH
        case 'y': /* a knob of the chip and its value */
            path_turn(in[0], in[1]);
            break;
        case 'Y': {
            path_counts_t c = path_counts();
            put('y', &c, sizeof c);
#if !S3_VENDOR_ON
            char line[S3_WIFI_LINE];
            if (s3_wifi_line(line))
                put('L', line, strlen(line));
#endif
            break;
        }
#if S3_VENDOR_ON
        case 'e': /* somebody reads the USB port */
            reader = in[0];
            break;
#endif
        case 's': /* closed for sleep, or open again */
            in[0] ? (void)s3_wifi_close(S3_WIFI_FOR_SLEEP) : s3_wifi_open(S3_WIFI_FOR_SLEEP);
            break;
#endif
        case 'X':
            plug();
            break;
        case 't':
            put('t', &turns, 4);
            turns = 0;
            break;
        case 'Q':
            facts();
            break;
        case 'V':
            networks();
            break;
        case 'q': { /* os_request: an action without input */
            int32_t e = os_request((const char *)in, NULL, 0, 1504);
            put('e', &e, 4);
            break;
        }
        case 'w': {
            static char out[1504];
            int32_t e = os_response(out, sizeof out);
            put('e', &e, 4);
            put('w', out, e > 0 ? e : 0);
            break;
        }
        case 'z':
            os_cancel();
            break;
        case 'h':
#ifndef WIFI_PATH
            hidden = in[0];
#endif
            break;
        default:
            return 1;
        }
#ifdef WIFI_PATH
        look();
#endif
        put('Z', NULL, 0);
        fflush(stdout);
    }
#ifdef WIFI_PATH
    if (path_broken())
        die("a rule of the hardware was not kept");
#endif
    return 0;
}
