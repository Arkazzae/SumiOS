/* os_play on the device. A list has a block of memory and a stream task on core 0, both there
 * only while it exists. The task owns the state machine and the source: a file through files.c, or
 * a stream over a plain socket or ESP-TLS. It writes the MP3 bytes into a separate ring,
 * which the sound task reads. Requests reach it through a queue.
 *
 * Nothing in the task waits for long. Names are looked up through lwIP's callback, sockets do not
 * block, and every wait is a select or a queue of at most POLL_MS. One step of a TLS handshake can
 * take longer: that is why pausing, stopping and stepping silence the sound from the caller's task
 * at once, and the task catches up. Nothing is logged: not a station, an address or a song. */
#include "system/play.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/lock.h>
#include <unistd.h>

#include "album.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "files.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lwip/dns.h"
#include "lwip/priv/tcpip_priv.h"
#include "lwip/sockets.h"
#include "package.h"
#include "player/http.h"
#include "player/icy.h"
#include "player/machine.h"
#include "player/playlist.h"
#include "player/tracks.h"
#include "player/url.h"
#include "radio/radio.h"
#include "sound.h"
#include "system/apps.h"
#include "system/services.h"

#define STALL_US (8 * 1000000LL) /* Without a byte while there is room: the connection is lost. */

enum {
    STACK = 7168,
    PRIORITY = 5, /* Below the sound task, above the radio task. */
    CORE = 0,
    QUEUE = 16,
    POLL_MS = 30,
    PIECE = 4096, /* Read from a source at a time. */
    LIST = 16384, /* Bytes of an .m3u or .pls that are read. */
    CAPS = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT,
};

_Static_assert((int)LIST <= (int)PLAYER_RING_SMALL && (int)PLAYER_REQUEST_MAX <= PLAYER_RING_SMALL,
               "the smaller ring also holds a list or request");

typedef enum { ASK_PLAY, ASK_PAUSE, ASK_RESUME, ASK_STEP, ASK_SEEK, ASK_STOP, FOUND, POKE } kind_t;

typedef struct {
    uint8_t kind;
    int32_t value;
    uint32_t ip; /* Of FOUND, 0 when the name was not found. */
} message_t;

/* Where an open source is. */
typedef enum { NONE, FILED, WIFI, LOOKUP, CONNECT, SECURE, SEND, HEAD, LISTED, BODY } step_t;

typedef struct {
    sound_music_t music;
    /* Written under the lock, by os_play. */
    player_tracks_t tracks;
    _Atomic uint32_t asked; /* Lists handed over, and the last one started. */
    uint32_t taken;
    _Atomic bool stopping;
    uint8_t first;
    bool compact; /* Requested ring preference for the next list. */
    char owner[16];              /* Id of the app, "" for the system. */
    const os_package_t *package; /* Its package in the view of the partition, or NULL. */
    TaskHandle_t task;

    /* The task's own. */
    player_t machine;
    player_http_t http;
    player_icy_t icy;
    player_url_t url;
    char address[OS_SOURCE_MAX + 1]; /* The stream that is open, after redirects and lists. */
    uint8_t step;
    bool moving, held, buffered, jumping;
    bool compact_ring, replace_ring;
    int fd;
    esp_tls_t *tls;
    uint32_t lookup, wifi_version;
    uint8_t wifi_state;
    size_t sent, request, list;
    int64_t heard_at; /* The last byte from the network. */
} play_t;

static _lock_t lock;
static play_t *block; /* The list, under the lock. */
static QueueHandle_t queue;
static play_facts_t facts; /* Under the lock. */
static void (*changed)(void);
static uint32_t lookups;       /* Counted for every name, so that a late answer is not taken. */
static uint32_t stream_unused; /* The least any stream task had left. */
static int64_t asked_at;

static const esp_tls_cfg_t secure = {.crt_bundle_attach = esp_crt_bundle_attach};

static int64_t now(void)
{
    return esp_timer_get_time();
}

static void post(kind_t kind, int32_t value)
{
    const message_t m = {.kind = (uint8_t)kind, .value = value};
    if (queue)
        xQueueSend(queue, &m, pdMS_TO_TICKS(POLL_MS));
}

void play_poke(void)
{
    const message_t m = {.kind = POKE};
    xQueueSend(queue, &m, 0);
}

static bool live(const play_t *p)
{
    return p->machine.live >> p->machine.track & 1;
}

static void drop_album(void);
static player_event_t no_room(play_t *p);

/* --- The facts --- */

static void publish(play_t *p)
{
    play_facts_t f;
    memset(&f, 0, sizeof f);
    const player_t *m = &p->machine;
    uint32_t heard = atomic_load(&p->music.heard) / PLAYER_RATE;
    f.state = m->state;
    f.why = m->why;
    f.track = m->track;
    f.live = live(p);
    f.seconds = f.live ? heard : p->music.seek + heard;
    f.length = f.live ? 0 : atomic_load(&p->music.length);
    memcpy(f.says, p->icy.says, sizeof f.says);
    _lock_acquire(&lock);
    memcpy(f.owner, p->owner, sizeof f.owner);
    f.count = p->tracks.count;
    if (m->track < f.count) {
        const os_track_t *t = &p->tracks.list[m->track];
        f.colour = t->colour;
        f.picture = t->picture;
        player_text(f.title, sizeof f.title, t->title, OS_TRACKS_TEXT);
        if (t->line)
            player_text(f.line, sizeof f.line, t->line, OS_TRACKS_TEXT);
    }
    f.version = facts.version;
    bool news = memcmp(&f, &facts, sizeof f) != 0;
    if (news) {
        if (f.track != facts.track || strcmp(f.says, facts.says) || f.state != OS_PLAYING)
            drop_album();
        f.version++;
        memcpy(&facts, &f, sizeof f);
    }
    _lock_release(&lock);
    if (news && changed)
        changed();
}

/* --- Sources --- */

/* The decoder and the ring need not fit in one free piece. Only the stream task changes the
 * storage after start, and only while the sound task has let go of it. */
static bool take_ring(player_ring_t *r, bool compact)
{
    uint32_t size = compact ? PLAYER_RING_SMALL : PLAYER_RING;
    uint8_t *data = heap_caps_malloc(size, CAPS);
    if (!data && !compact) {
        size = PLAYER_RING_SMALL;
        data = heap_caps_malloc(size, CAPS);
    }
    if (!data)
        return false;
    *r = (player_ring_t){.data = data, .capacity = size};
    return true;
}

static void detach(play_t *p)
{
    sound_music(NULL);
    p->music.seeking = false;
    atomic_store(&p->music.said, 0); /* A pending seek belonged to the old file. */
}

static void drop_ring(play_t *p)
{
    if (p->music.ring.data) {
        detach(p);
        heap_caps_free(p->music.ring.data);
        p->music.ring = (player_ring_t){0};
    }
}

static bool shrink_ring(player_ring_t *r)
{
    uint8_t *data = heap_caps_realloc(r->data, PLAYER_RING_SMALL, CAPS);
    if (data)
        *r = (player_ring_t){.data = data, .capacity = PLAYER_RING_SMALL};
    return data != NULL;
}

/* Wi-Fi itself may have used some of the room since the last check. Both checks come before
 * the first request, while the ring has no bytes of the new stream. */
static bool room_for_tls(play_t *p)
{
    if (radio_room(RADIO_NEED_TLS))
        return true;
    /* The app loader on the other core briefly reserves the largest free block. */
    vTaskDelay(1);
    if (radio_room(RADIO_NEED_TLS))
        return true;
    player_ring_t *r = &p->music.ring;
    if (r->capacity <= PLAYER_RING_SMALL)
        return false;
    detach(p);
    bool smaller = shrink_ring(r);
    sound_music(&p->music);
    return smaller && radio_room(RADIO_NEED_TLS);
}

static uint8_t *scratch(play_t *p)
{
    return p->music.ring.data; /* Not in the ring until written: free while a source starts. */
}

/* The sound task empties the ring and gets ready for what comes next. */
static void renew(play_t *p, uint32_t seek, bool keep)
{
    sound_music_t *m = &p->music;
    m->seek = seek;
    m->keep = keep;
    atomic_store(&m->end, false);
    uint32_t source = atomic_load(&m->source) + 1;
    atomic_store_explicit(&m->source, source, memory_order_release);
    sound_kick();
    while (atomic_load_explicit(&m->taken, memory_order_acquire) != source)
        vTaskDelay(1);
    p->buffered = false;
    p->jumping = seek && !keep;
}

static void shut(play_t *p)
{
    if (p->tls)
        esp_tls_conn_destroy(p->tls); /* It closes the socket. */
    else if (p->fd >= 0)
        close(p->fd);
    p->tls = NULL;
    p->fd = -1;
    p->request = 0; /* A partly sent request belonged to the old socket and its ring. */
    if (p->step == FILED)
        files_play_close();
    if (p->held)
        wifi_release();
    p->held = false;
    p->step = NONE;
    atomic_store(&p->music.sounds, false);
}

static player_event_t open_source(play_t *p)
{
    /* Only resize between sources, once the old socket and its ring are idle. */
    if (p->replace_ring) {
        drop_ring(p);
        p->replace_ring = false;
    }
    if (!p->music.ring.data) {
        if (!take_ring(&p->music.ring, p->compact_ring))
            return no_room(p);
        sound_music(&p->music);
    }
    bool moved = p->moving;
    p->moving = false;
    if (!moved) {
        _lock_acquire(&lock);
        if (p->taken != p->asked) {
            _lock_release(&lock);
            return PLAYER_TICK; /* The old index no longer names a source in this list. */
        }
        strcpy(p->address, p->tracks.list[p->machine.track].source);
        _lock_release(&lock);
    }
    player_http_start(&p->http);
    player_icy_start(&p->icy, 0);
    if (!live(p)) {
        if (!files_play_open(p->address, &p->music.size))
            return PLAYER_REFUSED;
        p->step = FILED;
        renew(p, p->machine.seek, false);
        return PLAYER_TICK;
    }
    if (!player_url(&p->url, p->address))
        return PLAYER_REFUSED;
    if (p->url.secure && !room_for_tls(p))
        return no_room(p);
    if (!p->held)
        wifi_hold();
    p->held = true;
    p->music.size = 0;
    renew(p, 0, false);
    p->step = WIFI;
    p->heard_at = now();
    return PLAYER_TICK;
}

/* A file starts again from its first frame, which says where the second asked for lies. */
static player_event_t seek_file(play_t *p)
{
    if (!files_play_seek(0))
        return PLAYER_LOST;
    renew(p, p->machine.seek, false);
    return PLAYER_TICK;
}

/* Carries out the PLAYER_DO_ bits. Returns what the source said at once, PLAYER_TICK for nothing.
 */
static player_event_t carry(play_t *p, unsigned todo)
{
    if (todo & PLAYER_DO_CLOSE)
        shut(p);
    if (todo & PLAYER_DO_OPEN)
        return open_source(p);
    if (todo & PLAYER_DO_SEEK)
        return seek_file(p);
    return PLAYER_TICK;
}

static void apply(play_t *p, unsigned todo)
{
    while (todo) {
        player_event_t e = carry(p, todo);
        todo = e == PLAYER_TICK ? 0 : player_event(&p->machine, e, 0, now());
    }
    p->moving = false; /* Also when the machine gave up instead of following. */
    if (atomic_exchange(&p->music.sounds, player_sounds(&p->machine)) != player_sounds(&p->machine))
        sound_kick();
    /* A paused file keeps its bytes. A closed source only needs its list to resume. Keep the
     * ring across quick changes of station, but give it back on a long pause, failure or end. */
    if (!p->machine.open && p->machine.state != OS_STARTING)
        drop_ring(p);
}

static void feed(play_t *p, player_event_t e, int32_t value)
{
    apply(p, player_event(&p->machine, e, value, now()));
}

/* --- The network --- */

static __attribute__((noinline)) uint8_t wifi_state(play_t *p)
{
    wifi_facts_t f; /* 1.4 KB, so only in this frame. */
    f.version = p->wifi_version;
    if (wifi_facts(&f)) {
        p->wifi_version = f.version;
        p->wifi_state = f.state;
    }
    return p->wifi_state;
}

typedef struct {
    struct tcpip_api_call_data call;
    const char *name;
    uint32_t number;
} lookup_t;

/* In lwIP's task. The queue stays when the stream task is gone. */
static void found(const char *name, const ip_addr_t *addr, void *number)
{
    const message_t m = {.kind = FOUND,
                         .value = (int32_t)(uintptr_t)number,
                         .ip = addr ? ip4_addr_get_u32(ip_2_ip4(addr)) : 0};
    xQueueSend(queue, &m, 0);
}

static err_t look_up(struct tcpip_api_call_data *call)
{
    lookup_t *l = (lookup_t *)call;
    void *number = (void *)(uintptr_t)l->number;
    ip_addr_t addr;
    err_t e = dns_gethostbyname(l->name, &addr, found, number);
    if (e != ERR_INPROGRESS)
        found(l->name, e == ERR_OK ? &addr : NULL, number);
    return ERR_OK;
}

static player_event_t connect_to(play_t *p, uint32_t ip)
{
    struct sockaddr_in to = {
        .sin_family = AF_INET, .sin_port = htons(p->url.port), .sin_addr.s_addr = ip};
    p->fd = socket(AF_INET, SOCK_STREAM, 0);
    if (p->fd < 0)
        return PLAYER_LOST;
    fcntl(p->fd, F_SETFL, fcntl(p->fd, F_GETFL, 0) | O_NONBLOCK);
    if (connect(p->fd, (struct sockaddr *)&to, sizeof to) && errno != EINPROGRESS)
        return PLAYER_LOST;
    p->step = CONNECT;
    return PLAYER_TICK;
}

/* Waits up to POLL_MS for the socket. */
static bool ready(int fd, bool write)
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET(fd, &set);
    struct timeval wait = {.tv_usec = POLL_MS * 1000};
    return select(fd + 1, write ? NULL : &set, write ? &set : NULL, NULL, &wait) > 0;
}

/* Bytes, 0 for none yet, -1 when the server closed, -2 when it failed. */
static int receive(play_t *p, uint8_t *to, size_t size)
{
    if (p->tls) {
        if (esp_tls_get_bytes_avail(p->tls) <= 0 && !ready(p->fd, false))
            return 0;
        ssize_t n = esp_tls_conn_read(p->tls, to, size);
        if (n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE)
            return 0;
        return n > 0 ? (int)n : n ? -2 : -1;
    }
    if (!ready(p->fd, false))
        return 0;
    ssize_t n = recv(p->fd, to, size, 0);
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
        return 0;
    return n > 0 ? (int)n : n ? -2 : -1;
}

static player_event_t handshake(play_t *p)
{
    if (!p->tls) {
        if (!room_for_tls(p) || !(p->tls = esp_tls_init()))
            return no_room(p);
        /* The socket is connected already, so ESP-TLS starts at the handshake. */
        esp_tls_set_conn_sockfd(p->tls, p->fd);
        esp_tls_set_conn_state(p->tls, ESP_TLS_CONNECTING);
    }
    int r =
        esp_tls_conn_new_async(p->url.host, (int)strlen(p->url.host), p->url.port, &secure, p->tls);
    if (r < 0)
        return PLAYER_LOST;
    if (r == 0)
        ready(p->fd, false);
    else
        p->step = SEND;
    return PLAYER_TICK;
}

static player_event_t send_request(play_t *p)
{
    if (!p->request) {
        p->request = player_request((char *)scratch(p), PLAYER_REQUEST_MAX, &p->url);
        p->sent = 0;
        if (!p->request)
            return PLAYER_REFUSED;
    }
    const uint8_t *from = scratch(p) + p->sent;
    ssize_t n = p->tls ? esp_tls_conn_write(p->tls, from, p->request - p->sent)
                       : send(p->fd, from, p->request - p->sent, 0);
    if (n > 0)
        p->sent += (size_t)n;
    else if (p->tls ? n != ESP_TLS_ERR_SSL_WANT_READ && n != ESP_TLS_ERR_SSL_WANT_WRITE
                    : errno != EAGAIN && errno != EWOULDBLOCK)
        return PLAYER_LOST;
    else
        ready(p->fd, true);
    if (p->sent == p->request) {
        p->request = 0;
        p->step = HEAD;
        p->heard_at = now();
    }
    return PLAYER_TICK;
}

/* The first stream of a list that has been read. A secure list leads only to a secure stream. */
static player_event_t from_list(play_t *p)
{
    player_list_t l;
    char name[1];
    player_list_open(&l, (const char *)scratch(p), p->list);
    if (!player_list_next(&l, p->address, sizeof p->address, name, sizeof name) ||
        (p->url.secure && strncmp(p->address, "https://", 8)))
        return PLAYER_REFUSED;
    p->moving = true;
    return PLAYER_MOVED;
}

static player_event_t sound_in(play_t *p, uint8_t *at, size_t n)
{
    n = player_http_body(&p->http, at, n);
    if (p->http.bad)
        return PLAYER_LOST;
    if (p->step == LISTED) {
        p->list += n;
        return p->list < LIST ? PLAYER_TICK : from_list(p);
    }
    player_ring_wrote(&p->music.ring, player_icy_strip(&p->icy, at, n));
    return PLAYER_TICK;
}

static player_event_t head(play_t *p, uint8_t *at, size_t n)
{
    size_t used = player_http_head(&p->http, at, n);
    if (!p->http.done && !p->http.bad)
        return PLAYER_TICK;
    if (!player_url_whole(p->http.location, sizeof p->http.location, &p->url))
        return PLAYER_REFUSED;
    player_event_t verdict = player_http_verdict(&p->http, p->url.secure);
    if (verdict == PLAYER_MOVED) {
        strcpy(p->address, p->http.location);
        p->moving = true;
    }
    if (verdict != PLAYER_TICK)
        return verdict;
    n -= used;
    if (p->http.type == PLAYER_TYPE_LIST) {
        p->step = LISTED;
        p->list = 0;
        memmove(scratch(p), at + used, n);
        return sound_in(p, scratch(p), n);
    }
    memmove(at, at + used, n);
    player_icy_start(&p->icy, p->http.metaint);
    p->step = BODY;
    return sound_in(p, at, n);
}

/* The server is done. A list is read, and a stream plays out what it has, then counts as lost. */
static player_event_t over(play_t *p)
{
    if (p->step == LISTED)
        return from_list(p);
    if (p->step != BODY || !player_ring_used(&p->music.ring))
        return PLAYER_ENDED;
    atomic_store_explicit(&p->music.end, true, memory_order_release);
    return PLAYER_TICK;
}

static player_event_t take(play_t *p)
{
    uint8_t *at;
    size_t room;
    if (atomic_load(&p->music.end))
        return PLAYER_TICK;
    if (p->step == LISTED) {
        at = scratch(p) + p->list;
        room = LIST - p->list;
    } else {
        room = player_ring_room(&p->music.ring, &at);
    }
    if (!room) {
        p->heard_at = now(); /* Not waiting for the server. */
        return PLAYER_TICK;
    }
    int n = receive(p, at, room < PIECE ? room : PIECE);
    if (n == -1)
        return p->step == HEAD ? PLAYER_LOST : over(p);
    if (n < 0 || (!n && now() - p->heard_at > STALL_US))
        return PLAYER_LOST;
    if (!n)
        return PLAYER_TICK;
    p->heard_at = now();
    player_event_t e = p->step == HEAD ? head(p, at, (size_t)n) : sound_in(p, at, (size_t)n);
    return e == PLAYER_TICK && p->http.over ? over(p) : e;
}

static player_event_t stream(play_t *p)
{
    /* Until it is online, a failure may still be that of an earlier attempt: the machine's time
     * limit decides. */
    uint8_t wifi = wifi_state(p);
    if (p->step > LOOKUP && wifi != RADIO_ONLINE)
        return PLAYER_LOST;
    switch (p->step) {
    case WIFI: {
        if (wifi != RADIO_ONLINE)
            return PLAYER_TICK;
        p->step = LOOKUP;
        p->lookup = ++lookups;
        lookup_t l = {.name = p->url.host, .number = p->lookup};
        tcpip_api_call(look_up, &l.call);
        return PLAYER_TICK;
    }
    case CONNECT: {
        if (!ready(p->fd, true))
            return PLAYER_TICK;
        int error = 0;
        socklen_t size = sizeof error;
        if (getsockopt(p->fd, SOL_SOCKET, SO_ERROR, &error, &size) || error)
            return PLAYER_LOST;
        p->step = p->url.secure ? SECURE : SEND;
        return PLAYER_TICK;
    }
    case SECURE:
        return handshake(p);
    case SEND:
        return send_request(p);
    case HEAD:
    case LISTED:
    case BODY:
        return take(p);
    default:
        return PLAYER_TICK; /* LOOKUP waits for FOUND. */
    }
}

/* --- Files --- */

static player_event_t read_file(play_t *p)
{
    uint8_t *at;
    size_t room = player_ring_room(&p->music.ring, &at);
    if (!room || atomic_load(&p->music.end))
        return PLAYER_TICK;
    int n = files_play_read(at, room < PIECE ? room : PIECE);
    if (n < 0)
        return PLAYER_LOST;
    player_ring_wrote(&p->music.ring, (size_t)n);
    if (!n)
        atomic_store_explicit(&p->music.end, true, memory_order_release);
    return PLAYER_TICK;
}

/* --- The task --- */

/* What the sound task said. */
static void heard(play_t *p)
{
    sound_music_t *m = &p->music;
    uint32_t said = atomic_exchange(&m->said, 0);
    if (said & SOUND_JUMP) {
        if (files_play_seek(m->jump))
            renew(p, m->seek, true);
        else
            feed(p, PLAYER_LOST, 0);
    } else if (said & SOUND_NOT_MP3) {
        feed(p, PLAYER_NOT_MP3, 0);
    } else if (said & SOUND_DRAINED) {
        feed(p, PLAYER_ENDED, 0);
    } else if (said & SOUND_EMPTY) {
        p->buffered = false;
        feed(p, PLAYER_EMPTY, 0);
    }
}

static void pump(play_t *p)
{
    if (p->step == NONE)
        return;
    player_event_t e = p->step == FILED ? read_file(p) : stream(p);
    if (e != PLAYER_TICK) {
        feed(p, e, 0);
        return;
    }
    bool full = player_ring_used(&p->music.ring) >= PLAYER_RING_START || atomic_load(&p->music.end);
    if (!p->buffered && !p->jumping && full && (p->step == FILED || p->step == BODY)) {
        p->buffered = true;
        feed(p, PLAYER_BUFFERED, 0);
    }
}

/* How long to wait for a request: not at all while the source moves, which waits by itself, and
 * at most POLL_MS while one is open, for the seconds and the radio. */
static TickType_t patience(play_t *p)
{
    uint8_t *at;
    bool room = p->step != NONE && player_ring_room(&p->music.ring, &at) > 0;
    bool moves = !atomic_load(&p->music.end) &&
                 (p->step == FILED ? room : p->step >= CONNECT && (p->step < HEAD || room));
    if (moves)
        return 0;
    int64_t due = p->machine.due, limit = p->step != NONE ? now() + POLL_MS * 1000 : INT64_MAX;
    due = due < limit ? due : limit;
    if (due == INT64_MAX)
        return portMAX_DELAY;
    int64_t wait = due - now();
    return wait > 0 ? pdMS_TO_TICKS((wait + 999) / 1000) : 0;
}

/* Gives the block up unless another list came meanwhile. */
static bool leave(play_t *p)
{
    _lock_acquire(&lock);
    bool more = p->asked != p->taken;
    if (!more) {
        drop_album();
        block = NULL;
        uint32_t version = facts.version;
        memset(&facts, 0, sizeof facts);
        facts.version = version + 1;
        uint32_t unused = (uint32_t)uxTaskGetStackHighWaterMark(NULL);
        stream_unused = stream_unused && stream_unused < unused ? stream_unused : unused;
    }
    _lock_release(&lock);
    if (!more && changed)
        changed();
    return !more;
}

static void handle(play_t *p, const message_t *m)
{
    switch (m->kind) {
    case ASK_PLAY: {
        _lock_acquire(&lock);
        bool fresh = p->taken != p->asked;
        p->taken = p->asked;
        int first = p->first, count = p->tracks.count;
        if (fresh && p->compact_ring != p->compact) {
            p->compact_ring = p->compact;
            p->replace_ring = true;
        }
        uint32_t all = p->tracks.live;
        _lock_release(&lock);
        if (fresh)
            apply(p, player_start(&p->machine, count, all, first, now()));
        break;
    }
    case ASK_PAUSE:
        feed(p, PLAYER_PAUSE, 0);
        break;
    case ASK_RESUME:
        feed(p, PLAYER_RESUME, 0);
        break;
    case ASK_STEP:
        feed(p, PLAYER_STEP, m->value);
        break;
    case ASK_SEEK:
        feed(p, PLAYER_SEEK, m->value);
        break;
    case FOUND:
        if (p->step == LOOKUP && (uint32_t)m->value == p->lookup)
            feed(p, m->ip ? connect_to(p, m->ip) : PLAYER_LOST, 0);
        break;
    default:
        break; /* POKE only wakes the task. */
    }
}

static void run(void *arg)
{
    play_t *p = arg;
    p->fd = -1;
    sound_music(&p->music);
    for (;;) {
        message_t m;
        for (TickType_t wait = patience(p); xQueueReceive(queue, &m, wait); wait = 0)
            handle(p, &m);
        /* Even a full queue wakes the task. Recover a replacement list or stop whose wake-up
         * could not fit, so neither the stream task nor its buffers are left behind. */
        if (p->taken != p->asked)
            handle(p, &(message_t){.kind = ASK_PLAY});
        if (p->stopping) {
            feed(p, PLAYER_STOP, 0);
            if (leave(p))
                break;
            continue;
        }
        heard(p);
        pump(p);
        if (now() >= p->machine.due)
            feed(p, PLAYER_TICK, 0);
        publish(p);
    }
    heap_caps_free(p);
    vTaskDelete(NULL);
}

/* --- The calls --- */

/* An app's picture where it stays readable after the app closed: in the view of its package. */
static const os_picture_t *kept(const os_package_t *app, const os_picture_t *picture)
{
    if (!app || !picture)
        return app ? NULL : picture;
    uintptr_t at = (uintptr_t)picture - OS_APP_DATA;
    if (at >= app->size || app->size - at < sizeof *picture)
        return NULL;
    return (const os_picture_t *)(const void *)((const uint8_t *)app + at);
}

static bool start(play_t *p)
{
    player_ring_t *r = &p->music.ring;
    p->compact_ring = p->compact;
    if (!take_ring(r, p->compact_ring))
        return false;
    xQueueReset(queue);
    do {
        if (xTaskCreatePinnedToCore(run, "stream", STACK, p, PRIORITY, &p->task, CORE) == pdPASS)
            return true;
    } while (r->capacity > PLAYER_RING_SMALL && shrink_ring(r));
    heap_caps_free(r->data);
    return false;
}

static bool play_list(const os_track_t *tracks, int count, int first, bool compact, bool web)
{
    static StaticQueue_t room;
    static uint8_t messages[QUEUE * sizeof(message_t)];
    app_hold();
    const os_package_t *app = web ? NULL : apps_mapped();
    sound_start();
    _lock_acquire(&lock);
    if (!queue)
        queue = xQueueCreateStatic(QUEUE, sizeof(message_t), messages, &room);
    play_t *p = block;
    if (!p)
        p = heap_caps_calloc(1, sizeof *p, CAPS);
    bool ok = p && first >= 0 && first < count && player_tracks_copy(&p->tracks, tracks, count);
    if (ok) {
        for (int i = 0; i < count; i++)
            p->tracks.list[i].picture = kept(app, p->tracks.list[i].picture);
        memset(p->owner, 0, sizeof p->owner);
        if (app)
            memcpy(p->owner, app->id, sizeof p->owner);
        if (web) strcpy(p->owner, "nami");
        p->package = app;
        p->first = (uint8_t)first;
        p->compact = compact;
        p->stopping = false;
        drop_album();
        p->asked++;
        atomic_store(&p->music.sounds, false);
        sound_kick();
        asked_at = now();
    }
    if (p && !block && !(ok = ok && start(p)))
        heap_caps_free(p);
    else if (ok)
        block = p;
    _lock_release(&lock);
    if (ok)
        post(ASK_PLAY, 0);
    app_release();
    return ok;
}

bool os_play(const os_track_t *tracks, int count, int first)
{
    return play_list(tracks, count, first, false, false);
}

bool play_nami(const os_track_t *tracks, int count, int first)
{
    return play_list(tracks, count, first, true, true);
}

bool os_play_compact(const os_track_t *tracks, int count, int first)
{
    return play_list(tracks, count, first, true, false);
}

/* Whether the list belongs to the app that asks. Under the lock. */
static bool mine(void)
{
    const os_package_t *app = apps_mapped();
    char id[16] = {0};
    if (app)
        memcpy(id, app->id, sizeof id);
    return block && !memcmp(block->owner, id, sizeof id);
}

/* One request and one result at most. The worker holds only its own URL and pixels.
 * A new list, station or title revokes its ticket even if the same song returns. */
static uint16_t *thumbnail;
static bool busy, cancelled;
static unsigned misses;
static int64_t next_search, released_at;

static player_event_t no_room(play_t *p)
{
    _lock_acquire(&lock);
    player_event_t e = album_pressure(live(p), busy, released_at, now());
    _lock_release(&lock);
    return e;
}

static void drop_album(void)
{
    cancelled = true;
    misses = 0;
    if (!busy && thumbnail) {
        free(thumbnail);
        thumbnail = NULL;
    }
}

static bool current_album(void)
{
    _lock_acquire(&lock);
    bool ok = !cancelled;
    _lock_release(&lock);
    return ok;
}

static void fetch_album(void *arg)
{
    uint16_t *pixels = album_fetch(arg, current_album);
    free(arg);
    _lock_acquire(&lock);
    busy = false;
    released_at = now();
    if (cancelled)
        free(pixels);
    else if (pixels)
        thumbnail = pixels;
    else {
        /* One retry after a minute, then remember the miss until the title changes. */
        next_search = now() + (++misses >= 2 ? 15000000 : 60000000);
    }
    _lock_release(&lock);
    vTaskDelete(NULL);
}

bool os_play_album(const os_playing_t *expected, uint16_t *out)
{
    bool ready = false;
    app_hold();
    _lock_acquire(&lock);
    if (!mine())
        goto done;
    if (!expected) {
        drop_album();
        goto done;
    }
    if (memcmp(block->owner, facts.owner, sizeof facts.owner) ||
        busy || block->stopping || block->asked != block->taken || !facts.live ||
        facts.state != OS_PLAYING || facts.track != expected->track ||
        strncmp(facts.says, expected->says, sizeof facts.says))
        goto done;
    if (thumbnail) {
        if (out)
            memcpy(out, thumbnail, ALBUM_PIXELS);
        ready = true;
    } else if (misses < 2 && now() >= next_search && radio_room(RADIO_NEED_TLS + ALBUM_WORK)) {
        char *url = malloc(ALBUM_URL);
        if (!url)
            goto done;
        cancelled = false;
        if (album_query(url, facts.says)) {
            next_search = now() + 15000000;
            busy = true;
            if (xTaskCreatePinnedToCore(fetch_album, "album", ALBUM_STACK, url, 2, NULL, 0) ==
                pdPASS)
                goto done;
            busy = false;
        } else {
            misses = 2;
        }
        free(url);
    }
done:
    _lock_release(&lock);
    app_release();
    return ready;
}

/* Silences the music at once when the request does, then asks the task. */
static void control(kind_t kind, int32_t value, bool owned)
{
    _lock_acquire(&lock);
    bool ok = block && (!owned || mine());
    if (ok && kind != ASK_RESUME && kind != ASK_SEEK) {
        if (kind == ASK_STOP)
            block->stopping = true;
        atomic_store(&block->music.sounds, false);
        sound_kick();
    }
    _lock_release(&lock);
    if (ok && kind == ASK_STOP)
        play_poke();
    else if (ok)
        post(kind, value);
}

bool os_playing(os_playing_t *out)
{
    app_hold();
    _lock_acquire(&lock);
    bool ok = mine();
    if (ok) {
        *out = (os_playing_t){.state = facts.state,
                              .why = facts.why,
                              .track = facts.track,
                              .live = facts.live,
                              .seconds = facts.seconds,
                              .length = facts.length};
        memcpy(out->says, facts.says, sizeof out->says);
    }
    _lock_release(&lock);
    app_release();
    return ok;
}

void os_pause(bool pause)
{
    app_hold();
    control(pause ? ASK_PAUSE : ASK_RESUME, 0, true);
    app_release();
}

void os_step(int by)
{
    app_hold();
    control(ASK_STEP, by, true);
    app_release();
}

void os_play_seek(uint32_t seconds)
{
    app_hold();
    control(ASK_SEEK, seconds < INT32_MAX ? (int32_t)seconds : INT32_MAX, true);
    app_release();
}

void os_stop(void)
{
    app_hold();
    control(ASK_STOP, 0, true);
    app_release();
}

/* --- For home --- */

void play_start(void (*call)(void))
{
    changed = call;
}

bool play_facts(play_facts_t *out)
{
    _lock_acquire(&lock);
    bool news = out->version != facts.version;
    if (news)
        *out = facts;
    _lock_release(&lock);
    return news;
}

void play_pause(bool pause)
{
    control(pause ? ASK_PAUSE : ASK_RESUME, 0, false);
}

void play_step(int by)
{
    control(ASK_STEP, by, false);
}

void play_stop(void)
{
    control(ASK_STOP, 0, false);
}

void play_forget(const void *from, uint32_t size)
{
    uintptr_t start = (uintptr_t)from;
    _lock_acquire(&lock);
    play_t *p = block;
    bool gone = p && p->package && (uintptr_t)p->package - start < size;
    if (gone) {
        for (int i = 0; i < p->tracks.count; i++)
            p->tracks.list[i].picture = NULL;
        p->package = NULL;
        facts.picture = NULL;
        facts.version++;
    }
    _lock_release(&lock);
    if (gone) {
        control(ASK_STOP, 0, false);
        if (changed)
            changed();
    }
}

/* --- For tests --- */

void play_silent(unsigned queue_ms)
{
    sound_silent(queue_ms);
}

void play_stats(play_stats_t *out, bool reset)
{
    sound_stats_t s;
    sound_stats(&s, reset);
    _lock_acquire(&lock);
    uint32_t unused = block ? (uint32_t)uxTaskGetStackHighWaterMark(block->task) : 0;
    unused = stream_unused && (!unused || stream_unused < unused) ? stream_unused : unused;
    *out = (play_stats_t){.frames = s.frames,
                          .mean = s.frames ? (uint32_t)(s.cycles / s.frames) : 0,
                          .worst = s.worst,
                          .late = s.late,
                          .sound_unused = s.unused,
                          .stream_unused = unused,
                          .asked = asked_at,
                          .first = s.first};
    _lock_release(&lock);
}
