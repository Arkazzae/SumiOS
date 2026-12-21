/* The release's stream player (components/system/src/play.c) on a
 * service fiber: its steps from the Wi-Fi check to the body, its
 * redirects, lists, ICY names, stall limit and end, with the same
 * player/ parsers. The native player (../playback.c) keeps the release's
 * state machine, the decoder and the output, and drives this source
 * through s3_live_t: open, close and quit go into a mailbox that the
 * fiber reads between waits, and what the source has to say comes back
 * as events. The MP3 bytes go into a ring that the player empties.
 *
 * A plain stream is a TCP handle from the transport, polled as the
 * release polls its non-blocking socket, so it holds none of the room's
 * TLS connections. A secure stream takes the room's connection, waiting
 * in its line, and keeps it for as long as it plays. The fiber reads
 * only when the connection has bytes or buffered plaintext
 * (svc_conn_ready), so it never sits in a read while the mailbox has
 * news. The stream's own stop check replaces the job layer's
 * interrupted(), whose deadline belongs to one request, not to a radio.
 *
 * The ring and the parser state are one lease on the page the open app
 * lends to the room. A recall (the app closes) cancels the fiber, which
 * gives everything back within a step and tells the player there is no
 * memory: unlike the release, a stream does not outlive its app. Nothing
 * is logged: not a station, an address or a song. */
#include "play.h"
#include <string.h>
#include "room.h"
#include "svc.h"
#include "tasks.h"
#include "transport.h"
#include "freertos/task.h"
#include "player/http.h"
#include "player/icy.h"
#include "player/playlist.h"
#include "player/ring.h"
#include "player/url.h"
#include "radio/radio.h"
#include "../playback.h"

enum {
    STACK = 7168,      /* the release's request; tasks.c gives every task its slot */
    PIECE = 4096,      /* read from a source at a time */
    LIST = 16384,      /* bytes of an .m3u or .pls that are read, at most the ring */
    RING_MIN = 8192,   /* the smallest ring tried when a larger one does not fit */
    POLL = 250,        /* ms between looks while nothing changes */
    STALL = 8000,      /* ms without a byte while there is room: the connection is lost */
    CONNECT_WAIT = 8000, /* longest single wait while connecting and sending */
    RECORD_WAIT = 1000,  /* longest wait for the rest of a TLS record */
    ROOM_WAKE = 2048,  /* free bytes of a full ring that are worth a read */
    EVENTS = 4,
};

_Static_assert((int)PLAYER_REQUEST_MAX <= (int)RING_MIN && (int)RING_MIN <= (int)PLAYER_RING_SMALL,
               "the smallest ring holds a request");

/* Where the source is. */
typedef enum { NONE, WIFI, CONNECT, SEND, HEAD, LISTED, BODY } step_t;

/* The lease: the parsers, the address and the ring. */
typedef struct {
    player_http_t http;
    player_icy_t icy;
    player_url_t url;
    char address[OS_SOURCE_MAX + 1]; /* The stream that is open, after redirects and lists. */
    bool compact;
    _Alignas(16) uint8_t data[];
} block_t;

static struct {
    /* The mailbox, written by the player. */
    uint32_t asked;     /* sources asked for; the fiber follows the latest */
    bool open, quit, compact;
    const char *source; /* the player's, valid until it asks again; NULL: the moved address */
    /* For the player. */
    uint8_t events[EVENTS], count;
    bool end, fresh, running;
    player_ring_t ring;
    /* The fiber's own. */
    const s3_fiber_t *fiber;
    block_t *block;
    void *kept;         /* svc_play_hold's lease, held for this fiber */
    uint32_t taken, heard_at, wifi_version;
    uint8_t step, wifi;
    bool held;
    int tcp;
    svc_conn_t *conn;
    size_t sent, request, list;
    svc_play_stats_t stats;
} s = {.tcp = -1};

static uint32_t now(void)
{
    return s3_fiber_now();
}

static void post(player_event_t e)
{
    if (s.count == EVENTS)
        --s.count; /* The last word is the one that counts. */
    s.events[s.count++] = (uint8_t)e;
}

/* The player asked for something else: what runs now is dropped. */
static bool stale(void)
{
    return s.quit || s.taken != s.asked;
}

static size_t list_max(void)
{
    return s.ring.capacity < LIST ? s.ring.capacity : LIST;
}

/* ---- Memory ---------------------------------------------------------------- */

/* The release's ring sizes, then smaller ones while they do not fit. A
 * station's ring also leaves SVC_PLAY_SPARE for its album picture where a
 * smaller one does; the smallest takes what there is. */
static bool take_block(bool compact)
{
    for (uint32_t size = compact ? PLAYER_RING_SMALL : PLAYER_RING; size >= RING_MIN; size /= 2) {
        block_t *b = svc_room_borrow(sizeof *b + size);
        if (!b)
            continue;
        svc_room_stats_t room = svc_room_stats();
        if (!compact && size > RING_MIN && room.lent - room.borrowed < SVC_PLAY_SPARE) {
            svc_room_return(b);
            continue;
        }
        memset(b, 0, sizeof *b);
        b->compact = compact;
        s.block = b;
        s.ring = (player_ring_t){.data = b->data, .capacity = size};
        s.stats.ring = size;
        s.stats.block = (uint32_t)(sizeof *b + size);
        return true;
    }
    return false;
}

static void drop_block(void)
{
    svc_room_return(s.block);
    s.block = NULL;
    s.ring = (player_ring_t){0};
    s.stats.ring = s.stats.block = 0;
}

/* ---- Sources --------------------------------------------------------------- */

static void shut(void)
{
    if (s.conn)
        svc_conn_give(s.conn); /* close_notify unless the player moved on */
    s.conn = NULL;
    if (s.tcp >= 0)
        svc_tcp_close(s.tcp);
    s.tcp = -1;
    s.request = 0;
    if (s.held)
        wifi_release();
    s.held = false;
    s.step = NONE;
}

static player_event_t begin(void)
{
    const char *source = s.source;
    if (s.block && source && s.block->compact != s.compact)
        drop_block();
    if (!s.block && !source)
        return PLAYER_REFUSED;
    if (!s.block && !take_block(s.compact))
        return PLAYER_NO_MEMORY;
    block_t *b = s.block;
    if (source) {
        size_t n = strlen(source);
        if (n >= sizeof b->address)
            return PLAYER_REFUSED;
        memcpy(b->address, source, n + 1);
    }
    player_http_start(&b->http);
    player_icy_start(&b->icy, 0);
    if (!player_url(&b->url, b->address))
        return PLAYER_REFUSED;
    if (!s.held)
        wifi_hold();
    s.held = true;
    s.step = WIFI;
    s.heard_at = now();
    ++s.stats.connections;
    return PLAYER_TICK;
}

static __attribute__((noinline)) uint8_t wifi_state(void)
{
    wifi_facts_t f; /* 1.4 KB, so only in this frame. */
    f.version = s.wifi_version;
    if (wifi_facts(&f)) {
        s.wifi_version = f.version;
        s.wifi = f.state;
    }
    return s.wifi;
}

static player_event_t connect_to(void)
{
    const player_url_t *u = &s.block->url;
    if (!u->secure) {
        int h = svc_tcp_open(u->host, u->port);
        if (h < 0)
            return PLAYER_LOST;
        s.tcp = h;
        s.step = CONNECT;
        return PLAYER_TICK;
    }
    /* A connection that stays taken past the room's line is a lost one:
     * the machine tries again. */
    s.conn = svc_conn_take();
    if (!s.conn)
        return PLAYER_LOST;
    s.conn->stop = stale;
    s.conn->timeout = CONNECT_WAIT;
    if (svc_conn_open(s.conn, u->host, u->port, true))
        return PLAYER_LOST;
    s.step = SEND;
    return PLAYER_TICK;
}

static player_event_t send_request(void)
{
    uint8_t *scratch = s.ring.data; /* not in the ring until written: free while a source starts */
    if (!s.request) {
        s.request = player_request((char *)scratch, PLAYER_REQUEST_MAX, &s.block->url);
        s.sent = 0;
        if (!s.request)
            return PLAYER_REFUSED;
    }
    if (s.conn) {
        s.conn->timeout = CONNECT_WAIT;
        if (svc_conn_write(s.conn, scratch, s.request))
            return PLAYER_LOST;
        s.sent = s.request;
    } else {
        int n = svc_tcp_send(s.tcp, scratch + s.sent, s.request - s.sent);
        if (n < 0)
            return PLAYER_LOST;
        s.sent += (size_t)n;
    }
    if (s.sent == s.request) {
        s.request = 0;
        s.step = HEAD;
        s.heard_at = now();
    }
    return PLAYER_TICK;
}

/* Bytes, 0 for none yet, -1 when the server closed, -2 when it failed. */
static int receive(uint8_t *to, size_t size)
{
    if (s.conn) {
        if (!svc_conn_ready(s.conn))
            return 0;
        s.conn->timeout = RECORD_WAIT;
        int n = svc_conn_read(s.conn, to, size);
        if (n == SVC_TIMEOUT || n == SVC_STOPPED)
            return 0;
        return n > 0 ? n : n ? -2 : -1;
    }
    int n = svc_tcp_recv(s.tcp, to, size);
    return n == SVC_TCP_END ? -1 : n < 0 ? -2 : n;
}

/* The first stream of a list that has been read. A secure list leads only to a secure stream. */
static player_event_t from_list(void)
{
    block_t *b = s.block;
    player_list_t l;
    char name[1];
    player_list_open(&l, (const char *)s.ring.data, s.list);
    if (!player_list_next(&l, b->address, sizeof b->address, name, sizeof name) ||
        (b->url.secure && strncmp(b->address, "https://", 8)))
        return PLAYER_REFUSED;
    return PLAYER_MOVED;
}

static player_event_t sound_in(uint8_t *at, size_t n)
{
    block_t *b = s.block;
    n = player_http_body(&b->http, at, n);
    if (b->http.bad)
        return PLAYER_LOST;
    if (s.step == LISTED) {
        s.list += n;
        return s.list < list_max() ? PLAYER_TICK : from_list();
    }
    n = player_icy_strip(&b->icy, at, n);
    if (b->icy.fresh) {
        b->icy.fresh = false;
        s.fresh = true;
    }
    player_ring_wrote(&s.ring, n);
    s.stats.bytes += (uint32_t)n;
    return PLAYER_TICK;
}

static player_event_t head(uint8_t *at, size_t n)
{
    block_t *b = s.block;
    size_t used = player_http_head(&b->http, at, n);
    if (!b->http.done && !b->http.bad)
        return PLAYER_TICK;
    if (!player_url_whole(b->http.location, sizeof b->http.location, &b->url))
        return PLAYER_REFUSED;
    player_event_t verdict = player_http_verdict(&b->http, b->url.secure);
    if (verdict == PLAYER_MOVED)
        memcpy(b->address, b->http.location, sizeof b->address);
    if (verdict != PLAYER_TICK)
        return verdict;
    n -= used;
    if (b->http.type == PLAYER_TYPE_LIST) {
        s.step = LISTED;
        s.list = 0;
        memmove(s.ring.data, at + used, n);
        return sound_in(s.ring.data, n);
    }
    memmove(at, at + used, n);
    player_icy_start(&b->icy, b->http.metaint);
    s.step = BODY;
    return sound_in(at, n);
}

/* The server is done. A list is read, and a stream plays out what it has, then counts as lost. */
static player_event_t over(void)
{
    if (s.step == LISTED)
        return from_list();
    if (s.step != BODY || !player_ring_used(&s.ring))
        return PLAYER_ENDED;
    s.end = true;
    return PLAYER_TICK;
}

static size_t spare(void)
{
    return s.ring.capacity - player_ring_used(&s.ring);
}

static player_event_t take(void)
{
    uint8_t *at;
    size_t room;
    if (s.end)
        return PLAYER_TICK;
    if (s.step == LISTED) {
        at = s.ring.data + s.list;
        room = list_max() - s.list;
    } else {
        room = player_ring_room(&s.ring, &at);
        if (s.step == BODY && spare() < ROOM_WAKE)
            room = 0;
    }
    if (!room) {
        s.heard_at = now(); /* Not waiting for the server. */
        return PLAYER_TICK;
    }
    int n = receive(at, room < PIECE ? room : PIECE);
    if (stale())
        return PLAYER_TICK;
    if (n == -1)
        return s.step == HEAD ? PLAYER_LOST : over();
    if (n < 0 || (!n && now() - s.heard_at > STALL))
        return PLAYER_LOST;
    if (!n)
        return PLAYER_TICK;
    s.heard_at = now();
    player_event_t e = s.step == HEAD ? head(at, (size_t)n) : sound_in(at, (size_t)n);
    return e == PLAYER_TICK && s.block->http.over ? over() : e;
}

static player_event_t stream(void)
{
    /* Until it is online, a failure may still be that of an earlier attempt: the machine's time
     * limit decides. */
    uint8_t wifi = wifi_state();
    if (s.step > WIFI && wifi != RADIO_ONLINE)
        return PLAYER_LOST;
    switch (s.step) {
    case WIFI:
        return wifi == RADIO_ONLINE ? connect_to() : PLAYER_TICK;
    case CONNECT: {
        int status = svc_tcp_status(s.tcp);
        if (status < 0)
            return PLAYER_LOST;
        if (status & SVC_TCP_CONNECTED)
            s.step = SEND;
        return PLAYER_TICK;
    }
    case SEND:
        return send_request();
    case HEAD:
    case LISTED:
    case BODY:
        return take();
    default:
        return PLAYER_TICK;
    }
}

/* ---- The fiber --------------------------------------------------------------- */

/* The scheduler's test: news in the mailbox, or the source can move. */
static bool wake(void *arg)
{
    (void)arg;
    if (stale())
        return true;
    switch (s.step) {
    case CONNECT:
        return svc_tcp_status(s.tcp) != 0;
    case SEND: {
        int status = s.conn ? SVC_TCP_WRITABLE : svc_tcp_status(s.tcp);
        return status < 0 || (status & SVC_TCP_WRITABLE);
    }
    case HEAD:
    case LISTED:
    case BODY: {
        if (s.end || (s.step == BODY && spare() < ROOM_WAKE))
            return false;
        if (s.conn)
            return svc_conn_ready(s.conn);
        int status = svc_tcp_status(s.tcp);
        return status < 0 || (status & SVC_TCP_READABLE);
    }
    default:
        return false;
    }
}

static void leave(void)
{
    shut();
    svc_play_drop();
    bool asked = s.quit;
    s.quit = false;
    drop_block();
    s.end = s.fresh = false;
    /* Recalled with the app's page: nothing is left to play from. */
    if (!asked)
        post(PLAYER_NO_MEMORY);
    size_t peak = s3_fiber_peak(s.fiber);
    if (peak > s.stats.peak)
        s.stats.peak = (uint32_t)peak;
    s.fiber = NULL;
    s.running = false;
}

/* Every pass parks once, even when the source is ready, so the other
 * tasks run between pieces. */
static void run(void *arg)
{
    (void)arg;
    s.fiber = s3_fiber_self();
    while (!s3_fiber_cancelled() && !s.quit) {
        if (s.taken != s.asked) {
            shut();
            s.taken = s.asked;
            s.end = false;
            player_event_t e = s.open ? begin() : PLAYER_TICK;
            if (e != PLAYER_TICK) {
                shut();
                post(e);
            }
        }
        if (s.step != NONE) {
            player_event_t e = stream();
            if (stale() || s3_fiber_cancelled())
                continue;
            if (e != PLAYER_TICK) {
                shut();
                post(e);
            }
        }
        s3_fiber_park(wake, NULL, POLL);
    }
    leave();
    vTaskDelete(NULL);
}

/* A fiber that broke never ran leave(): the room has its connection and
 * lease back, the rest is let go here. */
static bool alive(void)
{
    const s3_fiber_t *f = s.fiber;
    if (s.running && f && f->state != S3_FIBER_READY && f->state != S3_FIBER_PARKED) {
        if (s.tcp >= 0)
            svc_tcp_close(s.tcp);
        s.tcp = -1;
        s.conn = NULL;
        if (s.held)
            wifi_release();
        s.held = false;
        s.step = NONE;
        s.block = NULL;
        s.kept = NULL;
        s.ring = (player_ring_t){0};
        s.stats.ring = s.stats.block = 0;
        s.end = s.fresh = s.quit = false;
        s.fiber = NULL;
        s.running = false;
        post(PLAYER_NO_MEMORY);
    }
    return s.running;
}

/* ---- For the player ---------------------------------------------------------- */

static void forget(void)
{
    s.count = 0;
    s.end = s.fresh = false;
    if (s.block)
        player_ring_clear(&s.ring);
}

static bool live_open(const char *source, bool compact)
{
    alive();
    forget();
    ++s.asked;
    s.open = true;
    s.quit = false;
    s.source = source;
    s.compact = compact;
    if (!s.running)
        s.running = xTaskCreatePinnedToCore(run, "stream", STACK, NULL, 5, NULL, 0) == pdPASS;
    return s.running;
}

static void live_close(void)
{
    alive();
    forget();
    ++s.asked;
    s.open = false;
    s.source = NULL;
}

static void live_quit(void)
{
    if (alive())
        s.quit = true;
}

static int live_event(void)
{
    alive();
    if (!s.count)
        return PLAYER_TICK;
    int e = s.events[0];
    memmove(s.events, s.events + 1, --s.count);
    return e;
}

static size_t live_read(void *to, size_t size)
{
    return alive() && s.block ? player_ring_read(&s.ring, to, size) : 0;
}

static size_t live_waiting(void)
{
    return alive() && s.block ? player_ring_used(&s.ring) : 0;
}

static bool live_ended(void)
{
    return s.end;
}

static bool live_says(char *out, size_t size)
{
    if (!s.fresh || !alive() || !s.block || !size)
        return false;
    s.fresh = false;
    size_t n = strnlen(s.block->icy.says, size - 1);
    memcpy(out, s.block->icy.says, n);
    out[n] = 0;
    return true;
}

static const s3_live_t source = {
    .open = live_open,
    .close = live_close,
    .quit = live_quit,
    .event = live_event,
    .read = live_read,
    .waiting = live_waiting,
    .ended = live_ended,
    .says = live_says,
};

void svc_play_start(void)
{
    s3_play_live(&source);
}

void *svc_play_hold(size_t size)
{
    svc_play_drop();
    if (alive() && s.fiber)
        s.kept = svc_room_lease(s.fiber, size);
    return s.kept;
}

uint32_t svc_play_now(void)
{
    return alive() && s.fiber ? s.fiber->now : 0;
}

void *svc_play_held(void)
{
    return alive() ? s.kept : NULL;
}

void svc_play_drop(void)
{
    svc_room_return(s.kept);
    s.kept = NULL;
}

void play_end_app(void)
{
    if (alive())
        s3_play_stop();
}

svc_play_stats_t svc_play_stats(void)
{
    svc_play_stats_t out = s.stats;
    out.running = alive();
    if (s.fiber) {
        size_t peak = s3_fiber_peak(s.fiber);
        if (peak > out.peak)
            out.peak = (uint32_t)peak;
    }
    return out;
}
