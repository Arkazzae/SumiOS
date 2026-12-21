/* QEMU only. The release Weather, News and Nami services and the chat
 * service on the native service layer and IPv4 stack, end to end, with
 * nothing leaving the machine.
 *
 * First there is no service link, as on the Cardputer today, and Weather
 * must report offline. Then the OpenCores MAC that QEMU emulates becomes
 * the service link: a lease from slirp, the time from an SNTP server the
 * runner answers, the Weather host from the runner's resolver and the
 * forecast over TLS from the runner's HTTPS server through guestfwd, then
 * two feeds, a Subsonic album list, cover and play list and a streamed
 * chat answer from the same server under their own test names. The
 * runner passes restrict=on, so slirp forwards nothing else, and its
 * lease then names no router and no DNS server. SVC_TEST_NET fills in
 * both. The CA is made for each build and trusted only through
 * SVC_TEST_TRUST. The seed is fixed: fine for a test image, nowhere else.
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
#include "sumios/weather.h"
#include "svc/glue.h"
#include "card/files.h"
#include "../tests/ram_card.h"
#include "apps.h"
#include "radio/radio.h"
#include "freertos/task.h"
#include "ca.h"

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

/* ---- News, Nami and chat ---------------------------------------------- */

/* Tabs and line ends become | and /, so a result fits one line. */
static void text(line_t *l, const char *s, size_t n)
{
    for (size_t i = 0; i < n && s[i] && l->size < sizeof l->text - 2; ++i) {
        char c = s[i] == '\t' ? '|' : s[i] == '\n' ? '/' : s[i];
        l->text[l->size++] = c >= 32 && c < 127 ? c : '?';
    }
}

static bool job_busy(void)
{
    return app_job_running();
}

/* One request as the job layer runs it. The marker, the guest ms, the
 * result and the fiber's peak start the line. The peak keeps the room's
 * margin: 1.5 times it fits the task's stack. */
static bool job(line_t *l, const char *marker, const char *app, const char *action, const char *input,
                unsigned limit, bool portal, int *result)
{
    uint32_t start = now();
    if (!app_job_start(app, action, input, limit, portal) || !until(job_busy, true, WAIT))
        return fail("!svc-job-stuck\n");
    const s3_fiber_t *fiber = svc_task(0);
    *result = app_job_result();
    put(l, marker);
    number(l, now() - start);
    number(l, *result);
    number(l, s3_fiber_peak(fiber));
    if (s3_fiber_peak(fiber) * 3 / 2 > fiber->size || !s3_fiber_intact(fiber))
        return fail("!svc-margin\n");
    return fiber->state == S3_FIBER_DONE && !svc_direct_used();
}

static bool news(void)
{
    line_t l = {0};
    int n;
    if (!job(&l, "@svc-news", "news", "list", "", 8191, false, &n) || n <= 0)
        return fail("!svc-news\n");
    put(&l, " ");
    text(&l, app_job_out(), (size_t)n);
    say(&l);
    return true;
}

static bool nami(void)
{
    line_t l = {0};
    int n;
    if (!job(&l, "@svc-albums", "nami", "albums", "0\t0", 8191, false, &n) || n <= 0)
        return fail("!svc-albums\n");
    put(&l, " ");
    text(&l, app_job_out(), (size_t)n);
    say(&l);

    /* The album, then its cover, decoded and stretched to 96 by 96. */
    l = (line_t){0};
    if (!job(&l, "@svc-cover", "nami", "cover", "0\tal-1", 18432, false, &n) || n != 18432)
        return fail("!svc-cover\n");
    const uint16_t *pixels = (const uint16_t *)(const void *)app_job_out();
    static const unsigned corners[4] = {0, 95, 95 * 96, 95 * 96 + 95};
    for (unsigned i = 0; i < 4; ++i)
        hex(&l, pixels[corners[i]]);
    say(&l);

    /* Play hands the signed list to the player stand-in. */
    l = (line_t){0};
    if (!job(&l, "@svc-play", "nami", "play", "0\tal-1\t0\t1", 8191, true, &n) || n != 0)
        return fail("!svc-play\n");
    const app_played_t *p = app_played();
    number(&l, p->count);
    number(&l, p->first);
    put(&l, " ");
    put(&l, p->title);
    put(&l, " ");
    put(&l, p->source);
    say(&l);
    return true;
}

static bool chat_loading(void)
{
    return os_chat_read(NULL, 0) == OS_CHAT_LOADING;
}

static bool chat(void)
{
    os_chat_settings_t shown;
    if (!os_chat_select(OS_CHAT_CUSTOM) || !os_chat_settings(&shown))
        return fail("!svc-chat-settings\n");
    const os_chat_message_t messages[1] = {{.text = "Say hello"}};
    uint32_t start = now();
    if (os_chat_send(messages, 1) != OS_CHAT_LOADING || !until(chat_loading, true, WAIT))
        return fail("!svc-chat-stuck\n");
    static char answer[OS_CHAT_REPLY];
    os_chat_state_t state = os_chat_read(answer, sizeof answer);
    const s3_fiber_t *fiber = svc_task(0);
    line_t l = {0};
    put(&l, "@svc-chat");
    number(&l, now() - start);
    number(&l, state);
    number(&l, s3_fiber_peak(fiber));
    put(&l, " ");
    text(&l, answer, sizeof answer);
    say(&l);
    return fiber->state == S3_FIBER_DONE;
}

/* ---- Mail and FTP --------------------------------------------------------- */

static bool mail(void)
{
    line_t l = {0};
    int n;
    if (!job(&l, "@svc-mail-list", "mail", "list", "", 8191, false, &n) || n <= 0)
        return fail("!svc-mail-list\n");
    put(&l, " ");
    text(&l, app_job_out(), (size_t)n);
    say(&l);
    /* A message nested four multiparts deep, quoted-printable at the bottom. */
    l = (line_t){0};
    if (!job(&l, "@svc-mail-read", "mail", "read", "777:42", 8191, false, &n) || n <= 0)
        return fail("!svc-mail-read\n");
    put(&l, " ");
    text(&l, app_job_out(), (size_t)n);
    say(&l);
    l = (line_t){0};
    if (!job(&l, "@svc-mail-star", "mail", "star", "777:42\t1", 8191, false, &n) || n)
        return fail("!svc-mail-star\n");
    say(&l);
    /* A reply: the Message-ID over IMAP, then the mail over SMTP. */
    l = (line_t){0};
    if (!job(&l, "@svc-mail-send", "mail", "send",
                           "friend@example.test\tRe: Plan\t777:43\nSee you at ten.", 8191, false, &n) || n)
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
    ram_card_format();
    line_t l = {0};
    int n;
    if (!job(&l, "@svc-ftp-list", "ftp", "list", "0\n", 8191, false, &n) || n <= 0)
        return fail("!svc-ftp-list\n");
    put(&l, " ");
    text(&l, app_job_out(), (size_t)n);
    say(&l);

    uint32_t size, changed, hash, before = 0, total;
    l = (line_t){0};
    if (!job(&l, "@svc-ftp-get", "ftp", "get", "0\nreport.txt\n6000", 8191, false, &n) || n ||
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
    if (!made || !job(&l, "@svc-ftp-put", "ftp", "put", "0\nup.bin\n3000", 8191, false, &n) || n)
        return fail("!svc-ftp-put\n");
    hex(&l, fnv(up, sizeof up, 2166136261u));
    say(&l);

    /* The server cuts the data connection: nothing is published and the
     * card has its space back. */
    if (!os_space(&before, &total))
        return fail("!svc-ftp-space\n");
    s3_files_release();
    l = (line_t){0};
    if (!job(&l, "@svc-ftp-cut", "ftp", "get", "0\ncut.bin\n6000", 8191, false, &n))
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

/* Every fixed block came back and none was missing. */
static bool settled(void)
{
    const s3_fiber_t *spare = svc_task(1);
    line_t l = {0};
    put(&l, "@svc-apps");
    number(&l, svc_direct_used());
    number(&l, svc_direct_failures());
    number(&l, svc_heap_used());
    number(&l, svc_heap_failures());
    number(&l, svc_wifi_holds());
    number(&l, spare->state);
    say(&l);
    return !svc_direct_used() && !svc_direct_failures() && !svc_heap_used() && !svc_heap_failures() &&
           !svc_wifi_holds();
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

/* Stands for the app page above an open app, lent to the room: a second
 * task's stack, or FTP's data connection. */
#define TAIL (sizeof(svc_conn_t) > SVC_TASK_STACK + 4096 ? sizeof(svc_conn_t) : SVC_TASK_STACK + 4096)
static _Alignas(16) uint8_t tail[TAIL];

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
    emit("@svc-start\n");
    if (offline() && lease() && synced() && weather() && queue() && news() && nami() && chat() &&
        lent(mail) && lent(ftp) && settled())
        emit("@svc-done\n");
}
