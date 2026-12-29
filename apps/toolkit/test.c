/* The app is compiled into this test a second time, so that the test can look at its memory and at
 * every request. */
#include "stage/stage.h"
#include "test.h"
#include <string.h>

static int spy_request(const char *action, const void *input, size_t length, size_t limit);
static int spy_response(void *out, size_t capacity);
static void spy_cancel(void);
static void spy_clip(gfx_surface_t *s, const gfx_rect_t *r);

#define app_toolkit      app_seen
#define os_request       spy_request
#define os_response      spy_response
#define os_cancel        spy_cancel
#define gfx_surface_clip spy_clip
#include "app.c"
#undef app_toolkit
#undef os_request
#undef os_response
#undef os_cancel
#undef gfx_surface_clip

extern const os_app_t app_toolkit;

/* --- Between the stage and the app --- */

static toolkit_t *mind;   /* The memory of the open app. */
static int64_t drawn_now; /* The time of the last picture. */
static uint16_t before[GFX_W * GFX_ROWS];
static bool unmarked; /* Pixels changed in columns that were not marked. */

/* The requests: how many, whether one is open, and the last one. */
static int asked_count, expected, cancelled;
static bool open_now;
static char last_action[24], last_input[128];
static size_t last_limit;
static int64_t asked_at;

enum { VISIBLE = GFX_W * GFX_H };

/* The picker's name lookups are served here, apart from the scripted replies, so they neither hold
 * the one request slot nor take an answer meant for a tool. A reverse lookup finds no name ("-") and
 * a forward one a fixed address; either is enough, as the tests below check each action's own
 * traffic, not what the picker shows beside it. These are not counted among the tool's requests. */
static bool looking_up;  /* A reverse lookup the spy will answer is in flight. */
static bool resolving;   /* A forward resolve the spy will answer is in flight. */

static int spy_request(const char *action, const void *input, size_t length, size_t limit)
{
    CHECK(!open_now); /* Never a second one. */
    CHECK(length < sizeof last_input && strlen(action) < sizeof last_action);
    if (!strcmp(action, "lookup")) {
        CHECK(limit == NET_NAME + 1); /* A name at most, as the app sizes it. */
        looking_up = true;
        return OS_PENDING;
    }
    if (!strcmp(action, "dns")) { /* The picker resolving a typed name to an address. */
        resolving = true;
        return OS_PENDING;
    }
    int r = os_request(action, input, length, limit);
    asked_count++;
    strcpy(last_action, action);
    memcpy(last_input, input, length);
    last_input[length] = 0;
    last_limit = limit;
    open_now = r == OS_PENDING;
    asked_at = stage_now();
    return r;
}

static int spy_response(void *out, size_t capacity)
{
    if (looking_up) {
        looking_up = false;
        if (!out || capacity < 1)
            return OS_TOO_LARGE;
        memcpy(out, "-", 1);
        return 1;
    }
    if (resolving) {
        resolving = false;
        const char *addr = "198.51.100.9\n";
        size_t n = strlen(addr);
        if (!out || capacity < n)
            return OS_TOO_LARGE;
        memcpy(out, addr, n);
        return (int)n;
    }
    CHECK(open_now);
    int r = os_response(out, capacity);
    open_now = r == OS_PENDING;
    return r;
}

static void spy_cancel(void)
{
    cancelled += open_now;
    open_now = false;
    looking_up = false;
    resolving = false;
    os_cancel();
}

static void spy_open(void *app, int64_t now)
{
    mind = app;
    app_seen.open(app, now);
}

/* Pixels the last picture painted, changed or not, and the most of any picture. Every rectangle
 * that is painted starts with its clip and a background. */
static int painted, most_painted;

static void spy_clip(gfx_surface_t *s, const gfx_rect_t *r)
{
    gfx_surface_clip(s, r);
    if (r && s->clip.w > 0 && s->clip.h > 0)
        painted += s->clip.w * (s->clip.y + s->clip.h > GFX_H ? GFX_H - s->clip.y : s->clip.h);
}

static int64_t spy_draw(void *app, gfx_surface_t *s, int64_t now)
{
    memcpy(before, s->pixels, sizeof before);
    gfx_surface_clean(s);
    painted = 0;
    int64_t next = app_seen.draw(app, s, now);
    const uint16_t *p = s->pixels;
    for (int i = 0; i < GFX_W * GFX_ROWS; i++)
        if (p[i] != before[i] && (i % GFX_W < s->dirty_x0 || i % GFX_W >= s->dirty_x1))
            unmarked = true;
    drawn_now = now;
    most_painted = painted > most_painted ? painted : most_painted;
    return next;
}

static void begin(void)
{
    static os_app_t spy;
    spy = app_seen;
    spy.open = spy_open;
    spy.draw = spy_draw;
    open_now = false;
    expected = asked_count;
    stage_open(&spy);
}

/* Whether the screen shows what a whole new picture of the same state would. */
static bool as_new(void)
{
    static toolkit_t copy;
    static uint16_t pixels[GFX_W * GFX_ROWS];
    gfx_surface_t s;
    int kept[] = {painted, most_painted};
    copy = *mind;
    copy.full = true;
    memset(pixels, 0x5a, sizeof pixels);
    gfx_surface_init(&s, pixels, GFX_W, GFX_ROWS, GFX_RGB565);
    show(&copy, &s, drawn_now);
    painted = kept[0];
    most_painted = kept[1];
    return !memcmp(pixels, stage_pixels(), GFX_W * GFX_H * sizeof *pixels);
}

static bool look(const char *name)
{
    return stage_picture(name) && as_new();
}

static void press(unsigned code, int times)
{
    while (times--)
        stage_press(code, 0);
}

/* The one request since the last look: exactly this, and still open. */
#define ASKED(action, input)                                                                       \
    do {                                                                                           \
        CHECK_EQ(asked_count, ++expected);                                                         \
        CHECK(open_now);                                                                           \
        if (strcmp(last_action, action) || strcmp(last_input, input))                              \
            printf("%s:%d: asked %s \"%s\"\n", __FILE__, __LINE__, last_action, last_input);       \
        CHECK(!strcmp(last_action, action) && !strcmp(last_input, input));                         \
        expected = asked_count;                                                                    \
    } while (0)

#define SILENT()                                                                                   \
    do {                                                                                           \
        CHECK_EQ(asked_count, expected);                                                           \
        CHECK(!open_now);                                                                          \
    } while (0)

static void reply(const char *text)
{
    stage_reply_text(text);
    stage_wait(70);
}

/* Lets time pass until the next request, for `ms` at most. */
static void until_asked(int ms)
{
    int was = asked_count;
    for (; ms > 0 && asked_count == was; ms -= 10)
        stage_wait(10);
}

static void refuse(int why)
{
    stage_reply(NULL, why);
    stage_wait(70);
}

#define NET "\nchannel\t1\nsecurity\twpa2\naddress\t192.0.2.101\nmask\t255.255.255.0\n"
#define WAY "gateway\t192.0.2.1\ndns\t192.0.2.1\n"
#define HOME_NET "name\tHome\nrssi\t-44" NET WAY

/* As the design has them, and in the order of an answer: the strongest first. */
#define AROUND                                                                                     \
    "1\t-44\twpa2\tHome\n6\t-52\twpa3\tOffice_down\n6\t-56\topen\tOffice_guests\n"                 \
    "8\t-67\twpa2\tUnit4410\n3\t-71\twpa2\tBox-2A\n13\t-74\twpa2\tSąsiad\n"                        \
    "1\t-78\twpa2\tCoffee\n6\t-80\twpa2\tLink_77\n9\t-83\topen\t\n"

static const char *echo_of(int end, int ms)
{
    static char text[64];
    int n = snprintf(text, sizeof text, "192.0.2.%d\t", end);
    if (ms < 0)
        snprintf(text + n, sizeof text - (size_t)n, "-\t\n");
    else
        snprintf(text + n, sizeof text - (size_t)n, "%d\t02:00:00:00:00:%02x\n", ms, end);
    return text;
}

static void start(void)
{
    begin();
    ASKED("info", "");
    reply(HOME_NET);
    SILENT();
}

static void fresh(void)
{
    stage_close();
    stage_forget();
    start();
}

/* From any screen to the drawer, with its answer, and to a tool. */
static void to(tool_t tool)
{
    while (mind->view != DRAWER)
        stage_press(OS_KEY_ESC, 0);
    if (!mind->fresh && open_now) {
        expected = asked_count - 1;
        ASKED("info", "");
        reply(HOME_NET);
    }
    press(OS_KEY_LEFT, 4);
    press(OS_KEY_RIGHT, tool);
    stage_press(OS_KEY_ENTER, 0);
}

static void put(const char *name, int end)
{
    device_t *d = &mind->is.device[mind->is.count++];
    memset(d, 0, sizeof *d);
    d->ip = 0xc0000200u + (unsigned)end;
    strcpy(d->name, name);
    d->has_mac = 1;
    d->mac[0] = 2;
    d->mac[5] = (uint8_t)end;
    save(mind);
}

/* --- Reading --- */

static void test_values(void)
{
    static const struct {
        const char *text;
        uint32_t ip; /* 0: refused. */
    } ips[] = {
        {"192.0.2.1", 0xc0000201}, {"255.255.255.255", 0xffffffff},
        {"1.2.3.4", 0x01020304},   {"256.0.0.1", 0},
        {"1.2.3", 0},              {"1.2.3.4.5", 0},
        {"1..3.4", 0},             {"1.2.3.", 0},
        {".1.2.3", 0},             {"01.2.3.4", 0},
        {"1.2.3.-4", 0},           {"1.2.3.+4", 0},
        {"1.2.3.4 ", 0},           {" 1.2.3.4", 0},
        {"1.2.3.0004", 0},         {"4294967297.1.1.1", 0},
        {"", 0},                   {"a.b.c.d", 0},
    };
    for (size_t i = 0; i < sizeof ips / sizeof *ips; i++) {
        uint32_t ip = 7;
        bool right = read_ip((span_t){ips[i].text, strlen(ips[i].text)}, &ip);
        CHECK_EQ(right, ips[i].ip != 0);
        CHECK_EQ(ip, ips[i].ip ? ips[i].ip : 7);
    }
    static const struct {
        const char *text;
        int value;
        bool right;
    } numbers[] = {
        {"0", 0, true},   {"-127", -127, true}, {"99", 99, true}, {"100", 0, false},
        {"-128", 0, false}, {"-0", 0, false},   {"00", 0, false}, {"-", 0, false},
        {"", 0, false},   {"1a", 0, false},     {"0x1", 0, false}, {"--1", 0, false},
        {"99999999999999999999", 0, false},     {"4294967296", 0, false},
    };
    for (size_t i = 0; i < sizeof numbers / sizeof *numbers; i++) {
        int n = 7;
        span_t s = {numbers[i].text, strlen(numbers[i].text)};
        CHECK_EQ(read_number(s, -127, 99, &n), numbers[i].right);
        CHECK_EQ(n, numbers[i].right ? numbers[i].value : 7);
    }
    CHECK(!single_mac((uint8_t[6]){0}) && !single_mac((uint8_t[6]){1, 0, 0x5e, 0, 0, 1}));
    CHECK(!single_mac((uint8_t[6]){255, 255, 255, 255, 255, 255}));
    CHECK(single_mac((uint8_t[6]){2, 0, 0, 0, 0, 1}));
    static const char *const good[] = {"example.org", "nas", "a-b.example", "_x.example", "x1"};
    static const char *const bad[] = {"a..b", "-a", "a-", "a.", "a.-b", "a-.b"};
    for (size_t i = 0; i < sizeof good / sizeof *good; i++)
        CHECK(is_name(good[i]));
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++)
        CHECK(!is_name(bad[i]));
    /* The longest right answers fit. */
    CHECK_EQ(strlen("name\t") + 32 + strlen("\nrssi\t-127\nchannel\t14\nsecurity\tother\n"
                                            "address\t255.255.255.255\nmask\t255.255.255.255\n"
                                            "gateway\t255.255.255.255\ndns\t255.255.255.255\n"),
             INFO_MOST);
    CHECK_EQ(strlen("255.255.255.255\t2000\t02:00:00:00:00:01\n"), PING_MOST);
    CHECK_EQ(strlen("closed\n"), WORD_MOST);
}

/* The clearest of 1, 6 and 11, by the sum in the design. */
static void test_best(void)
{
    fresh();
    static const struct {
        const char *answer;
        int best;
    } cases[] = {
        {AROUND, 11},
        {"1\t-60\topen\ta\n", 6},
        {"6\t-60\topen\ta\n", 1},
        {"6\t-60\topen\ta\n1\t-60\topen\ta\n", 11},
        {"11\t-50\topen\ta\n1\t-60\topen\ta\n6\t-55\topen\ta\n", 1},
        {"3\t-50\topen\ta\n11\t-90\topen\ta\n", 11}, /* 3 reaches both 1 and 6. */
        {"14\t-40\topen\ta\n1\t-90\topen\ta\n6\t-90\topen\ta\n", 1},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        to(WIFI);
        ASKED("scan", "");
        reply(cases[i].answer);
        SILENT();
        CHECK_EQ(mind->best, cases[i].best);
        CHECK(as_new());
    }
}

/* --- Pictures --- */

static void test_pictures(void)
{
    begin();
    CHECK(look("drawer-first"));
    ASKED("info", "");
    reply(HOME_NET);
    CHECK(look("drawer"));
    press(OS_KEY_RIGHT, 1);
    press(OS_KEY_DOWN, 1);
    CHECK_EQ(mind->tile, 4);
    CHECK(look("drawer-last"));

    /* The networks. */
    to(WIFI);
    ASKED("scan", "");
    CHECK(look("searching"));
    reply(AROUND);
    SILENT();
    CHECK(look("networks"));
    press(OS_KEY_RIGHT, 4);
    CHECK(look("network"));
    press(OS_KEY_RIGHT, 9);
    CHECK_EQ(mind->net, 8);
    press(OS_KEY_LEFT, 1);
    CHECK(look("network-unnamed"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(look("networks"));
    stage_press(' ', 0);
    ASKED("scan", "");
    CHECK(look("networks-again"));
    reply("14\t-20\topen\tVery close to the device, long yes\n1\t-95\twep\ta\n1\t-127\tother\tb\n");
    CHECK_EQ(mind->trouble, FAILED); /* 33 bytes in a name. */
    CHECK(look("failed"));
    stage_wait(5000);
    ASKED("scan", "");
    reply("14\t-20\topen\tVery close to the device, longer\n1\t-95\twep\ta\n1\t-127\tother\tb\n");
    press(OS_KEY_RIGHT, 3);
    CHECK(look("network-14"));
    stage_press(' ', 0);
    ASKED("scan", "");
    reply("");
    SILENT();
    CHECK(look("networks-none"));

    /* The signal monitor, a second Wi-Fi screen. Tab opens it; it polls our level once a second. */
    stage_press(' ', 0);
    ASKED("scan", "");
    reply(AROUND);
    stage_press(OS_KEY_TAB, 0);
    ASKED("signal", "");
    reply("-44");
    CHECK(look("monitor-one"));
    static const int levels[] = {-47, -52, -49, -58, -55, -61, -67, -63, -70, -66, -72, -60};
    for (size_t i = 0; i < sizeof levels / sizeof *levels; i++) {
        until_asked(1200);
        ASKED("signal", "");
        char dbm[8];
        snprintf(dbm, sizeof dbm, "%d", levels[i]);
        reply(dbm);
    }
    CHECK(look("monitor"));
    /* A disconnect is a gap in the line and counts as a drop; the poll keeps asking the level. */
    until_asked(1200);
    ASKED("signal", "");
    refuse(OS_OFFLINE);
    CHECK_EQ(mind->drops, 1u);
    until_asked(1200);
    ASKED("signal", ""); /* Still polling while the link is down. */
    reply("-69");        /* Back again: the line resumes after the gap. */
    CHECK(look("monitor-drop"));
    /* Backspace clears the graph and the drops. */
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK_EQ(mind->mon_count, 0u);
    CHECK_EQ(mind->drops, 0u);
    CHECK(look("monitor-reset"));
    /* Esc returns to the channels. */
    stage_press(OS_KEY_ESC, 0);
    CHECK(!mind->watching);
    stage_press(OS_KEY_ESC, 0);
    CHECK_EQ(mind->view, DRAWER);

    /* Choosing. */
    put("NAS", 12);
    put("Desk", 57);
    put("Printer", 24);
    to(PING);
    SILENT();
    CHECK(look("address-router"));
    press(OS_KEY_DOWN, 1);
    CHECK(look("address"));
    press(OS_KEY_DOWN, 2);
    CHECK(look("address-last"));
    press(OS_KEY_UP, 2);
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(look("forget"));
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(look("forget-chosen"));
    stage_press(OS_KEY_ESC, 0);
    CHECK_EQ(mind->is.count, 3);
    CHECK(look("address"));
    stage_type("20");
    CHECK(look("address-end"));
    press(OS_KEY_BACKSPACE, 2);
    stage_type("198.51.100.200");
    CHECK(look("address-whole"));
    press(OS_KEY_BACKSPACE, 14);
    stage_type("example.org");
    CHECK(look("address-name"));
    stage_type(".a.very.long.name.of.a.server.example");
    CHECK(look("address-long"));

    /* Ping. */
    to(PING);
    stage_type("20\n");
    ASKED("ping", "192.0.2.20");
    CHECK(look("ping-waiting"));
    reply(echo_of(20, 9));
    CHECK(as_new());
    stage_wait(480);
    reply(echo_of(20, 14));
    stage_wait(480);
    reply(echo_of(20, 11));
    CHECK(look("ping-first"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(look("naming-empty"));
    stage_type("Lamp");
    CHECK(look("naming"));
    stage_type(" by the wide window");
    CHECK_EQ(strlen(mind->name), LETTERS);
    CHECK(look("naming-long"));
    press(OS_KEY_BACKSPACE, 12);
    stage_press(OS_KEY_ENTER, 0);
    for (int i = 0; i < 31; i++) {
        stage_wait(480);
        reply(echo_of(20, i == 19 ? MS_NONE : i > 27 ? 30 + i % 3 : 9 + i * 7919 % 13));
        if (i == 19)
            CHECK(look("ping-silence"));
    }
    CHECK(look("ping"));
    stage_wait(480);
    reply(echo_of(20, 1888));
    CHECK(look("ping-slow"));
    stage_wait(480);
    reply(echo_of(20, 0));
    CHECK(look("ping-fast"));
    to(PING);
    stage_type("example.org\n");
    expected = asked_count - 1;
    ASKED("ping", "example.org");
    refuse(OS_FAILED_REQUEST);
    CHECK(look("unknown"));
    stage_wait(60000);
    SILENT();

    /* Ports. */
    to(PORT);
    press(OS_KEY_DOWN, 1);
    stage_press(OS_KEY_ENTER, 0);
    ASKED("ping", "192.0.2.12");
    CHECK(look("ports-waiting"));
    reply(echo_of(12, 3));
    for (int i = 0; i < PORTS; i++) {
        char input[32];
        snprintf(input, sizeof input, "192.0.2.12\t%d", ports[i]);
        ASKED("ports", input);
        if (i == 5)
            CHECK(look("ports-some"));
        reply(0x75 >> i & 1 ? "open" : i & 2 ? "silent" : "closed");
    }
    SILENT();
    CHECK(look("ports"));
    to(PORT);
    stage_type("198.51.100.7\n");
    ASKED("ping", "198.51.100.7");
    reply("198.51.100.7\t23\t\n");
    ASKED("ports", "198.51.100.7\t22");
    refuse(OS_DENIED);
    CHECK(look("too-far"));
    stage_wait(60000);
    SILENT();

    /* A typed range of ports: one request asks for all of it, and a line each comes back. */
    to(PORT);
    stage_type("12:8000-8007");
    CHECK(look("range-typed"));
    stage_press(OS_KEY_ENTER, 0);
    ASKED("ping", "192.0.2.12");
    reply(echo_of(12, 4));
    CHECK(look("range-checking"));
    ASKED("ports", "192.0.2.12\t8000\t8007");
    reply("8000\tclosed\n8001\topen\n8002\tsilent\n8003\tclosed\n"
          "8004\topen\n8005\tclosed\n8006\tclosed\n8007\topen\n");
    SILENT();
    CHECK(look("range"));
    press(OS_KEY_DOWN, 3); /* The list scrolls past the five rows that fit. */
    CHECK(look("range-scrolled"));
    press(OS_KEY_UP, 9);
    CHECK_EQ(mind->scroll, 0);
    /* A single port typed as a range: the service answers a bare word, as for the named tiles. */
    to(PORT);
    stage_type("12:443\n");
    ASKED("ping", "192.0.2.12");
    reply(echo_of(12, 4));
    ASKED("ports", "192.0.2.12\t443\t443");
    reply("open");
    SILENT();
    CHECK(look("range-one"));
    /* A range out of the subnet is too far, as a single port is. */
    to(PORT);
    stage_type("198.51.100.7:1000-1004\n");
    ASKED("ping", "198.51.100.7");
    reply("198.51.100.7\t23\t\n");
    ASKED("ports", "198.51.100.7\t1000\t1004");
    refuse(OS_DENIED);
    CHECK(look("too-far"));
    stage_wait(60000);
    SILENT();
    /* A colon with a bad range behind it is not an address: Enter waits for a fix. */
    to(PORT);
    stage_type("12:99999"); /* A port out of bounds. */
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(mind->view, PICK);
    SILENT();
    press(OS_KEY_BACKSPACE, 8);
    stage_type("12:8000-8004\n"); /* A good range now, five ports. */
    ASKED("ping", "192.0.2.12");
    CHECK_EQ(mind->hi, 8004);
    reply(echo_of(12, 4));
    ASKED("ports", "192.0.2.12\t8000\t8004");
    reply("8000\topen\n8001\tclosed\n8002\tclosed\n8003\tclosed\n8004\topen\n");
    SILENT();

    /* A sweep of the network: Tab walks it and whoever answered comes back together. */
    to(PING);
    stage_press(OS_KEY_TAB, 0);
    CHECK(look("sweep-looking"));
    ASKED("sweep", "");
    reply("192.0.2.1\t02:00:00:00:00:01\n"       /* the router */
          "192.0.2.12\t02:00:00:00:00:0c\n"      /* NAS, saved */
          "192.0.2.33\t02:00:00:00:00:21\n"      /* unsaved */
          "192.0.2.57\t02:00:00:00:00:39\n"      /* Desk, saved */
          "192.0.2.90\t02:00:00:00:00:5a\n"
          "192.0.2.120\t02:00:00:00:00:78\n"
          "192.0.2.200\t02:00:00:00:00:c8\n");
    SILENT();
    CHECK_EQ(mind->found_count, 7);
    CHECK(look("sweep"));
    press(OS_KEY_DOWN, 2); /* Past the five rows that fit. */
    CHECK(look("sweep-scrolled"));
    press(OS_KEY_UP, 9);
    CHECK_EQ(mind->scroll, 0);
    stage_press(OS_KEY_ESC, 0); /* Back to the address list. */
    CHECK_EQ(mind->view, PICK);
    CHECK(!mind->sweeping);
    /* An empty answer is a network with only us on it. */
    stage_press(OS_KEY_TAB, 0);
    ASKED("sweep", "");
    reply("");
    CHECK(look("sweep-none"));
    stage_press(OS_KEY_ESC, 0);
    /* Too many to keep is said, not shown half-done. */
    stage_press(OS_KEY_TAB, 0);
    ASKED("sweep", "");
    refuse(OS_TOO_LARGE);
    CHECK(look("sweep-many"));
    stage_press(OS_KEY_ESC, 0);
    /* Esc leaves the waiting screen at any moment, even after the seconds have been ticking, and
     * stops the walk. */
    stage_press(OS_KEY_TAB, 0);
    ASKED("sweep", "");
    stage_wait(8000); /* The seconds counter has advanced; the walk is still in flight. */
    CHECK(look("sweep-counting"));
    int cancels = cancelled;
    stage_press(OS_KEY_ESC, 0);
    CHECK_EQ(cancelled, cancels + 1);
    CHECK(!mind->sweeping);
    CHECK_EQ(mind->view, PICK);

    /* Waking. The one without a MAC is not there. */
    to(WAKE);
    SILENT();
    CHECK_EQ(mind->is.count, 5);
    CHECK_EQ(sleepers(mind), 4);
    press(OS_KEY_DOWN, 1);
    CHECK(look("wake"));
    stage_press(OS_KEY_ENTER, 0);
    ASKED("wake", "02:00:00:00:00:39");
    CHECK(look("wake-sending"));
    reply("sent");
    SILENT();
    CHECK(look("wake-sent"));
    press(OS_KEY_DOWN, 2);
    stage_press(OS_KEY_ENTER, 0);
    ASKED("wake", "02:00:00:00:00:14");
    refuse(OS_DENIED);
    CHECK(look("wake-not-sent"));

    to(ME);
    ASKED("info", "");
    reply(HOME_NET);
    CHECK(look("my-network"));
    stage_wait(2000);
    ASKED("info", "");
    reply("dns\t0.0.0.0\ngateway\t0.0.0.0\nmask\t255.255.0.0\naddress\t198.51.100.200\n"
          "security\topen\nchannel\t13\nrssi\t-101\nname\tA network with name of 32 bytes.\n");
    CHECK(look("my-network-long"));
    stage_wait(2000);
    ASKED("info", "");
    refuse(OS_OFFLINE);
    CHECK(look("offline"));
    stage_press(OS_KEY_ESC, 0);
    ASKED("info", "");
    CHECK(look("drawer-offline"));
    refuse(OS_OFFLINE);
    press(OS_KEY_LEFT, 4);
    stage_press(OS_KEY_ENTER, 0);
    ASKED("scan", "");
    CHECK(look("searching-alone"));
    refuse(OS_OFFLINE);
    CHECK(look("offline-search"));
    stage_close();

    stage_forget();
    start();
    to(WAKE);
    SILENT();
    CHECK(look("who"));
    stage_press(OS_KEY_ENTER, 0);
    SILENT();
    to(PING);
    CHECK(look("address-only-router"));
    /* A ping by name that answers: the row kept for it reads the host, not the address it resolved
     * to, until the owner names it, and choosing that row asks the host afresh, not the old address. */
    stage_type("wikipedia.org\n");
    ASKED("ping", "wikipedia.org");
    reply(echo_of(42, 12)); /* Resolves to 192.0.2.42. */
    CHECK(mind->who >= 0 && !mind->is.device[mind->who].name[0]); /* No owner name was stored. */
    to(PING); /* Back to the picker list. */
    CHECK(look("ping-host-row"));
    press(OS_KEY_DOWN, 1); /* Onto the kept row. */
    /* A reverse lookup for the same address gives a different name (text-lb.esams.wikimedia.org for
     * wikipedia.org). The typed host must still win on the chosen row, so the label does not flip
     * the moment the cursor lands; whose() already prefers the host, and the row follows it. */
    copy_text(mind->found, sizeof mind->found, "text-lb.esams.wikimedia.org");
    stage_wait(70); /* One frame: the changed name would repaint the row. */
    CHECK(mind->found[0]); /* The lookup name is present, and still loses to the host. */
    CHECK(look("ping-host-chosen")); /* Chosen row: wikipedia.org, not the reverse name. */
    mind->found[0] = 0;
    stage_press(OS_KEY_ENTER, 0);
    ASKED("ping", "wikipedia.org"); /* The host again, not 192.0.2.42. */
    reply(echo_of(42, 15));
    CHECK(look("ping-host-again"));
    stage_close();
    stage_forget(); /* The host-row device was saved; the next scene starts without it. */
    begin();
    press(OS_KEY_RIGHT, 1);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(look("address-none"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(mind->view, PICK);
    stage_close();
}

#define POLISH_NET "name\tDom\nrssi\t-44" NET WAY

static void test_polish(void)
{
    stage_forget();
    stage_language("pl");
    begin();
    reply(POLISH_NET);
    CHECK(look("pl-drawer"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(look("pl-searching"));
    reply(AROUND);
    CHECK(look("pl-networks"));
    press(OS_KEY_RIGHT, 5);
    CHECK(look("pl-network"));
    stage_press(OS_KEY_ESC, 0); /* Back to the list before opening the monitor. */
    expected = asked_count;
    stage_press(OS_KEY_TAB, 0);
    ASKED("signal", "");
    reply("-44");
    for (int i = 0; i < 6; i++) {
        until_asked(1200);
        ASKED("signal", "");
        char dbm[8];
        snprintf(dbm, sizeof dbm, "%d", (int[]){-50, -47, -58, -53, -64, -60}[i]);
        reply(dbm);
    }
    CHECK(look("pl-monitor"));
    stage_press(OS_KEY_ESC, 0); /* Monitor to the list, which is already on no network. */
    put("NAS", 12);
    put("Łazienka", 57);
    stage_press(OS_KEY_ESC, 0); /* The list to the drawer. */
    reply(POLISH_NET);
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    press(OS_KEY_DOWN, 2);
    CHECK(look("pl-address"));
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(look("pl-forget"));
    stage_press(OS_KEY_ESC, 0);
    stage_type("20\n");
    CHECK(look("pl-ping-waiting"));
    reply(echo_of(20, 11));
    CHECK(look("pl-ping-first"));
    stage_press(OS_KEY_ENTER, 0);
    stage_type("Żółw");
    CHECK(look("pl-naming"));
    stage_press(OS_KEY_ENTER, 0);
    for (int i = 0; i < 12; i++) {
        stage_wait(480);
        reply(echo_of(20, i == 7 ? MS_NONE : 8 + i * 5 % 11));
        if (i == 7)
            CHECK(look("pl-ping-silence"));
    }
    CHECK(look("pl-ping"));
    stage_press(OS_KEY_ESC, 0);
    reply(POLISH_NET);
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    press(OS_KEY_DOWN, 1);
    stage_press(OS_KEY_ENTER, 0);
    reply(echo_of(12, 3));
    for (int i = 0; i < PORTS; i++)
        reply(0x75 >> i & 1 ? "open\n" : "closed\n");
    CHECK(look("pl-ports"));
    stage_press(OS_KEY_ESC, 0);
    reply(POLISH_NET);
    stage_press(OS_KEY_ENTER, 0);
    stage_type("12:8000-8004\n"); /* A range, to see the Polish words for the states. */
    reply(echo_of(12, 3));
    reply("8000\topen\n8001\tclosed\n8002\tsilent\n8003\tclosed\n8004\topen\n");
    CHECK(look("pl-range"));
    stage_press(OS_KEY_ESC, 0);
    reply(POLISH_NET);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_TAB, 0); /* A sweep, to see the Polish words. */
    stage_wait(5000);           /* The wait screen, with its seconds, in Polish. */
    CHECK(look("pl-sweep-counting"));
    reply("192.0.2.1\t02:00:00:00:00:01\n192.0.2.12\t02:00:00:00:00:0c\n"
          "192.0.2.80\t02:00:00:00:00:50\n");
    CHECK(look("pl-sweep"));
    stage_press(OS_KEY_ESC, 0); /* The sweep's screen back to the address list. */
    stage_press(OS_KEY_ESC, 0); /* And the list back to the drawer. */
    reply(POLISH_NET);
    stage_press(OS_KEY_ENTER, 0);
    stage_type("example.org\n");
    reply("198.51.100.7\t23\t\n");
    refuse(OS_DENIED);
    CHECK(look("pl-too-far"));
    stage_press(OS_KEY_ESC, 0);
    reply(POLISH_NET);
    stage_press(OS_KEY_ENTER, 0);
    stage_type("example.org\n");
    refuse(OS_FAILED_REQUEST);
    CHECK(look("pl-unknown"));
    stage_press(OS_KEY_ESC, 0);
    reply(POLISH_NET);
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_ENTER, 0);
    reply("sent");
    CHECK(look("pl-wake"));
    mind->is.count = 0;
    save(mind);
    stage_press(OS_KEY_ESC, 0);
    reply(POLISH_NET);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(look("pl-who"));
    stage_press(OS_KEY_ESC, 0);
    reply(POLISH_NET);
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    reply(POLISH_NET);
    CHECK(look("pl-my-network"));
    stage_wait(2000);
    refuse(OS_OFFLINE);
    CHECK(look("pl-offline"));
    stage_press(OS_KEY_ESC, 0);
    refuse(OS_OFFLINE);
    CHECK(look("pl-drawer-offline"));
    press(OS_KEY_LEFT, 4);
    stage_press(OS_KEY_ENTER, 0);
    refuse(OS_OFFLINE);
    CHECK(look("pl-offline-search"));
    stage_close();
    char text[48];
    static const char *const wants[] = {"0 sieci", "1 sieć", "2 sieci", "5 sieci", "22 sieci"};
    for (int i = 0; i < 5; i++) {
        text_networks("pl", text, sizeof text, (int[]){0, 1, 2, 5, 22}[i]);
        CHECK(!strcmp(text, wants[i]));
    }
    CHECK(!strcmp(text_networks("en", text, sizeof text, 1), "1 network"));
    CHECK(!strcmp(text_networks("en", text, sizeof text, 2), "2 networks"));
    /* The drop tally in both languages, and a resolved address. */
    static const char *const drops[] = {"0 zanik\u00f3w", "1 zanik", "2 zaniki", "5 zanik\u00f3w"};
    for (int i = 0; i < 4; i++) {
        text_drops("pl", text, sizeof text, (unsigned[]){0, 1, 2, 5}[i]);
        CHECK(!strcmp(text, drops[i]));
    }
    text_drops("en", text, sizeof text, 1);
    CHECK(!strcmp(text, "1 drop"));
    text_drops("en", text, sizeof text, 3);
    CHECK(!strcmp(text, "3 drops"));
    text_resolved("en", text, sizeof text, "198.51.100.9");
    CHECK(!strcmp(text, "is 198.51.100.9"));
    text_resolved("pl", text, sizeof text, "198.51.100.9");
    CHECK(!strcmp(text, "to 198.51.100.9"));
    stage_language("en");
}

/* A few screens in the other languages: the list, the monitor, and a typed name resolved. */
static void test_language(const char *language, const char *net)
{
    char name[32];
#define LOOK(what) (snprintf(name, sizeof name, "%s-" what, language), look(name))
    stage_forget();
    stage_language(language);
    begin();
    reply(net);
    CHECK(LOOK("drawer"));
    to(WIFI);
    expected = asked_count - 1;
    ASKED("scan", "");
    reply(AROUND);
    CHECK(LOOK("networks"));
    expected = asked_count;
    stage_press(OS_KEY_TAB, 0);
    ASKED("signal", "");
    reply("-44");
    for (int i = 0; i < 6; i++) {
        until_asked(1200);
        ASKED("signal", "");
        char dbm[8];
        snprintf(dbm, sizeof dbm, "%d", (int[]){-48, -52, -47, -58, -55, -61}[i]);
        reply(dbm);
    }
    CHECK(LOOK("monitor"));
    press(OS_KEY_ESC, 2); /* Monitor to the list to the drawer. */
    to(PING);
    SILENT();
    stage_type("example.org");
    CHECK(LOOK("address"));
    stage_close();
    stage_language("en");
#undef LOOK
}

/* Every text that has a place of its own fits it, in every language. */
static void test_widths(void)
{
    static const struct {
        int text;
        os_font_t font;
        int room;
    } places[] = {
        {TEXT_WIFI, CaptionB, 58},     {TEXT_PING, CaptionB, 58},     {TEXT_PORTS, CaptionB, 58},
        {TEXT_WAKE, CaptionB, 58},     {TEXT_ME_TILE, CaptionB, 58},
        {TEXT_NO_WIFI, Title, 113},
        {TEXT_CONNECT, SmallB, 216},   {TEXT_TURN_ON, SmallB, 216},   {TEXT_SEARCHING, Title, 113},
        {TEXT_BACK_SOON, SmallB, 216}, {TEXT_NO_NETWORKS, Medium, 216}, {TEXT_TYPE, Small, 216},
        {TEXT_SILENCE, Title, 113},    {TEXT_TO_NAME, SmallB, 212},   {TEXT_WAITING, SmallB, 212},
        {TEXT_FULL, SmallB, 212},      {TEXT_WHAT_NAME, Medium, 150}, {TEXT_NAME_KEYS, Small, 216},
        {TEXT_UNNAMED, Medium, 150},
        {TEXT_NOT_SAVED, SmallB, 212}, {TEXT_TOO_FAR, Title, 113},    {TEXT_ONLY_NEAR, SmallB, 216},
        {TEXT_FILES, Caption, 49},     {TEXT_WEB, Caption, 49},       {TEXT_PANEL, Caption, 49},
        {TEXT_PRINT, Caption, 49},     {TEXT_WHO, Title, 113},        {TEXT_FAILED, Title, 113},
        {TEXT_RETRY, SmallB, 216},     {TEXT_UNKNOWN, Title, 113},
        {TEXT_NO_SUCH_NAME, SmallB, 216},
        {TEXT_WATCHING, Medium, 140},  {TEXT_RESET, Caption, 112},    {TEXT_WATCH_HINT, Caption, 150},
    };
    for (int l = 0; l < TEXT_LANGUAGES; l++)
        for (size_t i = 0; i < sizeof places / sizeof *places; i++) {
            const char *t = text_in(text_codes[l], (text_t)places[i].text);
            int w = width(t, places[i].font);
            if (w > places[i].room)
                printf("\"%s\" is %d wide, there is room for %d\n", t, w, places[i].room);
            CHECK(w <= places[i].room);
        }
    for (int l = 0; l < TEXT_LANGUAGES; l++) {
        /* The heads of the list, next to the most networks and next to a search. */
        char title[48], right[48];
        const char *t = text_in(text_codes[l], TEXT_AGAIN);
        text_clearest(text_codes[l], title, sizeof title, 13);
        text_networks(text_codes[l], right, sizeof right, NETS);
        CHECK(width(title, Medium) <= 140 && width(title, Medium) + 8 + width(right, Small) <= 216);
        CHECK(width(title, Medium) + 8 + width(t, Small) <= 216);
        const char *none = text_in(text_codes[l], TEXT_NO_NETWORKS);
        CHECK(width(none, Medium) + 8 + width(t, Small) <= 216);
        /* Nobody to wake: two rows under the big words. */
        int rows = 0;
        for (t = text_in(text_codes[l], TEXT_WHO_HINT); *t; rows++)
            t = line_next(t, line_bytes(t, Small, 216));
        CHECK(rows <= 2);
    }
}

/* --- Whole ways through --- */

static void test_ping(void)
{
    fresh();
    to(PING);
    stage_type("1");
    CHECK(stage_typing()); /* The dot has the key of an arrow. */
    stage_type("2");
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!stage_typing());
    ASKED("ping", "192.0.2.12");
    CHECK_EQ(last_limit, PING_MOST);
    /* One after the other, 480 ms apart, however soon the answer comes. */
    int64_t was = asked_at;
    for (int i = 0; i < 20; i++) {
        stage_wait(i * 10);
        CHECK_EQ(asked_count, expected);
        reply(echo_of(12, i * 10));
        until_asked(480);
        ASKED("ping", "192.0.2.12");
        CHECK(asked_at - was >= 480000 && asked_at - was < 500000);
        was = asked_at;
    }
    /* After two seconds without an answer the next one goes at once, and not before. */
    stage_wait(2000);
    CHECK_EQ(asked_count, expected);
    CHECK(open_now);
    reply(echo_of(12, MS_NONE));
    ASKED("ping", "192.0.2.12");
    CHECK(asked_at - was < 2100000);
    CHECK_EQ(mind->answers, 21);
    CHECK(!strcmp(mind->on.right, "loss 5%"));
    CHECK(!strcmp(mind->on.line, "average 95 ms, worst 190"));
    CHECK_EQ(mind->is.count, 1);

    /* Leaving takes the request along. */
    int cancels = cancelled;
    stage_press(OS_KEY_ESC, 0);
    CHECK_EQ(cancelled, cancels + 1);
    ASKED("info", "");
    reply(HOME_NET);
    SILENT();

    /* By whole address, outside: kept without a MAC, and not to be woken. */
    to(PING);
    stage_type("198.51.100.7\n");
    ASKED("ping", "198.51.100.7");
    reply("198.51.100.7\t23\t\n");
    CHECK_EQ(mind->is.count, 2);
    CHECK(!mind->is.device[1].has_mac);

    /* By name: looked up once, then by address. The heading stays what was typed. */
    to(PING);
    stage_type("Example.ORG\n");
    expected = asked_count - 1;
    ASKED("ping", "example.org");
    reply("198.51.100.80\t30\t\n");
    CHECK(!strcmp(mind->on.text, "example.org"));
    stage_wait(480);
    ASKED("ping", "198.51.100.80");
    /* An answer about another address is not taken. */
    reply("198.51.100.81\t30\t\n");
    CHECK_EQ(mind->trouble, FAILED);
    CHECK_EQ(mind->answers, 1);
    stage_wait(5000);
    ASKED("ping", "198.51.100.80");
    reply("198.51.100.80\t31\t\n");
    CHECK_EQ(mind->trouble, FINE);
    CHECK_EQ(mind->answers, 2);

    /* The name, through Enter, and it is there after the app starts again. */
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_typing());
    int count = asked_count;
    stage_wait(5000);
    CHECK_EQ(asked_count, count);
    CHECK(!open_now);
    stage_type("  A.b  \n");
    CHECK(!stage_typing());
    expected = asked_count - 1;
    ASKED("ping", "198.51.100.80");
    CHECK(!strcmp(mind->is.device[2].name, "A.b"));
    CHECK(!strcmp(mind->on.text, "A.b"));
    stage_press(OS_KEY_ENTER, 0); /* Esc leaves the name alone. */
    stage_type("xyz");
    stage_press(OS_KEY_ESC, 0);
    CHECK(!strcmp(mind->is.device[2].name, "A.b"));
    CHECK_EQ(mind->view, TOOL);
    stage_close();
    start();
    CHECK_EQ(mind->is.count, 3);
    CHECK(!strcmp(mind->is.device[2].name, "A.b"));

    /* Loss, average and worst are of the last 200. */
    to(PING);
    stage_type("12\n");
    ASKED("ping", "192.0.2.12");
    for (int i = 0; i < 230; i++) {
        reply(echo_of(12, i < 30 ? 500 : i < 80 ? MS_NONE : 20));
        stage_wait(480);
        ASKED("ping", "192.0.2.12");
        if (i % 40 == 0)
            CHECK(as_new());
    }
    CHECK(!strcmp(mind->on.right, "loss 25%"));
    CHECK(!strcmp(mind->on.line, "average 20 ms, worst 20"));

    /* The router has a name of its own, is not kept and cannot be named. */
    to(PING);
    stage_press(OS_KEY_ENTER, 0);
    ASKED("ping", "192.0.2.1");
    reply(echo_of(1, 2));
    CHECK(!strcmp(mind->on.text, "router"));
    CHECK(!strcmp(mind->on.line, "average 2 ms, worst 2"));
    CHECK_EQ(mind->is.count, 3);
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(mind->view, TOOL);
    stage_close();
}

/* What Enter must not send. */
static void test_refused(void)
{
    static const char *const wrong[] = {"0",       "255",       "999",      "1234",     "1.2.3",
                                        "1.2.3.4.5", "192.0.2.256", "192..2.1", "1.2.3.",
                                        "a..b",    "a-",        "0.0.0.0",  "a."};
    static const struct {
        const char *typed, *sent;
    } right[] = {{"1", "192.0.2.1"},     {"254", "192.0.2.254"}, {"007", "192.0.2.7"},
                 {"nas", "nas"},         {"1a", "1a"},
                 {"198.51.100.255", "198.51.100.255"},
                 {"a-1.b_c", "a-1.b_c"}};
    fresh();
    for (int t = PING; t <= PORT; t++) {
        for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) {
            to((tool_t)t);
            stage_type(wrong[i]);
            stage_press(OS_KEY_ENTER, 0);
            CHECK_EQ(mind->view, PICK);
            CHECK(!strcmp(mind->typed, wrong[i]));
            SILENT();
            CHECK(as_new());
        }
        for (size_t i = 0; i < sizeof right / sizeof *right; i++) {
            to((tool_t)t);
            stage_type(right[i].typed);
            stage_press(OS_KEY_ENTER, 0);
            ASKED("ping", right[i].sent);
        }
    }
    /* Signs that are in no address, and more of them than there is room for. */
    to(PING);
    stage_type("a b!@\n");
    ASKED("ping", "ab");
    to(PING);
    for (int i = 0; i < 80; i++)
        stage_type("x");
    CHECK_EQ(strlen(mind->typed), TYPED_ROOM - 1);
    CHECK(as_new());
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(mind->view, TOOL);
    expected = asked_count;
    /* An arrow goes back to the list and to the arrow keys. */
    to(PING);
    stage_type("12");
    stage_press(OS_KEY_DOWN, OS_FN);
    CHECK(!mind->typed[0] && !stage_typing());
    CHECK(as_new());
    stage_close();
}

static void test_forget(void)
{
    fresh();
    put("NAS", 12);
    put("", 13);
    to(PING);
    stage_press(OS_KEY_BACKSPACE, 0); /* The router stays. */
    CHECK(!mind->asking);
    press(OS_KEY_DOWN, 1);
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(mind->asking && !mind->yes);
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(mind->is.count, 2);
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_LEFT, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(mind->is.count, 2);
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(mind->is.count, 1);
    CHECK(as_new());
    stage_press(OS_KEY_BACKSPACE, 0); /* The one that took its place, and is the last. */
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(mind->is.count, 0);
    CHECK_EQ(mind->at, 0);
    CHECK(as_new());
    /* Holding Backspace takes the letters away and asks nothing. */
    put("NAS", 12);
    press(OS_KEY_DOWN, 1);
    stage_type("abc");
    stage_hold(OS_KEY_BACKSPACE, 1500);
    CHECK(!mind->typed[0] && !mind->asking);
    stage_close();
    start();
    CHECK_EQ(mind->is.count, 1);
    SILENT();
    stage_close();
}

static void test_ports(void)
{
    /* By name: the address comes with the first answer. Silence does not stop the ports. */
    fresh();
    to(PORT);
    stage_type("nas.example\n");
    ASKED("ping", "nas.example");
    reply("192.0.2.12\t-\t\n");
    CHECK_EQ(mind->is.count, 0);
    ASKED("ports", "192.0.2.12\t22");
    CHECK_EQ(last_limit, WORD_MOST);
    reply("open");
    ASKED("ports", "192.0.2.12\t53");
    refuse(OS_IN_USE); /* The same one again, soon. */
    CHECK_EQ(mind->trouble, FINE);
    CHECK_EQ(asked_count, expected);
    stage_wait(1000);
    ASKED("ports", "192.0.2.12\t53");
    refuse(OS_OFFLINE);
    CHECK_EQ(mind->trouble, OFFLINE);
    stage_wait(4800);
    CHECK_EQ(asked_count, expected);
    stage_wait(200);
    ASKED("ports", "192.0.2.12\t53");
    reply("closed");
    CHECK_EQ(mind->trouble, FINE);
    CHECK(as_new());
    ASKED("ports", "192.0.2.12\t80");
    int cancels = cancelled;
    stage_press(OS_KEY_ESC, 0);
    CHECK_EQ(cancelled, cancels + 1);
    ASKED("info", "");
    cancels = cancelled;
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    CHECK_EQ(cancelled, cancels + 1);
}

static void test_offline(void)
{
    stage_forget();
    begin();
    for (int i = 0; i < 4; i++) {
        ASKED("info", "");
        refuse(OS_OFFLINE);
        CHECK_EQ(mind->link, OFF);
        stage_wait(4800);
        CHECK_EQ(asked_count, expected);
        stage_wait(200);
    }
    ASKED("info", "");
    reply(HOME_NET);
    CHECK_EQ(mind->link, ON);
    CHECK(as_new());
    unsigned drawn = stage_drawn();
    stage_wait(600000);
    SILENT();
    CHECK_EQ(stage_drawn(), drawn);

    /* Ping goes on where it was. */
    to(PING);
    stage_type("20\n");
    ASKED("ping", "192.0.2.20");
    reply(echo_of(20, 5));
    stage_wait(480);
    ASKED("ping", "192.0.2.20");
    refuse(OS_OFFLINE);
    CHECK_EQ(mind->trouble, OFFLINE);
    CHECK_EQ(mind->answers, 1);
    stage_wait(5000);
    ASKED("ping", "192.0.2.20");
    refuse(OS_OFFLINE);
    stage_wait(5000);
    ASKED("ping", "192.0.2.20");
    reply(echo_of(20, 6));
    CHECK_EQ(mind->trouble, FINE);
    CHECK_EQ(mind->answers, 2);
    CHECK(as_new());

    /* The list of addresses waits for the network and then has the router. */
    stage_close();
    begin();
    ASKED("info", "");
    press(OS_KEY_RIGHT, 1);
    stage_press(OS_KEY_ENTER, 0);
    ASKED("info", "");
    CHECK_EQ(rows(mind), 1);
    stage_press(OS_KEY_DOWN, 0); /* Somebody has looked at the first device. */
    refuse(OS_OFFLINE);
    CHECK_EQ(mind->trouble, OFFLINE);
    stage_wait(5000);
    ASKED("info", "");
    reply(HOME_NET);
    SILENT();
    CHECK_EQ(mind->trouble, FINE);
    CHECK_EQ(rows(mind), 2);
    CHECK_EQ(mind->at, 1); /* Still that device. */
    CHECK(as_new());

    /* Waking waits for the network too. */
    to(WAKE);
    stage_press(OS_KEY_ENTER, 0);
    ASKED("wake", "02:00:00:00:00:14");
    stage_press(OS_KEY_ENTER, 0); /* Not twice. */
    CHECK_EQ(asked_count, expected);
    refuse(OS_OFFLINE);
    CHECK_EQ(mind->trouble, OFFLINE);
    stage_wait(5000);
    ASKED("wake", "02:00:00:00:00:14");
    reply("sent\n");
    CHECK_EQ(mind->wake[0], SENT);
    stage_wait(60000);
    SILENT();

    /* My network, every two seconds. */
    to(ME);
    for (int i = 0; i < 5; i++) {
        ASKED("info", "");
        reply(HOME_NET);
        stage_wait(1900);
        CHECK_EQ(asked_count, expected);
        stage_wait(100);
    }
    stage_close();
}

static void test_search(void)
{
    /* Before anybody knows whether there is a connection, that is asked first. */
    stage_forget();
    begin();
    ASKED("info", "");
    stage_press(OS_KEY_ENTER, 0);
    ASKED("info", "");
    CHECK(as_new());
    reply(HOME_NET);
    ASKED("scan", "");
    CHECK_EQ(last_limit, SCAN_MOST);
    CHECK(look("searching"));
    reply(AROUND);
    press(OS_KEY_RIGHT, 4);
    CHECK(!strcmp(mind->nets[mind->net].name, "Office_down"));

    /* The same network stays chosen, and the picture until the answer. */
    static uint16_t was[GFX_W * GFX_H];
    memcpy(was, stage_pixels(), sizeof was);
    stage_press(' ', 0);
    ASKED("scan", "");
    stage_press(' ', 0);
    stage_wait(1500);
    CHECK_EQ(asked_count, expected);
    CHECK(!memcmp(was, stage_pixels(), sizeof was));
    reply("6\t-40\topen\tOther\n6\t-61\twpa3\tOffice_down\n");
    CHECK_EQ(mind->count, 2);
    CHECK(!strcmp(mind->nets[mind->net].name, "Office_down"));
    CHECK(as_new());
    stage_press(' ', 0);
    ASKED("scan", "");
    reply("6\t-40\topen\tOther\n");
    CHECK_EQ(mind->net, -1);
    CHECK(as_new());
    stage_press(' ', 0);
    ASKED("scan", "");
    int cancels = cancelled;
    stage_press(OS_KEY_ESC, 0);
    CHECK_EQ(mind->view, DRAWER);
    CHECK_EQ(cancelled, cancels + 1);
    ASKED("info", "");
    refuse(OS_FAILED_REQUEST);

    /* Without Wi-Fi it is said, and the search goes on by itself. */
    to(WIFI);
    ASKED("scan", "");
    refuse(OS_OFFLINE);
    CHECK_EQ(mind->trouble, OFFLINE);
    stage_wait(5000);
    ASKED("scan", "");
    reply(AROUND);
    CHECK_EQ(mind->trouble, FINE);
    CHECK_EQ(mind->count, 9);
    unsigned drawn = stage_drawn();
    stage_wait(600000);
    SILENT();
    CHECK_EQ(stage_drawn(), drawn);
    stage_close();
}

/* --- Broken answers --- */

static const char *const good[] = {
    [GET_INFO] = HOME_NET,
    [GET_SCAN] = AROUND,
    [GET_PING] = "192.0.2.12\t14\t02:00:00:00:00:12\n",
    [GET_PORT] = "closed\n",
    [GET_WAKE] = "sent\n",
};

/* A fresh start with one request of this kind open. */
static void wait_for(job_t job)
{
    stage_close();
    stage_forget();
    start();
    put("NAS", 12);
    if (job == GET_INFO) {
        to(ME);
    } else if (job == GET_SCAN) {
        to(WIFI);
        reply(good[GET_SCAN]);
        press(OS_KEY_RIGHT, 2);
        stage_press(' ', 0);
    } else if (job == GET_PING || job == GET_PORT) {
        to(job == GET_PING ? PING : PORT);
        stage_press(OS_KEY_DOWN, 0);
        stage_press(OS_KEY_ENTER, 0);
        if (job == GET_PORT)
            reply(good[GET_PING]);
    } else {
        to(WAKE);
        stage_press(OS_KEY_ENTER, 0);
    }
    CHECK(open_now);
    CHECK_EQ(mind->job, job);
    expected = asked_count;
}

/* What an answer may change. */
typedef struct {
    info_t info;
    net_t nets[NETS];
    int8_t count;
    saved_t is;
    uint32_t answers;
    int16_t past[HISTORY];
    uint8_t port, open_ports;
} facts_t;

static void facts(facts_t *f)
{
    memset(f, 0, sizeof *f);
    f->info = mind->info;
    memcpy(f->nets, mind->nets, sizeof f->nets);
    f->count = mind->count;
    f->is = mind->is;
    f->answers = mind->answers;
    memcpy(f->past, mind->past, sizeof f->past);
    f->port = mind->port;
    f->open_ports = mind->open_ports;
}

static void test_broken(void)
{
    static const struct {
        job_t job;
        const char *text;
        int size; /* 0: up to its end. */
    } cases[] = {
        {GET_INFO, "", 0},
        {GET_INFO, "name\tHome\n", 0},
        {GET_INFO, "name\tHome\nrssi\tstrong" NET WAY, 0},
        {GET_INFO, "name\tHome\nrssi\t-4x" NET WAY, 0},
        {GET_INFO, "name\tHome\nrssi\t44" NET WAY, 0},
        {GET_INFO, "name\tHome\nrssi\t" NET WAY, 0},
        {GET_INFO, "name\tHome\nrssi" NET WAY, 0},
        {GET_INFO, "name\tHome" NET WAY, 0},                    /* No rssi. */
        {GET_INFO, "name\tHome\nname\tHome\nrssi\t-44" NET WAY, 0},
        {GET_INFO, "name\tHome\nrssi\t-44\nspeed\t54" NET WAY, 0},
        {GET_INFO, "name\tHo\tme\nrssi\t-44" NET WAY, 0},
        {GET_INFO, "name\tHo\x1bme\nrssi\t-44" NET WAY, 0},
        {GET_INFO, "name\tHo\x7fme\nrssi\t-44" NET WAY, 0},
        {GET_INFO, "name\tHome\nrssi\t-44" NET "gateway\t192.0.2.1\ndns\t192.0.2.1", 0}, /* Cut. */
        {GET_INFO, "name\tHome\nrssi\t-44" NET "gateway\t192.0.2\ndns\t192.0.2.1\n", 0},
        {GET_INFO, "name\tHome\nrssi\t-44" NET "gateway\t192.0.2.1\n", 0},
        {GET_INFO, HOME_NET "\n", 0},
        {GET_INFO, "name\tHome\nrssi\t-44\nchannel\t1\nsecurity\twpa2\naddress\t0.0.0.0\n"
                   "mask\t255.255.255.0\n" WAY, 0},
        {GET_INFO, "name\tHome\nrssi\t-44\nchannel\t1\nsecurity\twpa2\naddress\t192.0.2.9\n"
                   "mask\t255.0.255.0\n" WAY, 0},
        {GET_INFO, "name\tHome\nrssi\t-44\nchannel\t15\nsecurity\twpa2\naddress\t192.0.2.9\n"
                   "mask\t255.255.255.0\n" WAY, 0},
        {GET_INFO, "name\tHome\nrssi\t-44\nchannel\t1\nsecurity\twpa4\naddress\t192.0.2.9\n"
                   "mask\t255.255.255.0\n" WAY, 0},
        {GET_INFO, "name\tHo\0e\nrssi\t-44" NET WAY, sizeof("name\tHo\0e\nrssi\t-44" NET WAY) - 1},
        {GET_INFO, "name\t123456789012345678901234567890123\nrssi\t-44" NET WAY, 0},
        {GET_SCAN, "1\t-44\twpa2\n", 0},
        {GET_SCAN, "1\t-44\twpa2\tHome", 0},
        {GET_SCAN, "1\t-44\twpa2\tHome\n6\t-5", 0},
        {GET_SCAN, "1\t-44\twpa2\tHome\n\n", 0},
        {GET_SCAN, "0\t-44\twpa2\tHome\n", 0},
        {GET_SCAN, "36\t-44\twpa2\tHome\n", 0},
        {GET_SCAN, "one\t-44\twpa2\tHome\n", 0},
        {GET_SCAN, "1\t-44\tWPA2\tHome\n", 0},
        {GET_SCAN, "1\t-44\t\tHome\n", 0},
        {GET_SCAN, "1\t-44\twpa2\tHo\tme\n", 0},
        {GET_SCAN, "1\t-44\twpa2\tHo\rme\n", 0},
        {GET_SCAN, "1\t-200\twpa2\tHome\n", 0},
        {GET_SCAN, "1\t-44\twpa2\t123456789012345678901234567890123\n", 0},
        {GET_SCAN, "1\t-44\twpa2\tHome\n2\t-44\twpa2\tHo\0me\n", 33},
        {GET_PING, "", 0},
        {GET_PING, "\n", 0},
        {GET_PING, "192.0.2.12\n", 0},
        {GET_PING, "192.0.2.12\t14\n", 0},
        {GET_PING, "192.0.2.12\t14\t02:00:00:00:00:12", 0},
        {GET_PING, "192.0.2.12\t14\t02:00:00:00:00:1\n", 0},
        {GET_PING, "192.0.2.12\t14\t02:00:00:00:00:1g\n", 0},
        {GET_PING, "192.0.2.12\t14\t02-00-00-00-00-12\n", 0},
        {GET_PING, "192.0.2.12\t14\t02:00:00:00:00:12\tmore\n", 0},
        {GET_PING, "192.0.2.12\t14\t02:00:00:00:00:12\n192.0.2.12\t14\t\n", 0},
        {GET_PING, "192.0.2.12\t\t\n", 0},
        {GET_PING, "192.0.2.12\t-1\t\n", 0},
        {GET_PING, "192.0.2.12\t14ms\t\n", 0},
        {GET_PING, "192.0.2.12\t10000\t\n", 0},
        {GET_PING, "192.0.2.12\t65550\t\n", 0},
        {GET_PING, "192.0.2.13\t14\t\n", 0},
        {GET_PING, "0.0.0.0\t14\t\n", 0},
        {GET_PING, "nas.example\t14\t\n", 0},
        {GET_PORT, "", 0},
        {GET_PORT, "ope", 0},
        {GET_PORT, "opened", 0},
        {GET_PORT, "Open", 0},
        {GET_PORT, "open\n\n", 0},
        {GET_PORT, "open\0", 5},
        {GET_WAKE, "", 0},
        {GET_WAKE, "sen", 0},
        {GET_WAKE, "sent now", 0},
    };
    static facts_t was, is;
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        job_t job = cases[i].job;
        wait_for(job);
        facts(&was);
        stage_reply(cases[i].text,
                    cases[i].size ? cases[i].size : (int)strlen(cases[i].text));
        stage_wait(70);
        facts(&is);
        bool said = job == GET_WAKE ? mind->wake[0] == NOT_SENT : mind->trouble == FAILED;
        if (!said || memcmp(&was, &is, sizeof is))
            printf("broken answer %zu was taken\n", i);
        CHECK(said);
        CHECK(!memcmp(&was, &is, sizeof is));
        CHECK(as_new());
        if (job == GET_WAKE)
            continue;
        /* And it goes on by itself. */
        stage_wait(5000);
        CHECK_EQ(asked_count, expected + 1);
        reply(good[job]);
        CHECK_EQ(mind->trouble, FINE);
        CHECK(as_new());
    }
    /* Longer than any right answer: the system refuses it. */
    static char longest[SCAN_MOST + 2];
    memset(longest, 'x', sizeof longest - 1);
    for (int job = GET_INFO; job <= GET_WAKE; job++) {
        wait_for((job_t)job);
        facts(&was);
        reply(longest);
        facts(&is);
        CHECK(job == GET_WAKE ? mind->wake[0] == NOT_SENT : mind->trouble == FAILED);
        CHECK(!memcmp(&was, &is, sizeof is));
    }
    /* Every error for every request. */
    static const int errors[] = {OS_UNCONFIGURED, OS_OFFLINE, OS_DENIED, OS_FAILED_REQUEST,
                                 OS_TOO_LARGE,    OS_IN_USE,  OS_CHANGED};
    for (int job = GET_INFO; job <= GET_WAKE; job++)
        for (size_t i = 0; i < sizeof errors / sizeof *errors; i++) {
            wait_for((job_t)job);
            facts(&was);
            refuse(errors[i]);
            facts(&is);
            CHECK(!memcmp(&was, &is, sizeof is));
            CHECK(as_new());
            bool wake = job == GET_WAKE;
            int want = errors[i] == OS_IN_USE                       ? FINE
                       : errors[i] == OS_OFFLINE                    ? OFFLINE
                       : wake                                       ? FINE
                       : job == GET_PORT && errors[i] == OS_DENIED  ? TOO_FAR
                                                                    : FAILED;
            CHECK_EQ(mind->trouble, want);
        }

    /* The most networks, with the longest lines, and one more. */
    char many[SCAN_MOST + 64] = "";
    for (int i = 0; i < NETS; i++)
        strcat(many, "14\t-127\tother\t12345678901234567890123456789012\n");
    CHECK_EQ(strlen(many), SCAN_MOST);
    wait_for(GET_SCAN);
    reply(many);
    CHECK_EQ(mind->count, NETS);
    CHECK(as_new());
    many[0] = 0;
    for (int i = 0; i <= NETS; i++)
        strcat(many, "1\t-50\topen\ta\n");
    wait_for(GET_SCAN);
    reply(many);
    CHECK_EQ(mind->trouble, FAILED);
    CHECK_EQ(mind->count, 9);
    /* Names that are not UTF-8 are other people's, so they are shown as well as it goes. */
    wait_for(GET_SCAN);
    reply("1\t-50\topen\t\xff\xfe\xc5\n6\t-50\topen\t\xe2\x80\n");
    CHECK_EQ(mind->count, 2);
    press(OS_KEY_RIGHT, 2);
    CHECK(as_new());
    stage_close();
}

static uint32_t seed = 2026;

static unsigned dice(unsigned below)
{
    seed = seed * 1664525u + 1013904223u;
    return (seed >> 16) % below;
}

/* One to four changes to an answer. Its new length. */
static size_t mutate(char *text, size_t size, size_t room)
{
    static const char *const pieces[] = {"\t", "\n", "-", "0", "9", ":", ".", "\t\t", "\n\n",
                                         "99999", "-128", "255", "256", "\xc5\x82", "\xff", "\x1b[2J",
                                         "%s%n"};
    for (unsigned n = 1 + dice(4); n; n--) {
        size_t at = size ? dice((unsigned)size) : 0;
        unsigned way = dice(6);
        if (way == 0 && size) {
            text[at] = (char)dice(256);
        } else if (way == 1 && size) {
            text[at] ^= (char)(1 << dice(8));
        } else if (way == 2) { /* Cut off. */
            size = at;
        } else if (way == 3 && size) { /* Something missing. */
            size_t gone = 1 + dice(12);
            gone = at + gone > size ? size - at : gone;
            memmove(text + at, text + at + gone, size - at - gone);
            size -= gone;
        } else if (way == 4) {
            const char *piece = pieces[dice(sizeof pieces / sizeof *pieces)];
            size_t more = strlen(piece);
            if (size + more <= room) {
                memmove(text + at + more, text + at, size - at);
                memcpy(text + at, piece, more);
                size += more;
            }
        } else if (size) { /* A part twice. */
            size_t more = 1 + dice(60);
            more = at + more > size ? size - at : more;
            if (size + more <= room) {
                memmove(text + at + more, text + at, size - at);
                size += more;
            }
        }
    }
    return size;
}

static bool right_net(const net_t *n)
{
    size_t length = strnlen(n->name, sizeof n->name);
    bool right = length <= NET_NAME && n->channel >= 1 && n->channel <= LAST_CHANNEL &&
                 n->security < SECURITIES && n->rssi <= 0 && n->rssi >= -127;
    for (size_t i = 0; right && i < length; i++)
        right = (unsigned char)n->name[i] >= 32 && n->name[i] != 127;
    return right;
}

/* The readers alone, on a copy of exactly the size of the answer, so that the sanitizers see a
 * byte read too far. What is refused changes nothing, and what is taken is right. */
static void test_mutations(void)
{
    enum { ROUNDS = 60000 };
    int taken[6] = {0};
    for (int round = 0; round < ROUNDS; round++) {
        int job = 1 + round % 5;
        char text[SCAN_MOST];
        size_t size = strlen(good[job]);
        memcpy(text, good[job], size);
        size = mutate(text, size, sizeof text);
        char *exact = malloc(size ? size : 1);
        memcpy(exact, text, size);
        bool right = true, took = false;
        if (job == GET_INFO) {
            info_t info, was;
            memset(&info, 0x5a, sizeof info);
            was = info;
            took = read_info(exact, size, &info);
            right = took ? right_net(&info.net) && info.address : !memcmp(&info, &was, sizeof was);
        } else if (job == GET_SCAN) {
            net_t nets[NETS], was[NETS];
            memset(nets, 0x5a, sizeof nets);
            memcpy(was, nets, sizeof was);
            int n = read_scan(exact, size, nets);
            took = n >= 0;
            right = n <= NETS && (took || !memcmp(nets, was, sizeof was));
            for (int i = 0; i < n; i++)
                right = right && right_net(&nets[i]) &&
                        (!i || nets[i].channel >= nets[i - 1].channel);
        } else if (job == GET_PING) {
            echo_t echo, was;
            memset(&echo, 0x5a, sizeof echo);
            echo.has_mac = false;
            was = echo;
            took = read_echo(exact, size, &echo);
            right = took ? echo.ip && echo.ms >= MS_NONE && echo.ms <= MS_MAX &&
                               (!echo.has_mac || single_mac(echo.mac))
                         : echo.ip == was.ip && echo.ms == was.ms;
        } else
            took = answer_is(exact, size, job == GET_PORT ? "closed" : "sent");
        CHECK(right);
        taken[job] += took;
        free(exact);
    }
    printf("mutations: %d rounds, still right: info %d, scan %d, ping %d, ports %d, wake %d\n",
           ROUNDS, taken[1], taken[2], taken[3], taken[4], taken[5]);
    for (int job = 1; job <= 5; job++)
        CHECK(taken[job] > 0 && taken[job] < ROUNDS / 10);

    /* The same through the app: whatever comes, the picture is the one of its state, and the next
     * right answer brings the tool back. */
    for (int job = GET_INFO; job <= GET_WAKE; job++) {
        wait_for((job_t)job);
        for (int round = 0; round < 700; round++) {
            char text[SCAN_MOST];
            size_t size = strlen(good[job]);
            memcpy(text, good[job], size);
            size = mutate(text, size, sizeof text);
            if (!open_now) {
                if (job != GET_WAKE)
                    stage_wait(5000);
                if (job == GET_SCAN)
                    stage_press(' ', 0);
                if (job == GET_WAKE || (!open_now && job == GET_PORT)) {
                    wait_for((job_t)job);
                    round = round > 690 ? 700 : round;
                }
            }
            CHECK(open_now);
            stage_reply(text, (int)size);
            stage_wait(70);
            bool right = mind->count <= NETS && mind->is.count <= DEVICES;
            for (int i = 0; i < mind->count; i++)
                right = right && right_net(&mind->nets[i]);
            CHECK(right);
            if (round % 4 == 0)
                CHECK(as_new());
        }
    }
    CHECK(!unmarked);
    stage_close();
}

/* --- Kept devices --- */

static void answer_from(uint32_t ip, const uint8_t *mac)
{
    echo_t e = {.ip = ip, .ms = 3, .has_mac = mac != NULL};
    if (mac)
        memcpy(e.mac, mac, 6);
    mind->who = (int8_t)keep(mind, &e);
}

static void test_devices(void)
{
    enum { HERE = 0xc0000200 };
    fresh();
    uint8_t mac[6] = {2, 0, 0, 0, 0, 0};
    for (int i = 0; i < DEVICES; i++) {
        mac[5] = (uint8_t)(i + 10);
        answer_from(HERE + 10u + (uint32_t)i, mac);
        CHECK_EQ(mind->who, i);
    }
    strcpy(mind->is.device[0].name, "A");
    strcpy(mind->is.device[2].name, "C");
    /* Full: the oldest without a name goes. */
    mac[5] = 50;
    answer_from(HERE + 50, mac);
    CHECK_EQ(mind->who, DEVICES - 1);
    CHECK_EQ(mind->is.count, DEVICES);
    CHECK(!strcmp(mind->is.device[0].name, "A"));
    CHECK_EQ(mind->is.device[1].ip, HERE + 12);
    CHECK(!strcmp(mind->is.device[1].name, "C"));
    CHECK_EQ(mind->is.device[2].ip, HERE + 13);
    /* It is in the store already, without closing the app. */
    saved_t kept;
    CHECK_EQ(os_load("devices", &kept, sizeof kept), sizeof kept);
    CHECK(!memcmp(&kept, &mind->is, sizeof kept));

    /* A known one with a new address keeps its name and its place. */
    mac[5] = 12;
    answer_from(HERE + 77, mac);
    CHECK_EQ(mind->who, 1);
    CHECK_EQ(mind->is.device[1].ip, HERE + 77);
    CHECK(!strcmp(mind->is.device[1].name, "C"));
    /* Another device at an address that somebody else had is another device. */
    mac[5] = 99;
    answer_from(HERE + 10, mac);
    CHECK_EQ(mind->who, DEVICES - 1);
    CHECK_EQ(mind->is.device[0].mac[5], 10);

    /* All have names: the new one is not kept, and it says so. */
    for (int i = 0; i < DEVICES; i++)
        strcpy(mind->is.device[i].name, "N");
    kept = mind->is;
    to(PING);
    stage_type("200\n");
    reply(echo_of(200, 4));
    CHECK_EQ(mind->who, -1);
    CHECK(!memcmp(&kept, &mind->is, sizeof kept));
    CHECK(look("ping-full"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(mind->view, TOOL);
    /* Eight rows and the router. */
    to(PORT);
    press(OS_KEY_DOWN, 20);
    CHECK_EQ(mind->at, DEVICES);
    CHECK(as_new());

    /* A name that cannot be saved. */
    to(PING);
    press(OS_KEY_DOWN, 1);
    stage_press(OS_KEY_ENTER, 0);
    reply(echo_of(10, 4));
    stage_press(OS_KEY_ENTER, 0);
    stage_values_full(true);
    stage_type("B\n");
    stage_values_full(false);
    CHECK(look("not-saved"));
    stage_press(OS_KEY_LEFT, 0);
    CHECK(strcmp(mind->on.line, "No room to save"));

    /* A device first known without a MAC gets it. */
    fresh();
    answer_from(HERE + 9, NULL);
    CHECK(!mind->is.device[0].has_mac);
    mac[5] = 9;
    answer_from(HERE + 9, mac);
    CHECK_EQ(mind->is.count, 1);
    CHECK(mind->is.device[0].has_mac && mind->is.device[0].mac[5] == 9);
    answer_from(HERE + 9, NULL); /* And does not lose it. */
    CHECK_EQ(mind->is.count, 1);
    CHECK(mind->is.device[0].has_mac);
    /* An address of a group is no device's. */
    to(PING);
    stage_type("30\n");
    reply("192.0.2.30\t3\tff:ff:ff:ff:ff:ff\n");
    CHECK_EQ(mind->is.count, 2);
    CHECK(!mind->is.device[1].has_mac);
}

/* Records that no version has saved. */
static void test_records(void)
{
    fresh();
    put("NAS", 12);
    strcpy(mind->is.device[0].name, "Żółta łódź  16ab"); /* 16 letters. */
    put("", 13);
    save(mind);
    saved_t right = mind->is, wrong;
    stage_close();
    start();
    CHECK(!memcmp(&mind->is, &right, sizeof right));
    for (int i = 0; i < 14; i++) {
        wrong = right;
        size_t size = sizeof wrong;
        device_t *d = wrong.device;
        switch (i) {
        case 0: wrong.version = VERSION + 1; break;
        case 1: wrong.count = DEVICES + 1; break;
        case 2: wrong.count = 255; break;
        case 3: wrong.count = 3; break; /* An empty one. */
        case 4: d->ip = 0; break;
        case 5: d->has_mac = 2; break;
        case 6: d->mac[0] = 1; break;
        case 7: memset(d->name, 'x', sizeof d->name); break; /* No end. */
        case 8: strcpy(d->name, "seventeen letters"); break;
        case 9: strcpy(d->name, "a\tb"); break;
        case 10: strcpy(d->name, "a\xff"); break;
        case 11: size--; break;
        case 12: /* One more than a full list. */
            for (int k = 1; k < DEVICES; k++)
                d[k] = d[0];
            wrong.count = DEVICES + 1;
            break;
        default: size = 1; break;
        }
        stage_close();
        os_save("devices", &wrong, size);
        start();
        if (mind->is.count)
            printf("record %d was taken\n", i);
        CHECK_EQ(mind->is.count, 0);
        CHECK_EQ(mind->is.version, VERSION);
    }
    /* Any single byte: it opens, shows its lists and can keep somebody. */
    for (size_t at = 0; at < sizeof right; at += 1 + dice(3)) {
        wrong = right;
        ((uint8_t *)&wrong)[at] ^= (uint8_t)(1 + dice(255));
        stage_close();
        os_save("devices", &wrong, sizeof wrong);
        start();
        to(PORT);
        press(OS_KEY_DOWN, 3);
        CHECK(as_new());
        CHECK(mind->is.count <= DEVICES);
        answer_from(0xc00002f0, NULL);
        CHECK(mind->who >= 0);
    }
    stage_close();
}

/* --- Step by step --- */

/* What was drawn bit by bit equals a new picture, and only marked columns changed. */
static void test_steps(void)
{
    fresh();
    unmarked = false;
    int bad = 0;
    /* The drawer. */
    for (int i = 0; i < 400; i++) {
        static const unsigned keys[] = {OS_KEY_LEFT, OS_KEY_RIGHT, OS_KEY_UP, OS_KEY_DOWN};
        if (dice(6) == 0) { /* Left and entered again, with another answer or none. */
            stage_press(OS_KEY_ENTER, 0);
            press(OS_KEY_ESC, 1);
            char text[256];
            snprintf(text, sizeof text, "name\t%s\nrssi\t-%u" NET WAY,
                     (const char *[]){"Home", "", "A rather long name of a network"}[dice(3)],
                     30 + dice(70));
            if (dice(4))
                reply(text);
            else
                refuse(dice(2) ? OS_OFFLINE : OS_FAILED_REQUEST);
        }
        stage_press(keys[dice(4)], 0);
        bad += !as_new();
    }
    CHECK_EQ(bad, 0);

    /* Ping, with answers of every size at any moment. */
    to(PING);
    stage_type("20\n");
    for (int i = 0; i < 2000; i++) {
        if (open_now && dice(3)) {
            unsigned kind = dice(12);
            int ms = kind == 0 ? MS_NONE : kind == 1 ? (int)dice(2000) : (int)dice(kind * 8);
            stage_reply_text(echo_of(20, ms));
        }
        stage_wait((int)dice(4) * 37);
        if (dice(150) == 0 && open_now)
            refuse(dice(2) ? OS_OFFLINE : OS_FAILED_REQUEST);
        if (dice(120) == 0 && !mind->trouble) { /* A name, which changes the heading. */
            stage_press(OS_KEY_ENTER, 0);
            stage_type("ab");
            bad += !as_new();
            stage_press(dice(2) ? OS_KEY_ENTER : OS_KEY_ESC, 0);
        }
        if (dice(90) == 0)
            stage_wait(5000);
        bad += !as_new();
    }
    CHECK_EQ(bad, 0);
    CHECK(mind->answers > 200);

    /* The networks, the addresses and the list to wake. */
    to(WIFI);
    reply(AROUND);
    for (int i = 0; i < 1200; i++) {
        stage_press(dice(3) ? OS_KEY_RIGHT : OS_KEY_LEFT, 0);
        if (dice(30) == 0) {
            stage_press(' ', 0);
            bad += !as_new();
            reply(dice(2) ? AROUND : "3\t-50\topen\t\n14\t-60\twep\tx\n3\t-70\topen\ty\n");
        }
        bad += !as_new();
        if (i % 20 == 19) { /* Other networks. */
            char text[SCAN_MOST + 1] = "";
            for (unsigned n = dice(NETS + 1); n; n--)
                snprintf(text + strlen(text), sizeof text - strlen(text), "%u\t-%u\twpa2\tn%u\n",
                         1 + dice(dice(9) ? 13 : 14), 20 + dice(80), n);
            stage_press(' ', 0);
            reply(text);
        }
    }
    CHECK_EQ(bad, 0);
    for (int i = 0; i < 5; i++)
        put(i % 2 ? "" : "Device", 30 + i);
    to(PING);
    for (int i = 0; i < 400; i++) {
        static const unsigned keys[] = {OS_KEY_UP, OS_KEY_DOWN, OS_KEY_DOWN, OS_KEY_BACKSPACE,
                                        OS_KEY_LEFT, OS_KEY_RIGHT, '1', 'a'};
        stage_press(keys[dice(8)], 0);
        bad += !as_new();
    }
    CHECK_EQ(bad, 0);
    to(WAKE);
    for (int i = 0; i < 300; i++) {
        stage_press(dice(2) ? OS_KEY_DOWN : dice(3) ? OS_KEY_UP : OS_KEY_ENTER, 0);
        bad += !as_new();
        if (open_now && dice(2))
            reply(dice(3) ? "sent" : "no");
        bad += !as_new();
    }
    CHECK_EQ(bad, 0);
    to(ME);
    for (int i = 0; i < 100; i++) {
        char text[256];
        snprintf(text, sizeof text,
                 "name\t%s\nrssi\t-%u\nchannel\t%u\nsecurity\twpa2\naddress\t192.0.2.%u\n"
                 "mask\t255.255.255.0\ngateway\t192.0.2.%u\ndns\t192.0.2.%u\n",
                 dice(5) ? "Home" : "Other", 40 + dice(3), 1 + dice(2), 100 + dice(2), 1 + dice(2),
                 1 + dice(2));
        reply(text);
        bad += !as_new();
        stage_wait(2000);
    }
    CHECK_EQ(bad, 0);
    CHECK(!unmarked);
}

/* What a picture costs. The panel has 32,400 pixels. */
static void test_painted(void)
{
    fresh();
    most_painted = 0;
    press(OS_KEY_RIGHT, 4);
    press(OS_KEY_UP, 1);
    printf("drawer: at most %d pixels a key\n", most_painted);
    CHECK(most_painted > 1000 && most_painted <= 4000);
    to(WIFI);
    reply(AROUND);
    stage_press(OS_KEY_RIGHT, 0);
    most_painted = 0;
    press(OS_KEY_RIGHT, 8);
    printf("networks: at most %d pixels a key\n", most_painted);
    CHECK(most_painted > 1000 && most_painted <= VISIBLE);
    static const struct {
        const char *what;
        int least, spread, limit, usual;
    } nets[] = {{"near", 3, 12, 16000, 3000}, {"far", 40, 40, 26000, 14000}};
    for (int n = 0; n < 2; n++) {
        to(PING);
        stage_type("20\n");
        for (int i = 0; i < 40; i++) {
            reply(echo_of(20, nets[n].least + (int)dice((unsigned)nets[n].spread)));
            stage_wait(480);
        }
        int answer = 0, move = 0, moves = 0;
        int64_t sum = 0;
        for (int i = 0; i < 40; i++) {
            most_painted = 0;
            int ms = nets[n].least + (int)dice((unsigned)nets[n].spread);
            reply(echo_of(20, i % 20 == 5 ? MS_NONE : ms));
            answer = most_painted > answer ? most_painted : answer;
            for (int k = 0; k < 45; k++) {
                unsigned drawn = stage_drawn();
                stage_wait(10);
                if (stage_drawn() == drawn || !painted)
                    continue;
                move = painted > move ? painted : move;
                sum += painted;
                moves++;
            }
        }
        printf("ping, %s: at most %d pixels an answer, %d a step, %d a step on average\n",
               nets[n].what, answer, move, (int)(sum / moves));
        CHECK(moves > 200);
        CHECK(answer > 1000 && answer <= nets[n].limit && move <= nets[n].limit);
        CHECK(sum / moves <= nets[n].usual);
    }
    /* A quiet wait paints nothing. */
    stage_wait(2000);
    stage_wait(200);
    CHECK_EQ(painted, 0);
    stage_close();
}

/* The app as it is built, without the spies: the same picture. */
static void test_whole_app(void)
{
    stage_forget();
    stage_open(&app_toolkit);
    stage_reply_text(HOME_NET);
    stage_wait(100);
    CHECK(stage_picture("drawer"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
}

int main(void)
{
    stage_services(true); /* A request waits until the test has an answer. */
    printf("memory: %u bytes\n", (unsigned)app_toolkit.memory);
    CHECK(app_toolkit.memory < 8 * 1024);
    test_values();
    test_widths();
    test_best();
    test_pictures();
    test_polish();
    test_language("de", "name\tZuhause\nrssi\t-44" NET WAY);
    test_language("es", "name\tCasa\nrssi\t-44" NET WAY);
    test_language("fr", "name\tMaison\nrssi\t-44" NET WAY);
    test_language("ru", "name\tДом\nrssi\t-44" NET WAY);
    test_ping();
    test_refused();
    test_forget();
    test_ports();
    test_offline();
    test_search();
    test_broken();
    test_mutations();
    test_devices();
    test_records();
    test_steps();
    test_painted();
    test_whole_app();
    TEST_END();
}
