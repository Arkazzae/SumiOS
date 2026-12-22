/* QEMU only. The release Weather, News and Nami services and the chat
 * service on the native service layer and IPv4 stack, end to end, with
 * nothing leaving the machine.
 *
 * First there is no service link, as on the Cardputer today, and Weather
 * must report offline. Then the OpenCores MAC that QEMU emulates becomes
 * the service link: a lease from slirp, the time from an SNTP server the
 * runner answers, the Weather host from the runner's resolver and the
 * forecast over TLS from the runner's HTTPS server through guestfwd, then
 * two feeds, a Subsonic album list, cover and play list, the first track
 * of that list streamed into the native player, a streamed chat answer
 * from the same server under their own test names, and an ICY radio
 * stream over plain HTTP decoded to the speaker's samples. The
 * runner passes restrict=on, so slirp forwards nothing else, and its
 * lease then names no router and no DNS server. SVC_TEST_NET fills in
 * both. The CA is made for each build and trusted only through
 * SVC_TEST_TRUST. The seed is fixed: fine for a test image, nowhere else.
 * After Mail and FTP, GitHub's jobs reach the same server as
 * api.github.com, and Docker's a daemon on port 2376 of the forward
 * address over mutual TLS with the build's Docker CA and client.
 *
 * The loop is the runtime's in small: one scheduler task for svc_net_run,
 * armed by svc_net_arm, with s3_idle_until in between. */
#include <string.h>
#include "boot/uart.h"
#include "boot/loader/trial.h"
#include "clock.h"
#include "fiber.h"
#include "scheduler.h"
#include "store.h"
#include "ip/opencores.h"
#include "svc/net.h"
#include "svc/room.h"
#include "svc/svc.h"
#include "svc/system.h"
#include "svc/tasks.h"
#include "system/services.h"
#include "sumios/chat.h"
#include "sumios/connect.h"
#include "sumios/weather.h"
#include "svc/glue.h"
#include "card/files.h"
#include "../tests/ram_card.h"
#include "apps.h"
#include "app/asks.h"
#include "svc/access.h"
#include "svc/rules.h"
#include "radio/radio.h"
#include "freertos/task.h"
#include "ca.h"
#include "i2s.h"
#include "playback.h"
#include "svc/play.h"
#include "sumios/play.h"
#include "sumios/vpn.h"
#include "player/resample.h"

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define ROUTER (10u << 24 | 2u << 8 | 2u)    /* slirp's host alias, which forwards nothing here */
#define RESOLVER (10u << 24 | 2u << 8 | 53u) /* the runner's DNS and SNTP responder */
enum { WAIT = 60000 };

static struct {
    oeth_t eth;
    s3_task_t task;
    s3_clock_t clock;
    unsigned per_ms;
    int64_t wall;
    bool known;
} g;

static uint32_t now(void)
{
    uint32_t v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    return s3_clock_update(&g.clock, v, g.per_ms);
}

/* ---- Platform hooks ---------------------------------------------------- */

static void set_time(void *context, int64_t utc_us)
{
    (void)context;
    g.wall = utc_us - (int64_t)now() * 1000;
    g.known = true;
}

int64_t svc_utc(void)
{
    return g.known ? (g.wall + (int64_t)now() * 1000) / 1000000 : 0;
}

void svc_random(void *out, size_t size)
{
    ip_random(svc_net_stack(), out, size);
}

/* ---- Output ------------------------------------------------------------ */

typedef struct {
    char text[256];
    unsigned size;
} line_t;

static void put(line_t *l, const char *s)
{
    while (*s && l->size < sizeof l->text - 2)
        l->text[l->size++] = *s++;
}

static void number(line_t *l, int64_t v)
{
    char d[24];
    unsigned k = 0;
    uint64_t u = v < 0 ? (uint64_t)-v : (uint64_t)v;
    do {
        d[k++] = (char)('0' + u % 10);
        u /= 10;
    } while (u);
    if (v < 0)
        d[k++] = '-';
    put(l, " ");
    while (k) {
        char c[2] = {d[--k], 0};
        put(l, c);
    }
}

static void hex(line_t *l, uint32_t v)
{
    char c[10] = " ";
    for (unsigned i = 0; i < 8; ++i)
        c[1 + i] = "0123456789abcdef"[v >> (28 - 4 * i) & 15];
    c[9] = 0;
    put(l, c);
}

static void say(line_t *l)
{
    l->text[l->size++] = '\n';
    l->text[l->size] = 0;
    emit(l->text);
}

static bool fail(const char *why)
{
    emit(why);
    return false;
}

/* ---- The runtime's loop ------------------------------------------------ */

static void turn(void)
{
    uint32_t t = now();
    svc_net_arm(&g.task, t);
    uint32_t wait = s3_wait(&g.task, 1, t);
    if (!wait) {
        s3_run(&g.task, 1, NULL, t);
        return;
    }
    /* Nothing is due: sleep until the next millisecond that is. */
    if (wait > 50)
        wait = 50;
    s3_idle_until(g.clock.boundary + wait * g.per_ms);
}

static bool loading(void)
{
    os_forecast_t f;
    return os_weather_read(&f) == OS_WEATHER_LOADING;
}

static bool until(bool (*busy)(void), bool want_busy, uint32_t limit)
{
    for (uint32_t start = now(); busy() == want_busy;) {
        turn();
        if (now() - start > limit)
            return false;
    }
    return true;
}

static const os_place_t warsaw = {"Warsaw", 52229, 21012};

/* No link carries services yet: Weather ends offline, nothing leaks. */
static bool offline(void)
{
    uint32_t start = now();
    if (!os_weather_request(&warsaw) || !until(loading, true, WAIT))
        return fail("!svc-offline-stuck\n");
    os_forecast_t f;
    if (os_weather_read(&f) != OS_WEATHER_OFFLINE || f.first || svc_heap_used() || svc_wifi_holds())
        return fail("!svc-offline\n");
    line_t l = {0};
    put(&l, "@svc-offline");
    number(&l, now() - start);
    say(&l);
    return true;
}

static bool lease(void)
{
    if (!oeth_open(&g.eth))
        return fail("!open-eth\n");
    g.eth.link.up = true;
    svc_net_test_route(ROUTER, RESOLVER);
    if (!svc_net_attach(&g.eth.link, now()))
        return fail("!svc-attach\n");
    if (!until(svc_net_online, false, WAIT))
        return fail("!svc-lease\n");
    const dhcp_t *d = svc_net_lease();
    line_t l = {0};
    put(&l, "@svc-lease");
    hex(&l, d->address);
    hex(&l, d->mask);
    hex(&l, d->router);
    hex(&l, d->dns[0]);
    hex(&l, g.eth.link.gateway);
    say(&l);
    return true;
}

static bool synced(void)
{
    if (!until(svc_net_clock_set, false, WAIT) || !g.known)
        return fail("!svc-time\n");
    line_t l = {0};
    put(&l, "@svc-time");
    number(&l, svc_utc());
    say(&l);
    return true;
}

static bool weather(void)
{
    svc_trust_test_ca(test_ca, sizeof test_ca);
    uint32_t start = now();
    if (!os_weather_request(&warsaw) || !until(loading, true, WAIT))
        return fail("!svc-weather-stuck\n");
    os_forecast_t f;
    if (os_weather_read(&f) != OS_WEATHER_IDLE || !weather_changed())
        return fail("!svc-weather\n");
    line_t l = {0};
    put(&l, "@svc-weather");
    number(&l, now() - start);
    number(&l, f.first);
    for (unsigned i = 0; i < OS_WEATHER_HOURS; ++i) {
        number(&l, f.hours[i].temperature);
        number(&l, f.hours[i].rain);
        number(&l, f.hours[i].code);
    }
    put(&l, " ");
    put(&l, f.place.name);
    say(&l);

    /* The forecast went into the native store through the NVS adapter. */
    os_forecast_t saved;
    size_t n = s3_app_load("!weather", "forecast1", &saved, sizeof saved);
    if (n != sizeof saved || memcmp(&saved, &f, sizeof f))
        return fail("!svc-saved\n");
    const s3_fiber_t *fiber = svc_task(0);
    l = (line_t){0};
    put(&l, "@svc-peak");
    number(&l, s3_fiber_peak(fiber));
    number(&l, fiber->size);
    number(&l, svc_heap_used());
    number(&l, svc_heap_failures());
    say(&l);
    /* The room's stated margin: the stack is at least 1.5 times the peak. */
    if (s3_fiber_peak(fiber) * 3 / 2 > fiber->size)
        return fail("!svc-margin\n");
    return fiber->state == S3_FIBER_DONE && !svc_heap_used() && !svc_heap_failures() &&
           !svc_wifi_holds();
}

/* Stands for the app page above an open app, lent to the room: a second
 * task's stack, a job with its answer, the direct services' blocks, chat's
 * request and answer, Mail's message block or FTP's data connection. 48
 * KiB holds Nami's cover job (its answer 18,432, the accounts 4,896, the
 * reader 2,460 and the picture 16,384), more than Nami leaves. */
static _Alignas(16) uint8_t tail[48 * 1024];

/* ---- The player ---------------------------------------------------------- */

/* Six seconds of a station. */
enum { RADIO_SAMPLES = 6 * PLAYER_RATE };

static inline uint32_t cycles(void)
{
    uint32_t v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    return v;
}

/* What reached the speaker, and where the guest's cycles went. */
static struct {
    uint32_t samples, hash, underruns, blocks_due, start;
    uint32_t decode, service, idle;
    uint8_t last;
} heard;

/* The runtime's loop with the speaker in it: the service task when it is
 * due, the player until it has nothing to do, then one block of 256
 * samples for every 256/44,100 s of guest time, as I2S would take them. */
static void listen(void)
{
    uint32_t t = now(), c = cycles();
    svc_net_arm(&g.task, t);
    if (!s3_wait(&g.task, 1, t))
        s3_run(&g.task, 1, NULL, t);
    uint32_t d = cycles();
    heard.service += d - c;
    s3_play_time((int64_t)now() * 1000);
    /* The player's own wait, in ms: 0 while it has more to do. */
    int rest = 0;
    for (int i = 0; i < 64 && s3_play_pending() && !(rest = s3_play_step()); ++i) {}
    c = cycles();
    heard.decode += c - d;
    uint32_t due = (uint32_t)((uint64_t)(now() - heard.start) * PLAYER_RATE / 1000 / S3_FRAMES);
    for (; heard.blocks_due < due; ++heard.blocks_due) {
        int16_t block[S3_FRAMES];
        if (!s3_play_output(block))
            continue;
        for (unsigned i = 0; i < S3_FRAMES; ++i)
            heard.hash = (heard.hash ^ (uint16_t)block[i]) * 16777619u;
        heard.samples += S3_FRAMES;
    }
    if (s3_play->state != heard.last) {
        if (heard.last == OS_PLAYING && s3_play->state == OS_STARTING)
            ++heard.underruns;
        heard.last = s3_play->state;
    }
    /* Sleep until the player, the service task or the next block is due,
     * at most 2 ms, as the runtime sleeps between its tasks. */
    t = now();
    uint32_t wait = s3_wait(&g.task, 1, t);
    if (s3_play_pending() && (uint32_t)rest < wait)
        wait = (uint32_t)rest;
    if (wait > 2)
        wait = 2;
    if (wait) {
        uint32_t i = cycles();
        s3_idle_until(g.clock.boundary + wait * g.per_ms);
        heard.idle += cycles() - i;
    }
}

static void listen_start(void)
{
    heard = (typeof(heard)){.hash = 2166136261u, .start = now(), .last = s3_play->state};
}

static bool stream_done(void)
{
    return !svc_play_stats().running;
}

/* Stop and let the stream fiber leave, keeping the speaker going. */
static bool stop_stream(void)
{
    s3_play_stop();
    for (uint32_t start = now(); !stream_done();) {
        listen();
        if (now() - start > WAIT)
            return false;
    }
    return true;
}

/* Nami's first chosen track: its head and first frames over TLS, until
 * the player plays it. */
static bool nami_stream(void)
{
    listen_start();
    uint32_t start = now();
    while (s3_play->state != OS_PLAYING && s3_play->state != OS_BROKEN) {
        listen();
        if (now() - start > WAIT)
            return fail("!svc-nami-stream-stuck\n");
    }
    svc_play_stats_t st = svc_play_stats();
    line_t l = {0};
    put(&l, "@svc-nami-stream");
    number(&l, now() - start);
    number(&l, s3_play->state);
    number(&l, s3_play->track);
    number(&l, st.ring);
    number(&l, st.block);
    if (!stop_stream())
        return fail("!svc-nami-stop\n");
    number(&l, svc_play_stats().peak);
    say(&l);
    return s3_play->state == OS_SILENT;
}

/* A station over plain HTTP with ICY names every 8,000 bytes: six
 * seconds of the speaker's samples, hashed for the runner to compare
 * with its own decode, the title, the ring Radio's page holds, the
 * stream fiber's deepest stack and the guest cycles per audio second
 * spent decoding, in the service task (network, TCP and the stream
 * fiber) and idle. */
static bool radio_stream(void)
{
    os_track_t t = {.source = "http://radio.example.test/icy", .title = "Test Radio"};
    uint32_t connections = svc_play_stats().connections;
    if (!os_play(&t, 1, 0))
        return fail("!svc-radio-play\n");
    listen_start();
    uint32_t start = now();
    while (heard.samples < RADIO_SAMPLES) {
        listen();
        if (now() - start > WAIT || s3_play->state == OS_BROKEN)
            return fail("!svc-radio-stuck\n");
    }
    svc_play_stats_t st = svc_play_stats();
    uint32_t span = now() - heard.start;
    line_t l = {0};
    put(&l, "@svc-radio");
    number(&l, span);
    number(&l, heard.samples);
    hex(&l, heard.hash);
    number(&l, heard.underruns);
    number(&l, st.ring);
    number(&l, st.block);
    number(&l, st.connections - connections);
    /* Cycles per second of audio, in thousands. */
    unsigned seconds = heard.samples / PLAYER_RATE;
    number(&l, heard.decode / seconds / 1000);
    number(&l, heard.service / seconds / 1000);
    number(&l, heard.idle / seconds / 1000);
    number(&l, g.per_ms);
    os_playing_t view;
    bool mine = os_playing(&view) && view.live;
    /* Radio closes as app_host.c closes it: the player ends the app's
     * stream, then the room takes the page back. Nothing is left on the
     * page and the speaker falls silent. */
    play_end_app();
    if (!svc_room_recall())
        return fail("!svc-radio-close\n");
    for (start = now(); !stream_done();) {
        listen();
        if (now() - start > WAIT)
            return fail("!svc-radio-stop\n");
    }
    if (svc_room_stats().leases || s3_play->state != OS_SILENT)
        return fail("!svc-radio-left\n");
    st = svc_play_stats();
    number(&l, st.peak);
    put(&l, " ");
    put(&l, mine ? view.says : "?");
    say(&l);
    if (st.peak * 3 / 2 > SVC_TASK_STACK)
        return fail("!svc-margin\n");
    return mine && !st.running;
}

/* ---- News, Nami and chat ---------------------------------------------- */

/* Tabs and line ends become | and /, so a result fits one line. */
static void text(line_t *l, const char *s, size_t n)
{
    for (size_t i = 0; i < n && s[i] && l->size < sizeof l->text - 2; ++i) {
        char c = s[i] == '\t' ? '|' : s[i] == '\n' ? '/' : s[i];
        l->text[l->size++] = c >= 32 && c < 127 ? c : '?';
    }
}

/* The answer the app reads, once. */
static struct {
    int result;
    char out[OS_RESPONSE_MAX + 1] __attribute__((aligned(4)));
} answer;

static bool job_pending(void)
{
    answer.result = os_response(answer.out, sizeof answer.out - 1);
    return answer.result == OS_PENDING;
}

/* One request through the native job layer, as the open app makes it:
 * os_request, then os_response on every turn until the answer is there.
 * The marker, the guest ms, the result and the worker's peak start the
 * line. The peak keeps the room's margin: 1.5 times it fits the task's
 * stack. Reading the answer ends the worker and gives its lease back. */
static bool job(line_t *l, const char *marker, const char *app, const char *action, const char *input,
                unsigned limit, int *result)
{
    uint32_t start = now();
    memset(answer.out, 0, sizeof answer.out);
    app_use(app);
    int asked = os_request(action, input, strlen(input), limit);
    if (asked != OS_PENDING || !until(job_pending, true, WAIT))
        return fail("!svc-job-stuck\n");
    const s3_fiber_t *fiber = svc_task(0);
    *result = answer.result;
    put(l, marker);
    number(l, now() - start);
    number(l, *result);
    number(l, s3_fiber_peak(fiber));
    if (s3_fiber_peak(fiber) * 3 / 2 > fiber->size || !s3_fiber_intact(fiber))
        return fail("!svc-margin\n");
    /* Read once: the next read finds no job. */
    if (os_response(answer.out, 0) != OS_FAILED_REQUEST)
        return fail("!svc-job-twice\n");
    app_use(NULL);
    return fiber->state == S3_FIBER_DONE && !svc_direct_used() && !svc_room_stats().leases;
}

static bool news(void)
{
    line_t l = {0};
    int n;
    if (!job(&l, "@svc-news", "news", "list", "", 8191, &n) || n <= 0)
        return fail("!svc-news\n");
    put(&l, " ");
    text(&l, answer.out, (size_t)n);
    say(&l);
    return true;
}

static bool playing(void)
{
    return app_play_running();
}

/* As much of the page as Nami leaves the room: 65,536 less its 40,348. */
enum { NAMI_PAGE = 25188 };
/* The direct services' blocks that found no room on purpose. */
static unsigned refused_blocks;

static bool nami(void)
{
    line_t l = {0};
    int n;
    if (!job(&l, "@svc-albums", "nami", "albums", "0\t0", 8191, &n) || n <= 0)
        return fail("!svc-albums\n");
    put(&l, " ");
    text(&l, answer.out, (size_t)n);
    say(&l);

    /* The album, then its cover, decoded and stretched to 96 by 96. */
    l = (line_t){0};
    if (!job(&l, "@svc-cover", "nami", "cover", "0\tal-1", 18432, &n) || n != 18432)
        return fail("!svc-cover\n");
    const uint16_t *pixels = (const uint16_t *)(const void *)answer.out;
    static const unsigned corners[4] = {0, 95, 95 * 96, 95 * 96 + 95};
    for (unsigned i = 0; i < 4; ++i)
        hex(&l, pixels[corners[i]]);
    /* The cover does not fit beside its own answer in the page above
     * Nami: the request fails and nothing is left behind. */
    line_t small = {0};
    int failed = 0;
    if (!svc_room_recall())
        return fail("!svc-lent\n");
    svc_room_lend(tail, NAMI_PAGE);
    unsigned misses = svc_direct_failures();
    bool clean = job(&small, "", "nami", "cover", "0\tal-1", 18432, &failed);
    refused_blocks = svc_direct_failures() - misses;
    if (!svc_room_recall())
        return fail("!svc-lent\n");
    svc_room_lend(tail, sizeof tail);
    number(&l, failed);
    say(&l);
    if (!clean || failed != OS_FAILED_REQUEST || refused_blocks != 1)
        return fail("!svc-cover-room\n");

    /* Play hands the signed list to the native player, which streams the
     * chosen track over TLS into the compact ring on Nami's page. */
    l = (line_t){0};
    uint32_t start = now();
    if (!app_play_start("0\tal-1\t0\t1") || !until(playing, true, WAIT) || app_play_result())
        return fail("!svc-play\n");
    put(&l, "@svc-play");
    number(&l, now() - start);
    number(&l, app_play_result());
    number(&l, s3_fiber_peak(svc_task(0)));
    number(&l, s3_play->count);
    number(&l, s3_play->track);
    put(&l, " ");
    put(&l, s3_play->title);
    put(&l, " ");
    put(&l, s3_play->owner);
    say(&l);
    if (svc_direct_used() || !svc_room_recall())
        return fail("!svc-lent\n");
    svc_room_lend(tail, NAMI_PAGE);
    bool streamed = nami_stream();
    if (!svc_room_recall())
        return fail("!svc-lent\n");
    svc_room_lend(tail, sizeof tail);
    return streamed;
}

static bool chat_loading(void)
{
    return os_chat_read(NULL, 0) == OS_CHAT_LOADING;
}

static bool chat(void)
{
    app_use("chat");
    os_chat_settings_t shown;
    if (!os_chat_select(OS_CHAT_CUSTOM) || !os_chat_settings(&shown))
        return fail("!svc-chat-settings\n");
    const os_chat_message_t messages[1] = {{.text = "Say hello"}};
    uint32_t start = now();
    if (os_chat_send(messages, 1) != OS_CHAT_LOADING || !until(chat_loading, true, WAIT))
        return fail("!svc-chat-stuck\n");
    static char reply[OS_CHAT_REPLY];
    os_chat_state_t state = os_chat_read(reply, sizeof reply);
    const s3_fiber_t *fiber = svc_task(0);
    line_t l = {0};
    put(&l, "@svc-chat");
    number(&l, now() - start);
    number(&l, state);
    number(&l, s3_fiber_peak(fiber));
    put(&l, " ");
    text(&l, reply, sizeof reply);
    say(&l);
    /* The worker keeps the answer until the app ends, then it goes. */
    bool parked = fiber->state == S3_FIBER_PARKED && svc_room_stats().leases == 1;
    chat_end_app();
    app_use(NULL);
    return parked && fiber->state == S3_FIBER_DONE && !svc_room_stats().leases;
}

/* ---- Mail and FTP --------------------------------------------------------- */

static bool mail(void)
{
    line_t l = {0};
    int n;
    if (!job(&l, "@svc-mail-list", "mail", "list", "", 8191, &n) || n <= 0)
        return fail("!svc-mail-list\n");
    put(&l, " ");
    text(&l, answer.out, (size_t)n);
    say(&l);
    /* A message nested four multiparts deep, quoted-printable at the bottom. */
    l = (line_t){0};
    if (!job(&l, "@svc-mail-read", "mail", "read", "777:42", 8191, &n) || n <= 0)
        return fail("!svc-mail-read\n");
    put(&l, " ");
    text(&l, answer.out, (size_t)n);
    say(&l);
    l = (line_t){0};
    if (!job(&l, "@svc-mail-star", "mail", "star", "777:42\t1", 8191, &n) || n)
        return fail("!svc-mail-star\n");
    say(&l);
    /* A reply: the Message-ID over IMAP, then the mail over SMTP. */
    l = (line_t){0};
    if (!job(&l, "@svc-mail-send", "mail", "send",
                           "friend@example.test\tRe: Plan\t777:43\nSee you at ten.", 8191, &n) || n)
        return fail("!svc-mail-send\n");
    say(&l);
    return true;
}

static uint32_t fnv(const uint8_t *p, size_t n, uint32_t h)
{
    while (n--)
        h = (h ^ *p++) * 16777619u;
    return h;
}

/* Size, date and FNV-1a of a file on the card, or false. */
static bool card_file(const char *path, uint32_t *size, uint32_t *changed, uint32_t *hash)
{
    os_entry_t e = {0};
    os_file_t *f = os_look(path, &e) ? os_open(path, OS_READ) : NULL;
    bool ok = f != NULL;
    *hash = 2166136261u;
    for (size_t got = 512; ok && got == 512;) {
        static uint8_t b[512];
        got = os_read(f, b, sizeof b);
        *hash = fnv(b, got, *hash);
    }
    *size = e.size;
    *changed = e.changed;
    s3_files_release();
    return ok;
}

static bool ftp(void)
{
    line_t l = {0};
    int n;
    if (!job(&l, "@svc-ftp-list", "ftp", "list", "0\n", 8191, &n) || n <= 0)
        return fail("!svc-ftp-list\n");
    put(&l, " ");
    text(&l, answer.out, (size_t)n);
    say(&l);

    uint32_t size, changed, hash, before = 0, total;
    l = (line_t){0};
    if (!job(&l, "@svc-ftp-get", "ftp", "get", "0\nreport.txt\n6000", 8191, &n) || n ||
        !card_file("/ftp/report.txt", &size, &changed, &hash))
        return fail("!svc-ftp-get\n");
    number(&l, size);
    number(&l, changed);
    hex(&l, hash);
    say(&l);

    /* A file made on the card goes up under a temporary name. */
    static uint8_t up[3000];
    for (size_t i = 0; i < sizeof up; ++i)
        up[i] = (uint8_t)(i * 13 + 5);
    os_file_t *f = os_open("/ftp/up.bin", OS_WRITE);
    bool made = f && os_write(f, up, sizeof up);
    made = f && os_close(f) && made;
    s3_files_release();
    l = (line_t){0};
    if (!made || !job(&l, "@svc-ftp-put", "ftp", "put", "0\nup.bin\n3000", 8191, &n) || n)
        return fail("!svc-ftp-put\n");
    hex(&l, fnv(up, sizeof up, 2166136261u));
    say(&l);

    /* The server cuts the data connection: nothing is published and the
     * card has its space back. */
    if (!os_space(&before, &total))
        return fail("!svc-ftp-space\n");
    s3_files_release();
    l = (line_t){0};
    if (!job(&l, "@svc-ftp-cut", "ftp", "get", "0\ncut.bin\n6000", 8191, &n))
        return fail("!svc-ftp-cut\n");
    os_entry_t e;
    bool absent = !os_look("/ftp/cut.bin", &e) && os_error() == OS_NOT_FOUND;
    uint32_t after = 0;
    bool ok = os_space(&after, &total);
    s3_files_release();
    number(&l, absent);
    number(&l, ok ? (int64_t)before - after : -1);
    say(&l);
    return absent && ok && after == before;
}

/* ---- GitHub and Docker ------------------------------------------------- */

/* One job whose answer is printed after the line's numbers. */
static bool shown(const char *marker, const char *app, const char *action, const char *input, unsigned limit,
                  int *result)
{
    line_t l = {0};
    if (!job(&l, marker, app, action, input, limit, result))
        return false;
    put(&l, " ");
    text(&l, answer.out, *result > 0 ? (size_t)*result : 0);
    say(&l);
    return true;
}

/* The inbox with its failed run, an issue with its comments, a pull
 * request's files and a run's jobs, with the token on every request. */
static bool github(void)
{
    int n;
    if (!shown("@svc-github-list", "github", "list", "0", 6143, &n) || n <= 0)
        return fail("!svc-github-list\n");
    if (!shown("@svc-github-issue", "github", "read", "0\ti\t42", 8191, &n) || n <= 0)
        return fail("!svc-github-issue\n");
    if (!shown("@svc-github-diff", "github", "diff", "0\tp\t7", 8191, &n) || n <= 0)
        return fail("!svc-github-diff\n");
    if (!shown("@svc-github-jobs", "github", "read", "0\tx\t9001", 8191, &n) || n <= 0)
        return fail("!svc-github-jobs\n");
    return true;
}

/* The containers, one's logs and a restart, over mutual TLS with the
 * card's client certificate and RSA-3072 key, to a daemon by address. */
#define CONTAINER "4f9a3c2d1e0b8a7f6e5d4c3b2a1908f7e6d5c4b3a291807f6e5d4c3b2a190807"
static bool docker(void)
{
    int n;
    if (!shown("@svc-docker-list", "docker", "list", "0\n", 6143, &n) || n <= 0)
        return fail("!svc-docker-list\n");
    if (!shown("@svc-docker-logs", "docker", "logs", "0\n" CONTAINER, 6143, &n) || n <= 0)
        return fail("!svc-docker-logs\n");
    if (!shown("@svc-docker-restart", "docker", "restart", "0\n" CONTAINER, 6143, &n) || n)
        return fail("!svc-docker-restart\n");
    return true;
}

/* ---- SSH ------------------------------------------------------------------- */

/* The runner's sshd through the release direct.c and svc/ssh.c. The
 * logins that must succeed use the test-only public key, as an
 * unprivileged sshd checks no password; the password path is checked as
 * a refusal. The runner judges every line, and skips them without sshd. */
extern const uint8_t *svc_ssh_test_key;
#include "ssh_test.h"

static bool ssh_job(const char *marker, const char *input, unsigned limit, bool key)
{
    static const uint8_t seed[32] = SSH_TEST_SEED;
    line_t l = {0};
    int n;
    svc_ssh_test_key = key ? seed : NULL;
    bool ok = job(&l, marker, "ssh", "exec", input, limit, &n);
    svc_ssh_test_key = NULL;
    if (!ok)
        return fail("!svc-ssh\n");
    hex(&l, fnv((const uint8_t *)answer.out, n > 0 ? (size_t)n : 0, 2166136261u));
    put(&l, " ");
    text(&l, answer.out, n > 0 && n < 64 ? (size_t)n : 0);
    say(&l);
    return true;
}

static bool ssh(void)
{
    return ssh_job("@svc-ssh-exec", "0\necho hello; echo there", 8191, true) &&
           ssh_job("@svc-ssh-limit", "0\nhead -c 30000 /dev/zero | tr '\\0' x", 4096, true) &&
           ssh_job("@svc-ssh-status", "0\necho out; echo err 1>&2; exit 3", 8191, true) &&
           ssh_job("@svc-ssh-pin", "1\necho never", 8191, true) &&
           ssh_job("@svc-ssh-password", "0\necho never", 8191, false);
}

/* ---- WireGuard ------------------------------------------------------------ */

static os_vpn_state_t vpn_now(void)
{
    os_vpn_status_t st;
    os_vpn_status(&st);
    return st.state;
}

/* Turns until the state leaves want, or limit ms. */
static os_vpn_state_t vpn_leave(os_vpn_state_t want, uint32_t limit)
{
    for (uint32_t start = now(); vpn_now() == want && now() - start < limit;)
        turn();
    return vpn_now();
}

static struct {
    ip_udp_t socket;
    unsigned got, size;
    uint32_t hash, from;
} echo;

static void echoed(void *context, ip_udp_t *socket, const ip_datagram_t *d)
{
    (void)context;
    (void)socket;
    ++echo.got;
    echo.size = (unsigned)d->size;
    echo.hash = fnv(d->data, d->size, 2166136261u);
    echo.from = d->source;
}

static bool vpn_echo_back(void)
{
    return echo.got == 0;
}

/* As the VPN app: the OpenVPN check and WireGuard with no profile, then
 * the tunnel up against the runner's server through the hub, UDP echoed
 * through it, the server's ping answered, and the session closed. */
static bool vpn(void)
{
    app_use("vpn");
    line_t l = {0};
    put(&l, "@svc-vpn-none");
    if (!os_vpn_start(OS_VPN_OPENVPN) || os_vpn_mode() != OS_VPN_OPENVPN)
        return fail("!svc-vpn-start\n");
    number(&l, vpn_leave(OS_VPN_STARTING, 5000));
    if (!os_vpn_start(OS_VPN_WIREGUARD))
        return fail("!svc-vpn-start\n");
    number(&l, vpn_leave(OS_VPN_STARTING, 5000));
    say(&l);
    if (!app_vpn_profile())
        return fail("!svc-vpn-profile\n");
    uint32_t start = now();
    if (!os_vpn_start(OS_VPN_WIREGUARD) || os_vpn_start(OS_VPN_WIREGUARD))
        return fail("!svc-vpn-start\n");
    os_vpn_state_t s = vpn_leave(OS_VPN_STARTING, 20000);
    os_vpn_status_t st;
    os_vpn_status(&st);
    l = (line_t){0};
    put(&l, "@svc-vpn-up");
    number(&l, now() - start);
    number(&l, s);
    put(&l, " ");
    put(&l, st.ip[0] ? st.ip : "-");
    number(&l, st.peers);
    number(&l, os_vpn_mode());
    say(&l);
    if (s != OS_VPN_CONNECTED)
        return false;
    /* UDP through the tunnel: a socket on any link routes 10.9.0.1 there. */
    static const char text[] = "through the tunnel and back";
    if (ip_udp_open(svc_net_stack(), &echo.socket, NULL, 0, echoed, NULL) != IP_OK)
        return fail("!svc-vpn-udp\n");
    start = now();
    int e = IP_AGAIN;
    while (e == IP_AGAIN && now() - start < 5000) {
        e = ip_udp_send(svc_net_stack(), &echo.socket, 10u << 24 | 9u << 16 | 1u, 7, text, sizeof text - 1);
        turn();
    }
    bool back = e == IP_OK && until(vpn_echo_back, true, 5000);
    ip_udp_close(svc_net_stack(), &echo.socket);
    l = (line_t){0};
    put(&l, "@svc-vpn-udp");
    number(&l, now() - start);
    number(&l, echo.size);
    hex(&l, echo.hash);
    hex(&l, echo.from);
    number(&l, fnv((const uint8_t *)text, sizeof text - 1, 2166136261u) == echo.hash);
    say(&l);
    if (!back)
        return false;
    /* Quiet for a while: the session holds, then it closes as the app asks. */
    for (uint32_t t = now(); now() - t < 1500;)
        turn();
    s = vpn_now();
    bool closed = os_vpn_disconnect() && vpn_now() == OS_VPN_OFF;
    /* The tunnel's link is gone from the stack again. */
    unsigned links = 0;
    for (unsigned i = 0; i < IP_LINKS; ++i)
        links += svc_net_stack()->links[i] != NULL;
    l = (line_t){0};
    put(&l, "@svc-vpn-off");
    number(&l, s);
    number(&l, closed);
    number(&l, links);
    say(&l);
    app_use(NULL);
    return s == OS_VPN_CONNECTED && closed && links == 1;
}

/* ---- os_http ------------------------------------------------------------- */

static os_http_meta_t meta;

static bool http_pending(void)
{
    answer.result = os_http_read(answer.out, sizeof answer.out - 1, &meta);
    return answer.result == OS_PENDING;
}

static bool http_gone(void)
{
    return svc_task(0)->state == S3_FIBER_DONE;
}

/* The token is nowhere on the page the app lends. */
static bool no_trace(void)
{
    static const char token[] = ASKER_TOKEN;
    for (size_t i = 0; i + sizeof token - 1 <= sizeof tail; ++i)
        if (!memcmp(tail + i, token, sizeof token - 1))
            return false;
    return true;
}

/* One request of the test app: the marker, the guest ms, the result, the
 * worker's peak, the status, the type and the answer. */
static bool http_ask(const char *marker, unsigned which)
{
    memset(answer.out, 0, sizeof answer.out);
    meta = (os_http_meta_t){0};
    uint32_t start = now();
    if (os_http(&asks[which]) != OS_PENDING || !until(http_pending, true, WAIT))
        return fail("!svc-http-stuck\n");
    const s3_fiber_t *fiber = svc_task(0);
    uint32_t took = now() - start;
    line_t l = {0};
    put(&l, marker);
    number(&l, took);
    number(&l, answer.result);
    number(&l, s3_fiber_peak(fiber));
    number(&l, meta.status);
    put(&l, " ");
    put(&l, meta.type[0] ? meta.type : "-");
    put(&l, " ");
    text(&l, answer.out, sizeof answer.out - 1);
    say(&l);
    if (s3_fiber_peak(fiber) * 3 / 2 > fiber->size || !s3_fiber_intact(fiber))
        return fail("!svc-margin\n");
    if (os_http_read(answer.out, sizeof answer.out - 1, NULL) != OS_FAILED_REQUEST)
        return fail("!svc-http-twice\n");
    return http_gone() && !svc_room_stats().leases && no_trace();
}

/* The test app's requests, with the hosts and the account of its package:
 * none before the owner agrees, none to a host it does not declare, then
 * a GET and a PUT with the account's header, a redirect to a host that
 * does not get it, a 404, and two that the app drops: one before it
 * connects, one with half of its answer there. */
static bool http(void)
{
    char user[16], token[16];
    app_use("asker");
    if (!app_asker_account())
        return fail("!svc-http-account\n");
    int early = os_http(&asks[ASK_ME]);
    bool shown = os_account("user", user, sizeof user);
    if (!app_asker_agree(answer.out))
        return fail("!svc-http-agree\n");
    int other = os_http(&asks[ASK_OTHER]);
    line_t l = {0};
    put(&l, "@svc-http-rules");
    number(&l, early);
    number(&l, shown);
    number(&l, other);
    number(&l, os_account("token", token, sizeof token));
    put(&l, " ");
    put(&l, os_account("user", user, sizeof user) ? user : "-");
    say(&l);
    if (!http_gone() || svc_room_stats().leases || !no_trace())
        return fail("!svc-http-refused\n");
    if (!http_ask("@svc-http-get", ASK_ME) || !http_ask("@svc-http-put", ASK_ADD) ||
        !http_ask("@svc-http-move", ASK_MOVE) || !http_ask("@svc-http-missing", ASK_MISSING))
        return fail("!svc-http\n");

    if (os_http(&asks[ASK_SLOW]) != OS_PENDING)
        return fail("!svc-http-slow\n");
    os_cancel();
    int first = os_http_read(answer.out, sizeof answer.out - 1, NULL);
    if (!until(http_gone, false, WAIT) || svc_room_stats().leases)
        return fail("!svc-http-cancel\n");
    if (os_http(&asks[ASK_SLOW]) != OS_PENDING)
        return fail("!svc-http-slow\n");
    /* Longer than whole requests take, so half of the answer is there. */
    for (uint32_t start = now(); now() - start < 5000;)
        turn();
    int waiting = os_http_read(answer.out, sizeof answer.out - 1, NULL);
    uint32_t start = now();
    os_cancel();
    int second = os_http_read(answer.out, sizeof answer.out - 1, NULL);
    if (!until(http_gone, false, WAIT) || svc_room_stats().leases || !no_trace())
        return fail("!svc-http-cancel\n");
    l = (line_t){0};
    put(&l, "@svc-http-cancel");
    number(&l, now() - start);
    number(&l, first);
    number(&l, waiting);
    number(&l, second);
    /* With the account the owner's word goes too. */
    number(&l, access_remove("asker"));
    number(&l, os_http(&asks[ASK_ME]));
    say(&l);
    app_use(NULL);
    return true;
}

/* Every block came back and none was missing but Nami's in the small page. */
static bool settled(void)
{
    const s3_fiber_t *spare = svc_task(1);
    unsigned failures = svc_direct_failures() - refused_blocks;
    line_t l = {0};
    put(&l, "@svc-apps");
    number(&l, svc_direct_used());
    number(&l, failures);
    number(&l, svc_heap_used());
    number(&l, svc_heap_failures());
    number(&l, svc_wifi_holds());
    number(&l, spare->state);
    say(&l);
    return !svc_direct_used() && !failures && !svc_heap_used() && !svc_heap_failures() &&
           !svc_wifi_holds() && !svc_room_stats().leases;
}

/* ---- The room's line ----------------------------------------------------- */

static struct {
    download_result_t result;
    uint32_t bytes;
    bool done;
} mirror;

static bool count(void *context, const uint8_t *bytes, size_t size)
{
    (void)context;
    (void)bytes;
    mirror.bytes += (uint32_t)size;
    return true;
}

static void fetch_mirror(void *arg)
{
    (void)arg;
    mirror.result = download("https://api.open-meteo.com/v1/mirror", 8192, 30, count, NULL);
    mirror.done = true;
    vTaskDelete(NULL);
}

static void nap(void *arg)
{
    (void)arg;
    vTaskDelete(NULL);
}

static bool both_busy(void)
{
    return loading() || !mirror.done;
}


/* Weather and a second download at once with one connection: the second
 * task borrows its stack from the lent memory, waits in line and then
 * runs. A third task finds both slots taken and is refused at once. The
 * memory is then recalled. */
static bool queue(void)
{
    svc_room_lend(tail, sizeof tail);
    svc_room_stats_t before = svc_room_stats();
    uint32_t start = now();
    if (!os_weather_request(&warsaw))
        return fail("!svc-queue-weather\n");
    if (xTaskCreatePinnedToCore(fetch_mirror, "mirror", 8192, NULL, 3, NULL, 0) != pdPASS)
        return fail("!svc-queue-mirror\n");
    bool refused = xTaskCreatePinnedToCore(nap, "third", 4096, NULL, 3, NULL, 0) != pdPASS;
    if (!until(both_busy, true, WAIT))
        return fail("!svc-queue-stuck\n");
    os_forecast_t f;
    svc_room_stats_t after = svc_room_stats();
    line_t l = {0};
    put(&l, "@svc-queue");
    number(&l, now() - start);
    number(&l, os_weather_read(&f));
    number(&l, mirror.result);
    number(&l, mirror.bytes);
    number(&l, after.waited - before.waited);
    number(&l, after.refused - before.refused);
    number(&l, refused);
    for (unsigned i = 0; i < SVC_TASKS; ++i) {
        number(&l, s3_fiber_peak(svc_task(i)));
        number(&l, svc_task(i)->size);
    }
    say(&l);
    for (unsigned i = 0; i < SVC_TASKS; ++i)
        if (s3_fiber_peak(svc_task(i)) * 3 / 2 > svc_task(i)->size || !s3_fiber_intact(svc_task(i)))
            return fail("!svc-margin\n");
    const uint8_t *borrowed = svc_task(1)->stack;
    if (borrowed < tail || borrowed + svc_task(1)->size > tail + sizeof tail || after.leases ||
        !svc_room_recall() || svc_room_stats().lent)
        return fail("!svc-lent\n");
    return os_weather_read(&f) == OS_WEATHER_IDLE && mirror.result == DOWNLOAD_DONE &&
           after.waited == before.waited + 1 && after.refused == before.refused && refused &&
           !after.used && !after.waiting && !svc_heap_used() && !svc_wifi_holds();
}

/* Mail and FTP run while their app is open: Mail's block for a message
 * and FTP's data connection are leases on the page the app lends. The
 * page comes back afterwards with nothing left in it. */
static bool lent(bool (*run)(void))
{
    svc_room_lend(tail, sizeof tail);
    bool ok = run();
    svc_room_stats_t s = svc_room_stats();
    if (s.leases || !svc_room_recall() || svc_room_stats().lent)
        return fail("!svc-lent\n");
    return ok;
}

/* Radio, open: its station plays from the page it lends. */
static bool radio(void)
{
    app_use("radio");
    bool ok = radio_stream();
    app_use(NULL);
    return ok;
}

void probe(void)
{
    s3_confirm_boot();
    unsigned mhz = s3_clock_mhz(REG(0x600c0060), REG(0x600c0010));
    if (!mhz)
        return (void)fail("!clock\n");
    g.per_ms = mhz * 1000;
    uint32_t v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    g.clock.boundary = v;
    g.task.run = svc_net_run;
    static const uint8_t seed[32] = "SumiOS QEMU service test seed";
    svc_net_start(seed, set_time, now());
    weather_start();
    svc_play_start();
    emit("@svc-start\n");
    ram_card_format();
    if (!app_accounts() || !app_github_docker_accounts())
        return (void)fail("!svc-accounts\n");
    if (offline() && lease() && synced() && weather() && queue() && lent(news) && lent(nami) &&
        lent(chat) && lent(mail) && lent(ftp) && lent(radio) && lent(github) && lent(docker) &&
        lent(ssh) && lent(vpn) && lent(http) && settled())
        emit("@svc-done\n");
}
