/* A drawer of network tools: the Wi-Fi channels, ping, ports, waking a computer and my network.
 *
 * The system asks the network (os_request), one request at a time. work() is the only place that
 * asks and takes answers, and answers.h decides whether an answer can be believed. show() draws
 * from the state alone: it compares the state with what is on the screen and paints the
 * rectangles that differ, each from its background up. */
#include "../common/ui.h"
#include "answers.h"
#include <math.h>

enum {
    DARK = 0x1c1f24,
    INK = 0x15130b,
    STATUS = 0xa9b0bb,
    SUN = 0xffc61a,
    VERSION = 1,
    DEVICES = 8,
    LETTERS = 16,                /* Of a device's name. */
    NAME_ROOM = 3 * LETTERS + 1, /* A key gives at most three bytes. */
    TYPED_ROOM = 64,             /* An address or a name to look up. */
    HISTORY = 200,
    HINTS = 3, /* The first answers of a device without a name say how to give it one. */
    PORTS = 8,
    PORTS_RANGE = 32, /* The most ports in a typed range, as the service allows. */
    RANGE_TOP = 52,
    RANGE_H = 15,
    RANGE_ROWS = 5,
    SWEEP_HOSTS = 48, /* The most hosts a sweep keeps; a busier network is too many. */
    SWEEP_TOP = 52,
    SWEEP_H = 16,
    SWEEP_ROWS = 5,
    MON_HISTORY = 54, /* Signal samples the monitor keeps, one a second, oldest dropped. */
    MON_GAP = -128,   /* A sample taken while the link was down. */
    BIG_W = 116, /* A word of 19 px, drawn at twice the size. */
    BIG_H = 30,
    BIG_BASE = 20,
    /* Microseconds. */
    POLL = 50 * 1000,
    PACE = 480 * 1000,   /* From one ping to the next. */
    SLIDE = PACE / 8,    /* A pixel. */
    AGAIN = 5000 * 1000, /* After a failure. */
    BUSY = 1000 * 1000,
    REFRESH = 2000 * 1000,
};
/* Of the bars: from the bottom, and the two kinds that are not a number. */
enum { BAR = 8, TALLEST = GFX_H - 27 };
typedef enum { NOTHING, OLD, NEWEST, LOST } bar_t;

typedef enum { WIFI, PING, PORT, WAKE, ME, TOOLS } tool_t;
typedef enum { DRAWER, PICK, TOOL, NAMING } view_t;
typedef enum {
    NO_JOB,
    GET_INFO,
    GET_SCAN,
    GET_PING,
    GET_PORT,
    GET_WAKE,
    GET_LOOKUP,
    GET_RANGE,
    GET_SWEEP,
    GET_LEVEL,
    GET_RESOLVE
} job_t;
typedef enum { FINE, OFFLINE, FAILED, NO_SUCH_NAME, TOO_FAR } trouble_t;
typedef enum { UNKNOWN, OFF, ON } link_t;
typedef enum { ASLEEP, SENDING, SENT, NOT_SENT } wake_t;
typedef enum { PORT_NONE, PORT_OPEN, PORT_CLOSED, PORT_SILENT } port_state_t;

typedef struct {
    uint32_t ip;
    char name[NAME_ROOM]; /* Empty without one. */
    uint8_t mac[6], has_mac;
} device_t;

typedef struct {
    uint8_t version, count, zero[2];
    device_t device[DEVICES]; /* The oldest first. */
} saved_t;

/* What is on the screen, as far as a key or an answer can change it. */
typedef struct {
    uint8_t face, trouble;
    int8_t chosen, top, count;
    bool typed, asking, yes, again;
    uint8_t row[3];
    uint8_t tall[GFX_W], kind[GFX_W]; /* Of the bars, by column. */
    char right[24], line[72];
    int16_t number_end; /* Of the last ping's number or word. */
    info_t info;
    char text[TYPED_ROOM];
} shown_t;

typedef struct {
    saved_t is;
    uint8_t tool, view, job, trouble, link;
    int64_t due; /* When the next request may go. */
    int64_t now; /* The time of the frame being drawn, for screens that count elapsed seconds. */
    bool full, fresh; /* Paint everything. The drawer has its answer. */
    info_t info;
    int8_t tile;

    net_t nets[NETS];
    int8_t count, net, best; /* No picture yet at -1, all networks at -1. */
    bool searching;

    /* The signal monitor: a second Wi-Fi screen. A rolling graph of our own RSSI, one sample a
     * second, with a gap drawn where the link was down and a count of the drops since it opened. */
    bool watching, mon_slow, mon_offline; /* On the monitor screen; old firmware; the link is down. */
    int8_t mon_rssi;                      /* The last level, for the heading. */
    uint8_t mon_count;
    uint32_t drops;
    int8_t samples[MON_HISTORY]; /* The oldest first; MON_GAP for a drop. */

    int8_t at; /* The row in the list of addresses, or of devices to wake. */
    bool moved, asking, yes;
    char typed[TYPED_ROOM], name[NAME_ROOM];

    /* Who is asked. The address is 0 until a name has been looked up. */
    uint32_t ip;
    char host[TYPED_ROOM];
    char found[NET_NAME + 1]; /* A name the reverse lookup gave, empty for none. */
    bool looked;              /* The address has been looked up (or there is nothing to look up). */
    uint32_t to_name;         /* The address a typed name resolved to, for the picker; 0 for none. */
    bool resolved;            /* The typed name has been resolved (or there was nothing to resolve). */
    int8_t who; /* The kept device, or -1. */
    int16_t past[HISTORY];
    uint32_t answers;
    int64_t sent, answered;
    uint16_t note; /* A text in place of the last line, 0 for none. */
    uint8_t port, open_ports;

    /* A range of ports, folded into the Ports tool: lo..hi when hi, one request for all of them,
     * a state each in states[]. The eight named tiles are shown when hi is 0. */
    uint16_t lo, hi;
    uint8_t states[PORTS_RANGE]; /* 0 none, else a port_state_t for lo + i. */
    bool ranged;                 /* The range's answer has come. */
    int8_t scroll;               /* The first range row shown, or the first swept host. */

    /* A sweep of our own network, folded into the address picker: one request walks it and the
     * hosts that answered come back together. */
    bool sweeping, swept, too_many; /* On its way; its answer has come; more hosts than we keep. */
    uint8_t found_count;
    uint32_t found_ip[SWEEP_HOSTS];
    uint8_t found_mac[SWEEP_HOSTS][6];

    uint8_t wake[DEVICES];
    int8_t waking;

    /* The host a device was last pinged by, kept only while the app is open and apart from the
     * owner's name, so the list shows "wikipedia.org" rather than the address it resolved to and
     * asking it again resolves the host afresh. Keyed by address; a 0 address is an empty slot. */
    struct {
        uint32_t ip;
        char host[TYPED_ROOM];
    } by_host[DEVICES];

    shown_t on;
    /* An answer, and later the letters of a big word. Never both. */
    _Alignas(4) char work[BIG_W / 2 * BIG_H];
} toolkit_t;
_Static_assert(SCAN_MOST <= BIG_W / 2 * BIG_H, "an answer needs more room");

static const unsigned colours[TOOLS] = {SUN, 0xff8b3d, 0xff93b4, 0xf1f2f4, 0xc6cbef};
static const uint16_t names[TOOLS] = {TEXT_WIFI, TEXT_PING, TEXT_PORTS, TEXT_WAKE, TEXT_ME};
static const uint16_t ports[PORTS] = {22, 53, 80, 139, 443, 445, 5000, 9100};

static const char *say(int id)
{
    return text_in(os_language(), (text_t)id);
}

/* --- Addresses and devices --- */

static void ip_text(char out[16], uint32_t ip)
{
    snprintf(out, 16, "%u.%u.%u.%u", (unsigned)(ip >> 24), (unsigned)(ip >> 16 & 255),
             (unsigned)(ip >> 8 & 255), (unsigned)(ip & 255));
}

/* The first three numbers of our own address, 0 while it is not known. */
static uint32_t near(const toolkit_t *a)
{
    return a->link == ON ? a->info.address & 0xffffff00 : 0;
}

static bool is_router(const toolkit_t *a, uint32_t ip)
{
    return a->link == ON && ip && ip == a->info.gateway;
}

static int range_count(const toolkit_t *a)
{
    return a->hi - a->lo + 1;
}

static int range_open(const toolkit_t *a)
{
    int n = 0;
    for (int i = 0; i < range_count(a); i++)
        n += a->states[i] == PORT_OPEN;
    return n;
}

static bool save(const toolkit_t *a)
{
    return os_save("devices", &a->is, sizeof a->is);
}

static bool right_name(const char *name)
{
    if (!memchr(name, 0, NAME_ROOM) || !valid_utf8(name, strlen(name)) ||
        name[strcspn(name, "\t\n\r\177")])
        return false;
    int letters = 0;
    for (; *name; name = next_char(name))
        letters++;
    return letters <= LETTERS;
}

static void load(toolkit_t *a)
{
    saved_t *is = &a->is;
    bool right = os_load("devices", is, sizeof *is) == sizeof *is && is->version == VERSION &&
                 is->count <= DEVICES;
    for (int i = 0; right && i < is->count; i++) {
        const device_t *d = &is->device[i];
        right = d->ip && d->has_mac <= 1 && (!d->has_mac || single_mac(d->mac)) &&
                right_name(d->name);
    }
    if (!right) {
        memset(is, 0, sizeof *is);
        is->version = VERSION;
    }
}

static void drop_device(toolkit_t *a, int i)
{
    saved_t *is = &a->is;
    is->count--;
    memmove(is->device + i, is->device + i + 1, (size_t)(is->count - i) * sizeof *is->device);
    memset(is->device + is->count, 0, sizeof *is->device);
}

/* The kept device that answered, after keeping it if there is room. A device is known by its MAC,
 * because another network may have the same addresses. */
static int keep(toolkit_t *a, const echo_t *e)
{
    saved_t *is = &a->is;
    for (int i = 0; i < is->count; i++) {
        device_t *d = &is->device[i];
        if (e->has_mac && d->has_mac ? memcmp(d->mac, e->mac, 6) : d->ip != e->ip)
            continue;
        if (d->ip != e->ip || (e->has_mac && !d->has_mac)) {
            d->ip = e->ip;
            memcpy(d->mac, e->mac, 6);
            d->has_mac = 1;
            save(a);
        }
        return i;
    }
    if (is_router(a, e->ip))
        return -1;
    if (is->count == DEVICES) {
        int oldest = 0;
        while (oldest < DEVICES && is->device[oldest].name[0])
            oldest++;
        if (oldest == DEVICES)
            return -1;
        drop_device(a, oldest);
    }
    device_t *d = &is->device[is->count++];
    d->ip = e->ip;
    d->has_mac = e->has_mac;
    if (e->has_mac)
        memcpy(d->mac, e->mac, 6);
    save(a);
    return is->count - 1;
}

/* The host an address was last asked by this session, or NULL for none. */
static const char *host_for(const toolkit_t *a, uint32_t ip)
{
    for (int i = 0; ip && i < DEVICES; i++)
        if (a->by_host[i].ip == ip)
            return a->by_host[i].host;
    return NULL;
}

/* Remember, for this session, that an address was asked by this host, replacing any older host for
 * it and taking the oldest slot when every one is used. */
static void remember_host(toolkit_t *a, uint32_t ip, const char *host)
{
    if (!ip || !host[0])
        return;
    int slot = -1;
    for (int i = 0; i < DEVICES; i++) {
        if (a->by_host[i].ip == ip) {
            slot = i;
            break;
        }
        if (slot < 0 && !a->by_host[i].ip)
            slot = i;
    }
    if (slot < 0) {
        memmove(a->by_host, a->by_host + 1, sizeof a->by_host - sizeof a->by_host[0]);
        slot = DEVICES - 1;
    }
    a->by_host[slot].ip = ip;
    copy_text(a->by_host[slot].host, sizeof a->by_host[slot].host, host);
}

/* The list to choose from: the router, when there is one, and the kept devices. */
static int routers(const toolkit_t *a)
{
    return a->link == ON && a->info.gateway;
}

static int rows(const toolkit_t *a)
{
    return routers(a) + a->is.count;
}

static uint32_t row_ip(const toolkit_t *a, int row)
{
    return row < routers(a) ? a->info.gateway : a->is.device[row - routers(a)].ip;
}

/* The device in a row of the tool that wakes, which leaves out those without a MAC. -1 past the
 * last one. */
static int sleeper(const toolkit_t *a, int row)
{
    for (int i = 0; i < a->is.count; i++)
        if (a->is.device[i].has_mac && !row--)
            return i;
    return -1;
}

static int sleepers(const toolkit_t *a)
{
    int n = 0;
    while (sleeper(a, n) >= 0)
        n++;
    return n;
}

/* The name of whoever is asked, as well as it is known. */
static const char *whose(const toolkit_t *a, char ip[16])
{
    if (a->who >= 0 && a->is.device[a->who].name[0])
        return a->is.device[a->who].name;
    if (is_router(a, a->ip))
        return T(ROUTER);
    if (a->host[0])
        return a->host;
    if (a->found[0])
        return a->found;
    ip_text(ip, a->ip);
    return ip;
}

/* --- Requests --- */

static void aim(toolkit_t *a); /* Point the lookup at the address under the cursor. */

/* What the screen needs next. */
static job_t wanted(const toolkit_t *a)
{
    if (a->view == DRAWER)
        return a->fresh ? NO_JOB : GET_INFO;
    if (a->view == PICK) {
        if (a->link != ON)
            return GET_INFO;
        if (a->sweeping) /* A sweep of the network was asked for; nothing else until it is done. */
            return a->swept ? NO_JOB : GET_SWEEP;
        /* A typed name is resolved to its address, shown beside what was typed. A range after a
         * colon is the Ports tool's own, not a name. */
        if (!a->resolved && a->host[0] && !strchr(a->typed, ':'))
            return GET_RESOLVE;
        /* With the network known, put a name to the address under the cursor when it has none. */
        return !a->looked && a->ip && a->who < 0 ? GET_LOOKUP : NO_JOB;
    }
    if (a->view == NAMING || a->trouble == NO_SUCH_NAME || a->trouble == TOO_FAR)
        return NO_JOB;
    switch ((tool_t)a->tool) {
    case WIFI:
        /* The monitor polls our own level once a second; old firmware without "signal" falls back
         * to the whole connection snapshot. A search interrupts the connection, so it has to be
         * known whether there is one. */
        if (a->watching)
            return a->mon_slow ? GET_INFO : GET_LEVEL;
        return !a->searching ? NO_JOB : a->link == UNKNOWN ? GET_INFO : GET_SCAN;
    case PING:
        return GET_PING;
    case PORT:
        if (!a->answers) /* First make sure the address answers at all. */
            return GET_PING;
        if (a->hi) /* A typed range: one request asks for all of it. */
            return a->ranged ? NO_JOB : GET_RANGE;
        return a->port < PORTS ? GET_PORT : NO_JOB;
    case WAKE:
        return a->waking >= 0 ? GET_WAKE : NO_JOB;
    default:
        return GET_INFO;
    }
}

static int find_best(const toolkit_t *a)
{
    float least = 0;
    int best = 0;
    for (int c = 1; c <= 11; c += 5) {
        float load = 0;
        for (int i = 0; i < a->count; i++) {
            int apart = abs(a->nets[i].channel - c);
            if (apart < 4)
                load += (1 - apart / 4.0f) * powf(10, (a->nets[i].rssi + 95) / 20.0f);
        }
        if (!best || load < least) {
            least = load;
            best = c;
        }
    }
    return best;
}

static void take_info(toolkit_t *a, const info_t *info)
{
    bool same = a->link == ON && !memcmp(info, &a->info, sizeof *info);
    if (a->view == PICK && a->link != ON && a->moved && info->gateway)
        a->at++; /* The router comes above the chosen device. */
    a->link = ON;
    a->info = *info;
    a->fresh = true;
    if (!same && a->view == PICK) {
        a->full = true;
        aim(a); /* The network is known now, so the highlighted address can be put to a name. */
    }
}

static bool take_scan(toolkit_t *a, size_t size)
{
    net_t was = {0};
    if (a->net >= 0)
        was = a->nets[a->net];
    int n = read_scan(a->work, size, a->nets);
    if (n < 0)
        return false;
    bool chosen = a->net >= 0;
    a->count = (int8_t)n;
    a->net = -1;
    for (int i = 0; chosen && a->net < 0 && i < n; i++)
        if (a->nets[i].channel == was.channel && !strcmp(a->nets[i].name, was.name))
            a->net = (int8_t)i;
    a->best = (int8_t)find_best(a);
    a->searching = false;
    a->full = true;
    return true;
}

static bool take_echo(toolkit_t *a, size_t size, int64_t now)
{
    echo_t e;
    if (!read_echo(a->work, size, &e) || (a->ip && e.ip != a->ip))
        return false;
    a->ip = e.ip;
    if (e.ms >= 0) {
        a->who = (int8_t)keep(a, &e);
        /* A ping by name: the list keeps the host as the row's label until the owner names it, apart
         * from the saved name, and asking the row again resolves the host rather than this address. */
        if (a->host[0])
            remember_host(a, e.ip, a->host);
    }
    memmove(a->past + 1, a->past, sizeof a->past - sizeof a->past[0]);
    a->past[0] = (int16_t)e.ms;
    a->answers++;
    a->answered = now;
    a->due = a->tool == PING ? a->sent + PACE : now;
    return true;
}

/* Push one signal sample into the monitor's rolling graph. MON_GAP is a drop, and the first drop
 * of a run, when the graph already has a sample, is counted. */
static void mon_sample(toolkit_t *a, int level)
{
    if (a->mon_count == MON_HISTORY) {
        memmove(a->samples, a->samples + 1, MON_HISTORY - 1);
        a->mon_count--;
    }
    if (level == MON_GAP && a->mon_count && !a->mon_offline)
        a->drops++;
    a->mon_offline = level == MON_GAP;
    a->samples[a->mon_count++] = (int8_t)level;
    if (level != MON_GAP)
        a->mon_rssi = (int8_t)level;
}

static bool take(toolkit_t *a, job_t job, size_t size, int64_t now)
{
    if (memchr(a->work, 0, size))
        return false;
    a->due = now;
    switch (job) {
    case GET_INFO: {
        info_t info;
        memset(&info, 0, sizeof info);
        if (!read_info(a->work, size, &info))
            return false;
        take_info(a, &info);
        if (a->view == TOOL && a->tool == ME)
            a->due = now + REFRESH;
        return true;
    }
    case GET_SCAN:
        return take_scan(a, size);
    case GET_PING:
        return take_echo(a, size, now);
    case GET_PORT:
        if (answer_is(a->work, size, "open"))
            a->open_ports |= (uint8_t)(1 << a->port);
        else if (!answer_is(a->work, size, "closed") && !answer_is(a->work, size, "silent"))
            return false;
        a->port++;
        return true;
    case GET_LOOKUP: {
        /* A name, or "-" for none. The ping goes on either way, so this never fails the job. */
        size_t n = size - (size && a->work[size - 1] == '\n');
        a->looked = true;
        a->found[0] = 0;
        if (!(n == 1 && a->work[0] == '-'))
            read_name((span_t){a->work, n}, a->found);
        return true; /* take() has set a->due to now, so the waiting ping goes next. */
    }
    case GET_RESOLVE: {
        /* One IPv4 with a trailing newline. It only shows what a typed name points at; Enter still
         * pings the name itself, so a failure here is not the screen's. */
        size_t n = size - (size && a->work[size - 1] == '\n');
        uint32_t ip;
        a->resolved = true;
        a->to_name = 0;
        if (n && n == size - 1 && read_ip((span_t){a->work, n}, &ip))
            a->to_name = ip;
        return true;
    }
    case GET_RANGE: {
        /* A single port is a bare word, as for the named tiles; a true range is a line each,
         * lo..hi in order: "port<tab>open|closed|silent". All or nothing. */
        if (a->lo == a->hi) {
            a->states[0] = answer_is(a->work, size, "open")      ? PORT_OPEN
                           : answer_is(a->work, size, "closed")  ? PORT_CLOSED
                           : answer_is(a->work, size, "silent")  ? PORT_SILENT
                                                                 : PORT_NONE;
            if (a->states[0] == PORT_NONE)
                return false;
            a->ranged = true;
            return true;
        }
        span_t rest = {a->work, size}, line, number;
        for (unsigned p = a->lo; p <= a->hi; p++) {
            int n;
            if (!cut(&rest, '\n', &line) || !cut(&line, '\t', &number) ||
                !read_number(number, 1, 65535, &n) || (unsigned)n != p)
                return false;
            if (is_word(line, "open"))
                a->states[p - a->lo] = PORT_OPEN;
            else if (is_word(line, "closed"))
                a->states[p - a->lo] = PORT_CLOSED;
            else if (is_word(line, "silent"))
                a->states[p - a->lo] = PORT_SILENT;
            else
                return false;
        }
        if (rest.size) /* Nothing beyond the range. */
            return false;
        a->ranged = true;
        return true;
    }
    case GET_LEVEL: {
        /* A bare RSSI in dBm, or the whole snapshot on old firmware. Sample it, then the monitor
         * waits a second. */
        if (a->mon_slow) {
            info_t info;
            memset(&info, 0, sizeof info);
            if (!read_info(a->work, size, &info))
                return false;
            take_info(a, &info);
            mon_sample(a, info.net.rssi);
        } else {
            int r;
            if (!read_number((span_t){a->work, size}, -127, 0, &r))
                return false;
            mon_sample(a, r);
        }
        a->due = now + 1000 * 1000;
        return true;
    }
    case GET_SWEEP: {
        /* One line a host that answered: "address<tab>aa:bb:cc:dd:ee:ff". In order, each in our
         * network, no repeats. An empty answer is a network with only us on it. */
        span_t rest = {a->work, size}, line, address;
        uint8_t count = 0;
        uint32_t last = 0;
        while (rest.size) {
            uint32_t ip;
            uint8_t mac[6];
            if (count == SWEEP_HOSTS || !cut(&rest, '\n', &line) || !cut(&line, '\t', &address) ||
                !read_ip(address, &ip) || near(a) != (ip & 0xffffff00) || ip <= last ||
                !read_mac(line, mac) || !single_mac(mac))
                return false;
            last = ip;
            a->found_ip[count] = ip;
            memcpy(a->found_mac[count], mac, 6);
            count++;
        }
        a->found_count = count;
        a->swept = true;
        a->too_many = false;
        a->scroll = 0;
        return true;
    }
    default:
        if (!answer_is(a->work, size, "sent"))
            return false;
        a->wake[a->waking] = SENT;
        a->waking = -1;
        return true;
    }
}

static void failed(toolkit_t *a, job_t job, int why, int64_t now)
{
    a->due = now + (why == OS_IN_USE ? BUSY : AGAIN);
    if (why == OS_IN_USE)
        return;
    if (job == GET_INFO && a->link == UNKNOWN && a->view == TOOL && a->tool == WIFI) {
        a->link = OFF; /* Nothing to interrupt. */
        a->due = now;
        return;
    }
    if (why == OS_OFFLINE && (job == GET_INFO || job == GET_SCAN))
        a->link = OFF;
    if (job == GET_LOOKUP) {
        a->looked = true; /* No name to show; the ping carries on as if it had not been asked. */
        a->due = now;
        return;
    }
    if (job == GET_RESOLVE) {
        a->resolved = true; /* No address to show; a name is still pinged by name. */
        a->to_name = 0;
        a->due = now;
        return;
    }
    if (job == GET_LEVEL) {
        /* Stay on the monitor. Denied once means old firmware without "signal": fall back to the
         * snapshot. Offline is a gap in the graph; anything else waits and tries again. */
        if (why == OS_DENIED && !a->mon_slow) {
            a->mon_slow = true;
            a->due = now;
        } else {
            if (why == OS_OFFLINE) {
                a->link = OFF;
                mon_sample(a, MON_GAP);
            }
            a->due = now + 1000 * 1000;
        }
        return;
    }
    if (job == GET_SWEEP) {
        /* Stay on the sweep's own screen. Too many to keep says so; offline leaves the sweep. */
        if (why == OS_OFFLINE) {
            a->sweeping = false;
            a->link = OFF;
        } else {
            a->swept = true;
            a->too_many = why == OS_TOO_LARGE;
            a->found_count = 0;
        }
        return;
    }
    if (a->view == DRAWER)
        return;
    if (job == GET_PING && why == OS_FAILED_REQUEST && !a->ip)
        a->trouble = NO_SUCH_NAME;
    else if ((job == GET_PORT || job == GET_RANGE) && why == OS_DENIED)
        a->trouble = TOO_FAR;
    else if (job == GET_WAKE && why != OS_OFFLINE) {
        a->wake[a->waking] = NOT_SENT;
        a->waking = -1;
    } else
        a->trouble = why == OS_OFFLINE ? OFFLINE : FAILED;
}

static int send(toolkit_t *a, job_t job, int64_t now)
{
    enum {
        RANGE_MOST = PORTS_RANGE * (sizeof "65535\tsilent\n" - 1),
        SWEEP_MOST = SWEEP_HOSTS * (sizeof "255.255.255.255\taa:bb:cc:dd:ee:ff\n" - 1),
    };
    enum { ADDRESS_MOST = sizeof "255.255.255.255\n" - 1 };
    static const char actions[][7] = {"",     "info",   "scan",  "ping",  "port",   "wake",
                                      "lookup", "ports", "sweep", "signal", "dns"};
    static const uint16_t limits[] = {0,         INFO_MOST,    SCAN_MOST,  PING_MOST,  WORD_MOST,
                                      WORD_MOST, NET_NAME + 1, RANGE_MOST, SWEEP_MOST, WORD_MOST,
                                      ADDRESS_MOST};
    char input[TYPED_ROOM] = "";
    if ((job == GET_PING && !a->ip) || job == GET_RESOLVE)
        copy_text(input, sizeof input, a->host);
    else if (job == GET_PING || job == GET_PORT || job == GET_LOOKUP || job == GET_RANGE)
        ip_text(input, a->ip);
    if (job == GET_PORT) {
        size_t n = strlen(input);
        snprintf(input + n, sizeof input - n, "\t%u", (unsigned)ports[a->port]);
    }
    if (job == GET_RANGE) {
        size_t n = strlen(input);
        snprintf(input + n, sizeof input - n, "\t%u\t%u", (unsigned)a->lo, (unsigned)a->hi);
    }
    if (job == GET_WAKE) {
        const uint8_t *m = a->is.device[a->waking].mac;
        snprintf(input, sizeof input, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4],
                 m[5]);
    }
    a->sent = now;
    return os_request(job == GET_PORT ? "ports" : actions[job], input, strlen(input), limits[job]);
}

static void work(toolkit_t *a, int64_t now)
{
    if (a->job) {
        int n = os_response(a->work, sizeof a->work);
        if (n == OS_PENDING)
            return;
        job_t job = (job_t)a->job;
        a->job = NO_JOB;
        if (n >= 0 && take(a, job, (size_t)n, now))
            a->trouble = FINE;
        else /* An answer that cannot be read says nothing about the name. */
            failed(a, job, n >= 0 ? OS_CHANGED : n, now);
    }
    job_t next = wanted(a);
    if (!next || now < a->due)
        return;
    int r = send(a, next, now);
    if (r == OS_PENDING)
        a->job = next;
    else
        failed(a, next, r, now);
}

/* --- Keys --- */

/* Whatever is on its way belongs to the screen that goes. */
static void go(toolkit_t *a, view_t view)
{
    if (a->job)
        os_cancel();
    a->job = NO_JOB;
    a->due = 0;
    a->trouble = FINE;
    a->note = 0;
    a->view = view;
    a->asking = false;
    a->sweeping = a->swept = a->too_many = false;
    a->full = true;
    os_typing(view == NAMING);
}

static void go_home(toolkit_t *a)
{
    a->fresh = false;
    go(a, DRAWER);
}

static void open_tool(toolkit_t *a, tool_t tool)
{
    a->tool = tool;
    a->at = 0;
    a->moved = false;
    a->typed[0] = 0;
    a->count = a->net = a->waking = -1;
    a->searching = tool == WIFI;
    a->watching = false;
    memset(a->wake, ASLEEP, sizeof a->wake);
    go(a, tool == PING || tool == PORT ? PICK : TOOL);
}

static bool drawer_key(toolkit_t *a, int code, bool held)
{
    if (code == OS_KEY_ESC)
        return false;
    if (code == OS_KEY_LEFT && a->tile)
        a->tile--;
    else if (code == OS_KEY_RIGHT && a->tile < TOOLS - 1)
        a->tile++;
    else if (code == OS_KEY_UP && a->tile >= 3)
        a->tile -= 3;
    else if (code == OS_KEY_DOWN && a->tile < 3)
        a->tile = a->tile + 3 < TOOLS ? a->tile + 3 : TOOLS - 1;
    else if (code == OS_KEY_ENTER && !held)
        open_tool(a, (tool_t)a->tile);
    return true;
}

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

/* Up to three digits are the end of an address in our network. */
static bool is_end(const char *t)
{
    size_t n = strspn(t, "0123456789");
    return n && n <= 3 && !t[n];
}

static bool is_name(const char *t)
{
    size_t label = 0;
    for (const char *p = t;; p++) {
        if (*p && *p != '.') {
            label++;
            continue;
        }
        if (!label || label > 63 || p[-1] == '-' || p[-(int)label] == '-')
            return false;
        if (!*p)
            return true;
        label = 0;
    }
}

/* A whole number of up to five digits, no leading zero, within [low, high]. -1 for anything else. */
static int whole(const char *t, size_t n, int low, int high)
{
    if (!n || n > 5 || (t[0] == '0' && n > 1))
        return -1;
    int v = 0;
    for (size_t i = 0; i < n; i++) {
        if (t[i] < '0' || t[i] > '9')
            return -1;
        v = v * 10 + (t[i] - '0');
    }
    return v >= low && v <= high ? v : -1;
}

/* A range of ports typed after the address, as "address:lo-hi" or "address:p". Sets a->lo and
 * a->hi and returns where the address ends, or -1 when there is no range. A bad range after the
 * colon is no range at all, so the address alone still pings its named ports. */
static int split_range(toolkit_t *a)
{
    const char *t = a->typed;
    size_t cut = strcspn(t, ":"); /* The address never holds a colon; it starts the range. */
    if (!t[cut] || !cut)
        return -1;
    const char *r = t + cut + 1;
    const char *dash = strchr(r, '-');
    int lo, hi;
    if (dash) {
        lo = whole(r, (size_t)(dash - r), 1, 65535);
        hi = whole(dash + 1, strlen(dash + 1), 1, 65535);
    } else
        lo = hi = whole(r, strlen(r), 1, 65535);
    if (lo < 0 || hi < 0 || hi < lo || hi - lo + 1 > PORTS_RANGE)
        return -1;
    a->lo = (uint16_t)lo;
    a->hi = (uint16_t)hi;
    return (int)cut;
}

/* Whom Enter asks. False when nobody can have such an address. */
static bool resolve(toolkit_t *a)
{
    const char *t = a->typed;
    a->host[0] = 0;
    a->ip = 0;
    if (is_end(t)) {
        uint32_t end = (uint32_t)strtoul(t, NULL, 10);
        if (!near(a) || !end || end > 254)
            return false;
        a->ip = near(a) | end;
    } else if (*t && !t[strspn(t, "0123456789.")]) {
        if (!read_ip((span_t){t, strlen(t)}, &a->ip) || !a->ip)
            return false;
    } else if (*t) {
        if (!is_name(t))
            return false;
        copy_text(a->host, sizeof a->host, t);
    } else if (a->at < rows(a)) {
        uint32_t ip = row_ip(a, a->at);
        /* A row pinged by a host this session is asked by the host again, so a moved address is
         * found afresh instead of the stale one; other rows are asked by their address. */
        const char *host = a->at < routers(a) ? NULL : host_for(a, ip);
        if (host)
            copy_text(a->host, sizeof a->host, host);
        else
            a->ip = ip;
    } else
        return false;
    /* A row is that device. An address is whoever was there last, until it answers. */
    a->who = -1;
    if (!*t && !a->host[0])
        a->who = (int8_t)(a->at - routers(a));
    for (int i = 0; *t && a->ip && !is_router(a, a->ip) && i < a->is.count; i++)
        if (a->is.device[i].ip == a->ip)
            a->who = (int8_t)i;
    return true;
}

/* Point the lookup at the address under the cursor. When it changes, forget the old name and let
 * the new one be asked for; an in-flight lookup for the old address is dropped. */
static void aim(toolkit_t *a)
{
    if (a->view != PICK)
        return; /* A key that left the picker (Esc, Enter) does not re-aim. */
    uint32_t was = a->ip;
    int8_t who = a->who;
    char host[TYPED_ROOM];
    copy_text(host, sizeof host, a->host);
    resolve(a);
    if (a->ip == was && a->who == who && !strcmp(a->host, host))
        return;
    a->looked = false;
    a->found[0] = 0;
    a->resolved = false;
    a->to_name = 0;
    if (a->job == GET_LOOKUP || a->job == GET_RESOLVE) {
        os_cancel();
        a->job = NO_JOB;
    }
    a->due = 0;
}

static void pick_key(toolkit_t *a, const os_key_t *k)
{
    int code = k->code;
    bool held = k->kind == OS_REPEAT;
    if (a->asking) {
        if (code == OS_KEY_LEFT || code == OS_KEY_RIGHT)
            a->yes = code == OS_KEY_RIGHT;
        else if (!held) {
            if (code == OS_KEY_ENTER && a->yes) {
                drop_device(a, a->at - routers(a));
                save(a);
                a->at -= a->at && a->at == rows(a);
                a->full = true;
            }
            a->asking = false;
        }
        return;
    }
    if (a->sweeping) {
        /* The sweep's own screen: Esc stops it or leaves the list, the arrows scroll it. */
        if (code == OS_KEY_ESC && !held) {
            if (a->job == GET_SWEEP)
                os_cancel();
            a->job = NO_JOB;
            a->sweeping = a->swept = a->too_many = false;
            a->full = true;
            os_typing(a->typed[0]); /* The picker takes its typing state back. */
        } else if (a->swept && (code == OS_KEY_UP || code == OS_KEY_DOWN)) {
            int most = a->found_count - SWEEP_ROWS;
            int to = a->scroll + arrow((unsigned)code);
            a->scroll = (int8_t)(to < 0 ? 0 : to > most ? (most < 0 ? 0 : most) : to);
        }
        return;
    }
    if (code == OS_KEY_TAB && !held) {
        a->sweeping = true; /* Walk the network for whoever answers. */
        a->swept = a->too_many = false;
        a->found_count = 0;
        a->scroll = 0;
        a->due = 0;
        a->full = true;
        os_typing(false); /* The sweep has no field to type in. */
        return;
    }
    if (code == OS_KEY_ESC) {
        if (!held)
            go_home(a);
    } else if (code == OS_KEY_UP || code == OS_KEY_DOWN) {
        a->typed[0] = 0;
        a->moved = true;
        int to = a->at + arrow((unsigned)code);
        if (to >= 0 && to < rows(a))
            a->at = (int8_t)to;
    } else if (code == OS_KEY_ENTER) {
        if (!held) {
            uint32_t was = a->ip;
            /* For Ports a colon starts a range; the address is resolved without it. A colon with no
             * good range behind it is not an address either, so Enter does nothing. */
            int cut = a->tool == PORT ? split_range(a) : -1;
            bool bad_colon = a->tool == PORT && cut < 0 && strchr(a->typed, ':');
            char kept = 0;
            if (cut >= 0) {
                kept = a->typed[cut];
                a->typed[cut] = 0;
            }
            bool ok = !bad_colon && resolve(a);
            if (cut >= 0)
                a->typed[cut] = kept;
            if (ok) {
                a->answers = 0;
                a->port = a->open_ports = 0;
                a->hi = cut >= 0 ? a->hi : 0; /* No colon: the eight named tiles, not a range. */
                a->ranged = false;
                a->scroll = 0;
                memset(a->states, PORT_NONE, sizeof a->states);
                if (a->ip != was) { /* A name found for this very address carries into the tool. */
                    a->looked = false;
                    a->found[0] = 0;
                }
                go(a, TOOL);
                return;
            }
        }
    } else if (code == OS_KEY_BACKSPACE && !a->typed[0]) {
        a->asking = !held && a->at >= routers(a) && a->at < rows(a);
        a->yes = false;
    } else {
        os_key_t key = *k;
        key.code = (uint16_t)lower(code);
        bool colon = code == ':' && a->tool == PORT; /* The port range comes after a colon. */
        if (code == OS_KEY_BACKSPACE || (key.code >= 'a' && key.code <= 'z') ||
            (code < 128 && is_digit((char)code)) || code == '.' || code == '-' || code == '_' ||
            colon)
            edit(a->typed, sizeof a->typed, &key, false);
    }
    /* The arrows share their keys with the dot, which comes after the first character only. */
    os_typing(a->typed[0]);
    aim(a);
}

static void name_key(toolkit_t *a, const os_key_t *k)
{
    device_t *d = &a->is.device[a->who];
    if (k->code == OS_KEY_ESC || k->code == OS_KEY_ENTER) {
        if (k->kind == OS_REPEAT)
            return;
        go(a, TOOL);
        a->due = a->sent + PACE;
        if (k->code == OS_KEY_ESC)
            return;
        char *name = a->name;
        size_t n = strlen(name);
        while (n && name[n - 1] == ' ')
            name[--n] = 0;
        memset(d->name, 0, sizeof d->name);
        copy_text(d->name, sizeof d->name, name + strspn(name, " "));
        if (!save(a))
            a->note = TEXT_NOT_SAVED;
        return;
    }
    int letters = 0;
    for (const char *p = a->name; *p; p = next_char(p))
        letters++;
    if (letters < LETTERS || k->code == OS_KEY_BACKSPACE)
        edit(a->name, sizeof a->name, k, false);
}

static void tool_key(toolkit_t *a, int code, bool held)
{
    if (code == OS_KEY_ESC && !held) {
        if (a->tool == WIFI && a->watching) {
            a->watching = false; /* Esc leaves the monitor for the channels first. */
            a->due = 0;
            a->full = true;
        } else if (a->tool == WIFI && a->net >= 0 && !a->trouble)
            a->net = -1;
        else
            go_home(a);
    } else if (a->trouble)
        return;
    else if (a->tool == WIFI && a->watching) {
        if (code == OS_KEY_BACKSPACE && !held) { /* Clear the graph and the drop count. */
            a->mon_count = 0;
            a->drops = 0;
            a->mon_offline = false;
            a->full = true;
        } else if ((code == OS_KEY_TAB || code == OS_KEY_UP) && !held) {
            a->watching = false;
            a->due = 0;
            a->full = true;
        }
    } else if (a->tool == WIFI && a->count >= 0) {
        if (code == OS_KEY_LEFT && a->net >= 0)
            a->net--;
        else if (code == OS_KEY_RIGHT && a->net < a->count - 1)
            a->net++;
        else if (code == ' ' && !held && !a->searching) {
            a->searching = true;
            a->due = 0;
        } else if ((code == OS_KEY_TAB || code == OS_KEY_DOWN) && !held) {
            /* Into the live signal monitor, from a fresh graph. */
            a->watching = true;
            a->mon_count = 0;
            a->drops = 0;
            a->mon_offline = a->mon_slow = false;
            a->net = -1;
            a->due = 0;
            a->full = true;
        }
    } else if (a->tool == PING && code == OS_KEY_ENTER && !held && a->who >= 0) {
        copy_text(a->name, sizeof a->name, a->is.device[a->who].name);
        go(a, NAMING);
    } else if (a->tool == PORT && a->hi) {
        int most = range_count(a) - RANGE_ROWS;
        int to = a->scroll + arrow((unsigned)code);
        a->scroll = (int8_t)(to < 0 ? 0 : to > most ? (most < 0 ? 0 : most) : to);
    } else if (a->tool == WAKE) {
        int row = a->at + arrow((unsigned)code);
        if (row >= 0 && row < sleepers(a))
            a->at = (int8_t)row;
        if (code == OS_KEY_ENTER && !held && a->waking < 0 && sleepers(a)) {
            a->waking = (int8_t)sleeper(a, a->at);
            a->wake[a->waking] = SENDING;
            a->due = 0;
        }
    }
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    toolkit_t *a = app;
    if (k->kind == OS_RELEASE)
        return true;
    a->note = 0;
    if (a->view == DRAWER)
        return drawer_key(a, k->code, k->kind == OS_REPEAT);
    if (a->view == PICK && !a->trouble)
        pick_key(a, k);
    else if (a->view == NAMING)
        name_key(a, k);
    else
        tool_key(a, k->code, k->kind == OS_REPEAT);
    return true;
}

/* --- Drawing --- */

static const uint8_t moon[] = {
    65,  229, 152, 203, 220, 192, 185, 215, 151, 238, 110, 230, 70,  223, 45,  190, 20,
    157, 25,  116, 29,  75,  61,  49,  92,  22,  133, 24,  111, 39,  103, 65,  95,  90,
    103, 115, 112, 140, 134, 155, 155, 170, 182, 170, 208, 169, 229, 152, 0,
};
static const uint8_t waves[] = {
    65,  128, 214, 129, 94,  180, 194, 108, 166, 128, 166, 148, 166, 162, 180, 65,
    57,  143, 194, 86,  114, 128, 114, 170, 114, 199, 143, 129, 179, 163, 194, 158,
    142, 128, 142, 98,  142, 77,  163, 65,  18,  105, 194, 64,  59,  128, 59,  192,
    59,  238, 105, 129, 217, 125, 194, 180, 88,  128, 88,  76,  88,  39,  125, 0,
};

static gfx_ink_t shade(unsigned colour, float alpha)
{
    return (gfx_ink_t){rgb(colour), (uint8_t)(alpha * 255 + 0.5f)};
}

static void words(gfx_surface_t *s, int x, int y, const char *t, os_font_t f, gfx_ink_t colour,
                  gfx_align_t align, int room)
{
    const gfx_style_t style = {os_font(f), align, 0, colour};
    gfx_text_ellipsis(s, x, y, t, strlen(t), room, &style);
}

static void number(gfx_surface_t *s, int x, int y, const char *t, float size, gfx_ink_t colour)
{
    const gfx_number_style_t style = {FX(size), GFX_LEFT, false, colour};
    gfx_number(s, FX(x), FX(y), t, &style);
}

static int number_width(const char *t, float size)
{
    return (gfx_number_width(t, FX(size), false) + 128) >> 8;
}

static void soft_box(gfx_surface_t *s, float x, float y, float w, float h, float r,
                     gfx_ink_t colour)
{
    const gfx_round_t b = {FX(x), FX(y), FX(w), FX(h), FX(r)};
    gfx_round(s, &b, colour);
}

/* Whether any of it is inside the clip. */
static bool seen(const gfx_surface_t *s, int x, int y, int w, int h)
{
    const gfx_rect_t *c = &s->clip;
    return x < c->x + c->w && x + w > c->x && y < c->y + c->h && y + h > c->y;
}

/* The title and what stands at the right, which is never cut. */
static void head(gfx_surface_t *s, const char *title, const char *right)
{
    if (!seen(s, 0, 0, GFX_W, 27))
        return;
    int room = *right ? 208 - width(right, Small) : 216;
    words(s, 12, 21, title, Medium, ink(INK), GFX_LEFT, *right && room > 140 ? 140 : room);
    words(s, 228, 20, right, Small, ink(INK), GFX_RIGHT, 216);
}

/* A word in the bold 19 px letters at twice the size, with straight edges between the pixels. */
static void big(toolkit_t *a, gfx_surface_t *s, int y, const char *t)
{
    if (!seen(s, 11, y - 2 * BIG_BASE, 229, 2 * BIG_H))
        return;
    uint8_t *letters = (uint8_t *)a->work;
    gfx_surface_t one;
    gfx_surface_init(&one, letters, BIG_W, BIG_H, GFX_WHITE4);
    gfx_clear(&one, 0);
    const gfx_style_t style = {os_font(Title), GFX_LEFT, 0, {15, 255}};
    gfx_text(&one, 1, BIG_BASE, t, strlen(t), &style);
    for (int j = 0; j < 2 * BIG_H - 1; j++) {
        uint8_t cover[2 * BIG_W - 3];
        const uint8_t *row = letters + j / 2 * (BIG_W / 2), *next = row + j % 2 * (BIG_W / 2);
        for (int i = 0; i < (int)sizeof cover; i++) {
            int x = i / 2, u = (i + 1) / 2;
            int sum = (row[x / 2] >> x % 2 * 4 & 15) + (row[u / 2] >> u % 2 * 4 & 15) +
                      (next[x / 2] >> x % 2 * 4 & 15) + (next[u / 2] >> u % 2 * 4 & 15);
            int v = (sum - 30) * 9 + 128; /* 2.1 times the contrast. */
            cover[i] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
        }
        gfx_blend_row(s, 11, y - 2 * BIG_BASE + j, sizeof cover, cover, ink(INK));
    }
}

static void hill(gfx_surface_t *s, int x, int base, int half, float tall, gfx_ink_t colour)
{
    enum { SIDE = 12 };
    if (!seen(s, x - half, base - (int)tall - 1, 2 * half, (int)tall + 2))
        return;
    gfx_point_t p[2 * SIDE + 1];
    for (int i = 0; i <= SIDE; i++) {
        float t = 1 - i / (float)SIDE, u = 1 - t * t; /* Closer where it is steep. */
        gfx_fx_t across = FX(u * half), y = FX(base - tall * (1 - u * u * u * u * u));
        p[SIDE - i] = (gfx_point_t){FX(x) - across, y};
        p[SIDE + i] = (gfx_point_t){FX(x) + across, y};
    }
    gfx_polygon(s, p, 2 * SIDE + 1, colour);
}

static void sun(gfx_surface_t *s, int x, int y, unsigned colour)
{
    circle(s, x, y, 5, colour);
    for (int i = 0; i < 8; i++) {
        float dx = cosf(i * 0.785398f), dy = sinf(i * 0.785398f);
        line(s, x + dx * 8, y + dy * 8, x + dx * 10, y + dy * 10, 2.2, colour);
    }
}

static const char *net_name(const net_t *n)
{
    return n->name[0] ? n->name : T(UNNAMED);
}

static const char *security(const net_t *n)
{
    static const char known[][5] = {"WEP", "WPA", "WPA2", "WPA3"};
    return n->security == OPEN    ? T(OPEN)
           : n->security == OTHER ? T(OTHER)
                                  : known[n->security - WEP];
}

static void dbm(char *out, size_t size, int rssi)
{
    snprintf(out, size, "%s%d dBm", rssi < 0 ? "−" : "", abs(rssi));
}

/* The drawer. */

static int tile_x(int i)
{
    return 12 + i % 3 * 74;
}

static int tile_y(int i)
{
    return 31 + i / 3 * 52;
}

static void draw_mini(gfx_surface_t *s, tool_t tool, int x, int y)
{
    static const uint8_t bars[] = {10, 14, 8, 12, 22, 11, 9};
    switch (tool) {
    case WIFI:
        hill(s, x + 8, y + 24, 11, 13, shade(INK, 0.3f));
        hill(s, x + 20, y + 24, 11, 22, ink(INK));
        hill(s, x + 31, y + 24, 11, 16, shade(INK, 0.45f));
        break;
    case PING:
        for (int i = 0; i < 7; i++)
            fill(s, x + i * 6, y + 24 - bars[i], 4, bars[i], INK);
        break;
    case PORT:
        for (int i = 0; i < 4; i++) {
            int left = x + i % 2 * 20, top = y + i / 2 * 13;
            soft_box(s, left, top, 17, 11, 3, shade(INK, i == 1 ? 0.22f : 1));
            if (i != 1)
                fill(s, left + 5, top + 4, 7, 3, colours[PORT]);
        }
        break;
    default: {
        const gfx_icon_t icon = {tool == WAKE ? moon : waves};
        gfx_icon(s, &icon, FX(tool == WAKE ? x + 12 : x + 14), FX(y + 12),
                 FX(tool == WAKE ? 25 : 28), ink(INK));
    }
    }
}

static void paint_drawer(const toolkit_t *a, gfx_surface_t *s)
{
    for (int i = 0; i < TOOLS; i++) {
        int x = tile_x(i), y = tile_y(i);
        if (!seen(s, x - 4, y - 4, 76, 54))
            continue;
        if (i == a->tile) {
            box(s, x - 4, y - 4, 76, 54, 13, WHITE);
            box(s, x - 2, y - 2, 72, 50, 11, DARK);
        }
        box(s, x, y, 68, 46, 9, colours[i]);
        draw_mini(s, (tool_t)i, x + 8, y + 5);
        words(s, x + 8, y + 41, i == ME ? T(ME_TILE) : say(names[i]), CaptionB, ink(INK), GFX_LEFT,
              58);
    }
    if (!seen(s, 0, 0, GFX_W, 25))
        return;
    words(s, 12, 19, "Toolkit", Medium, ink(WHITE), GFX_LEFT, 100);
    if (a->link == OFF)
        words(s, 228, 18, T(NO_WIFI), Caption, ink(STATUS), GFX_RIGHT, 130);
    if (a->link != ON)
        return;
    char level[20] = ", ";
    dbm(level + 2, sizeof level - 2, a->info.net.rssi);
    int left = 228 - width(level, Caption);
    words(s, 228, 18, level, Caption, ink(STATUS), GFX_RIGHT, 130);
    words(s, left, 18, net_name(&a->info.net), Caption, ink(STATUS), GFX_RIGHT, left - 90);
}

/* The networks. */

enum { SHORE = 113, HILL = 30, HIGHEST = 72 };

static int channel_x(int channel)
{
    return (int)(28.5f + (channel - 1) * 15.4f);
}

static void paint_wifi(const toolkit_t *a, gfx_surface_t *s)
{
    const net_t *chosen = a->net >= 0 ? &a->nets[a->net] : NULL;
    for (int i = 0; i <= a->count; i++) { /* The chosen one last. */
        const net_t *n = i < a->count ? &a->nets[i] : chosen;
        if (!n || (n == chosen && i < a->count))
            continue;
        /* A router beside the device would reach the words above. */
        float tall = (n->rssi + 95) * 1.42f;
        tall = tall < 3 ? 3 : tall > HIGHEST ? HIGHEST : tall;
        hill(s, channel_x(n->channel), SHORE, HILL, tall,
             shade(INK, n == chosen ? 1 : chosen ? 0.1f : 0.2f));
    }
    fill(s, 0, SHORE, GFX_W, 1, INK);
    int last = a->count && a->nets[a->count - 1].channel == LAST_CHANNEL ? LAST_CHANNEL : 13;
    for (int c = 1; c <= last; c++) {
        bool on = chosen ? chosen->channel == c : a->count && a->best == c;
        int x = channel_x(c);
        char text[4];
        if (!seen(s, x - 8, 116, 16, 19))
            continue;
        if (on)
            box(s, x - 7.5, 116, 15, 16, 5, INK);
        snprintf(text, sizeof text, "%d", c);
        words(s, x, 129, text, on ? CaptionB : Caption, ink(on ? colours[WIFI] : INK), GFX_CENTER,
              20);
    }
    char title[48], right[48] = "";
    if (chosen) {
        dbm(right, sizeof right, chosen->rssi);
        head(s, net_name(chosen), right);
        text_channel(os_language(), title, sizeof title, chosen->channel, security(chosen));
        words(s, 12, 37, title, Small, ink(INK), GFX_LEFT, 216);
        return;
    }
    if (a->searching)
        copy_text(right, sizeof right, T(AGAIN));
    else if (a->count)
        text_networks(os_language(), right, sizeof right, a->count);
    if (a->count)
        text_clearest(os_language(), title, sizeof title, a->best);
    head(s, a->count ? title : T(NO_NETWORKS), right);
}

/* The live signal monitor: our own RSSI over the last MON_HISTORY seconds. */

enum { MON_LEFT = 12, MON_STEP = 4, MON_TOP = 55, MON_FLOOR = 110, MON_RED = 0xb23b32 };

/* A sample's height above the floor, -100 dBm flat, -30 and up at the ceiling. */
static int mon_height(int dbm)
{
    int span = MON_FLOOR - MON_TOP;
    if (dbm <= -100)
        return 2;
    return dbm >= -30 ? span : 2 + (dbm + 100) * (span - 2) / 70;
}

static void paint_monitor(const toolkit_t *a, gfx_surface_t *s)
{
    char right[24];
    if (a->mon_offline || !a->mon_count)
        head(s, T(WIFI), T(WATCHING));
    else {
        dbm(right, sizeof right, a->mon_rssi);
        head(s, T(WATCHING), right);
    }
    for (int i = 0; i <= 3; i++) /* Four faint gridlines across the plot. */
        gfx_rect(s, MON_LEFT, MON_TOP + (MON_FLOOR - MON_TOP) * i / 3, GFX_W - 2 * MON_LEFT, 1,
                 shade(INK, 0.12f));
    /* The trace, broken at every gap so the line never spans a disconnect. */
    gfx_point_t run[MON_HISTORY + 2];
    int n = 0, first_x = 0;
    for (int i = 0; i < a->mon_count; i++) {
        int x = MON_LEFT + 2 + MON_STEP * (MON_HISTORY - a->mon_count + i);
        if (a->samples[i] == MON_GAP) {
            gfx_rect(s, x - 1, MON_TOP, MON_STEP, MON_FLOOR - MON_TOP, shade(MON_RED, 0.18f));
            fill(s, x - 1, MON_FLOOR - 2, MON_STEP, 2, MON_RED);
            n = 0;
            continue;
        }
        int y = MON_FLOOR - mon_height(a->samples[i]);
        if (!n)
            first_x = x;
        run[n++] = (gfx_point_t){FX(x), FX(y)};
        bool last = i + 1 == a->mon_count || a->samples[i + 1] == MON_GAP;
        if (!last)
            continue;
        if (n > 1) {
            run[n] = (gfx_point_t){FX(x), FX(MON_FLOOR)};
            run[n + 1] = (gfx_point_t){FX(first_x), FX(MON_FLOOR)};
            gfx_polygon(s, run, n + 2, shade(INK, 0.14f));
            gfx_polyline(s, run, n, FX(2), ink(INK));
        } else
            circle(s, x, y, 2.5, INK);
        n = 0;
    }
    char line[32];
    text_drops(os_language(), line, sizeof line, a->drops);
    /* The footer sits on the bright yellow Wi-Fi background, where a soft grey or the bar red both
     * wash out at this size, so the text takes a near-black ink and the drop count a deep red that
     * still reads as a warning. The pale STATUS grey belongs only on the dark drawer. */
    words(s, 12, 129, line, Caption, a->drops ? ink(0x5e1c16) : shade(INK, 0.75f), GFX_LEFT, 108);
    words(s, 228, 129, T(RESET), Caption, shade(INK, 0.75f), GFX_RIGHT, 112);
}

/* Choosing an address. */

enum { ROWS = 3, ROW_TOP = 68, ROW_H = 21, ADDRESS_TOP = 27 };

static int top_row(int at, int count)
{
    int top = at - 1;
    top = top > count - ROWS ? count - ROWS : top;
    return top < 0 ? 0 : top;
}

static void paint_question(const toolkit_t *a, gfx_surface_t *s)
{
    char question[96], ip[16];
    const device_t *d = &a->is.device[a->at - routers(a)];
    ip_text(ip, d->ip);
    text_forget_device(os_language(), question, sizeof question, d->name[0] ? d->name : ip);
    words(s, 12, 43, question, RowB, ink(INK), GFX_LEFT, 216);
    const char *const answers[] = {T(KEEP), T(FORGET)};
    for (int i = 0, x = 12; i < 2; i++) {
        int w = width(answers[i], CaptionB) + 12;
        if (i == a->yes)
            box(s, x, 49, w, 16, 5, INK);
        words(s, x + 6, 61, answers[i], CaptionB,
              i == a->yes ? ink(colours[a->tool]) : shade(INK, 0.55f), GFX_LEFT, 100);
        x += w + 4;
    }
}

/* What Enter would use. The part that nobody typed is lighter. */
static void paint_address(const toolkit_t *a, gfx_surface_t *s)
{
    char front[16] = "";
    char rest[TYPED_ROOM];
    copy_text(rest, sizeof rest, a->typed);
    if (is_end(a->typed) && near(a)) {
        ip_text(front, near(a));
        front[strlen(front) - 1] = 0;
    } else if (!a->typed[0] && a->at < rows(a))
        ip_text(rest, row_ip(a, a->at));
    int x = 11;
    if (!rest[0]) {
        words(s, 12, 55, T(TYPE), Small, ink(INK), GFX_LEFT, 216);
        return;
    }
    const char *shown = rest;
    bool digits = !rest[strspn(rest, "0123456789.")];
    if (digits && number_width(front, 30) + number_width(rest, 30) <= 214) {
        if (front[0]) {
            number(s, x, 58, front, 30, shade(INK, 0.42f));
            x += number_width(front, 30);
        }
        number(s, x, 58, rest, 30, ink(INK));
        x += number_width(rest, 30);
    } else {
        digits = false;
        while (width(shown, Medium) > 210) /* The end is where the next letter goes. */
            shown = next_char(shown);
        words(s, x, 58, shown, Medium, ink(INK), GFX_LEFT, 216);
        x += width(shown, Medium);
    }
    if (a->typed[0])
        box(s, x + 3, digits ? 35 : 43, 3, digits ? 25 : 19, 1, INK);
    /* A typed name shows the address it points at, as an address shows its name in the rows. */
    if (!digits && a->host[0] && a->resolved && a->to_name && !strchr(a->typed, ':')) {
        char ip[16], line[32];
        ip_text(ip, a->to_name);
        text_resolved(os_language(), line, sizeof line, ip);
        words(s, 228, 42, line, Small, shade(INK, 0.55f), GFX_RIGHT, 216);
    }
}

static void paint_pick(const toolkit_t *a, gfx_surface_t *s)
{
    head(s, say(names[a->tool]), "");
    if (a->link == ON && seen(s, 0, 0, GFX_W, 27))
        words(s, 228, 20, net_name(&a->info.net), Small, ink(INK), GFX_RIGHT, 150);
    if (seen(s, 0, ADDRESS_TOP, GFX_W, ROW_TOP - ADDRESS_TOP)) {
        if (a->asking)
            paint_question(a, s);
        else
            paint_address(a, s);
    }
    int count = rows(a), top = top_row(a->at, count);
    for (int i = 0; i < ROWS && top + i < count; i++) {
        int y = ROW_TOP + i * ROW_H, row = top + i;
        if (!seen(s, 0, y, GFX_W, ROW_H))
            continue;
        bool on = !a->typed[0] && row == a->at;
        gfx_ink_t colour = on ? ink(WHITE) : shade(INK, a->typed[0] ? 0.5f : 1);
        char ip[16], end[16] = "";
        uint32_t address = row_ip(a, row);
        ip_text(ip, address);
        copy_text(end, sizeof end, ip);
        if (near(a) == (address & 0xffffff00))
            copy_text(end, sizeof end, strrchr(ip, '.'));
        const char *name = row < routers(a) ? T(ROUTER) : a->is.device[row - routers(a)].name;
        const char *host = name[0] ? NULL : host_for(a, address);
        if (!name[0] && host) {
            name = host; /* The host it was pinged by wins, so the chosen row keeps the typed name
                            rather than flipping to whatever the reverse lookup returns; its number
                            stays at the end. */
        } else if (!name[0] && on && a->found[0]) {
            name = a->found; /* No typed host, but the lookup put a name to this address. */
        } else if (!name[0]) {
            name = ip;
            end[0] = 0;
        }
        if (on)
            box(s, 4, y, 232, ROW_H, 7, INK);
        words(s, 12, y + 15, name, on ? RowB : Row, colour, GFX_LEFT, 208 - width(end, Small));
        words(s, 228, y + 15, end, Small, colour, GFX_RIGHT, 120);
    }
}

/* Ping. */

enum { NUMBER_TOP = 29, NUMBER_END = 85, WORD_END = 100, LINE_TOP = 111 };

/* How far the bars have moved since the last answer, in pixels. */
static int slid(const toolkit_t *a, int64_t now)
{
    int64_t n = (now - a->answered) / SLIDE;
    return n > BAR ? BAR : (int)n;
}

/* The newest answer is at the right edge and makes room for the next one. */
static void find_bars(const toolkit_t *a, int64_t now, uint8_t tall[GFX_W], uint8_t kind[GFX_W])
{
    int off = slid(a, now);
    for (int x = 0; x < GFX_W; x++) {
        int from = GFX_W - 1 - off - x, i = from / BAR;
        tall[x] = kind[x] = NOTHING;
        if (from < 0 || from % BAR == 0 || i >= (int)a->answers || i >= HISTORY)
            continue;
        int ms = a->past[i], h = (ms * 21 + 5) / 10;
        kind[x] = ms < 0 ? LOST : i ? OLD : NEWEST;
        tall[x] = (uint8_t)(ms < 0 ? GFX_H : h < 2 ? 2 : h > TALLEST ? TALLEST : h);
    }
}

static void ping_words(const toolkit_t *a, char right[24], char line[72])
{
    int n = a->answers < HISTORY ? (int)a->answers : HISTORY, came = 0, sum = 0, worst = 0;
    for (int i = 0; i < n; i++)
        if (a->past[i] >= 0) {
            came++;
            sum += a->past[i];
            worst = a->past[i] > worst ? a->past[i] : worst;
        }
    right[0] = line[0] = 0;
    if (n)
        text_loss(os_language(), right, 24, ((n - came) * 200 + n) / (2 * n));
    const device_t *d = a->who >= 0 ? &a->is.device[a->who] : NULL;
    if (a->note)
        copy_text(line, 72, say(a->note));
    else if (!n)
        copy_text(line, 72, T(WAITING));
    else if (d && !d->name[0] && a->answers <= HINTS)
        copy_text(line, 72, T(TO_NAME));
    else if (came && !d && a->answers <= HINTS && !is_router(a, a->ip))
        copy_text(line, 72, T(FULL));
    else if (came)
        text_average(os_language(), line, 72, (2 * sum + came) / (2 * came), worst);
}

/* Where the number or the word ends. */
static int number_end(const toolkit_t *a)
{
    char text[8];
    if (!a->answers)
        return 0;
    if (a->past[0] < 0)
        return 12 + 2 * width(T(SILENCE), Title);
    snprintf(text, sizeof text, "%d", a->past[0]);
    return 16 + number_width(text, 72) + width("ms", Medium);
}

static void paint_ping(toolkit_t *a, gfx_surface_t *s)
{
    const shown_t *on = &a->on;
    int right = s->clip.x + s->clip.w;
    for (int x = s->clip.x, end; x < right; x = end) {
        end = x + 1;
        while (end < right && on->kind[end] == on->kind[x] && on->tall[end] == on->tall[x])
            end++;
        if (on->kind[x])
            gfx_rect(s, x, GFX_H - on->tall[x], end - x, on->tall[x],
                     on->kind[x] == LOST     ? shade(WHITE, 0.9f)
                     : on->kind[x] == NEWEST ? ink(INK)
                                             : shade(INK, 0.2f));
    }
    head(s, on->text, on->right);
    if (seen(s, 0, LINE_TOP, 228, GFX_H - LINE_TOP))
        words(s, 12, 125, on->line, SmallB, ink(INK), GFX_LEFT, 216);
    if (!a->answers)
        return;
    if (a->past[0] < 0) {
        big(a, s, 80, T(SILENCE));
        return;
    }
    if (!seen(s, 0, NUMBER_TOP, on->number_end, NUMBER_END - NUMBER_TOP))
        return;
    char text[8];
    snprintf(text, sizeof text, "%d", a->past[0]);
    number(s, 9, 83, text, 72, ink(INK));
    words(s, 14 + number_width(text, 72), 83, "ms", Medium, ink(INK), GFX_LEFT, 40);
}

/* Ports, waking and my network. */

static const char *port_name(int i)
{
    static const char *const fixed[PORTS] = {"SSH", "DNS", NULL, "NetBIOS", "HTTPS"};
    static const uint16_t own[PORTS] = {[2] = TEXT_WEB, [5] = TEXT_FILES, [6] = TEXT_PANEL,
                                        [7] = TEXT_PRINT};
    return fixed[i] ? fixed[i] : say(own[i]);
}

static void paint_ports(const toolkit_t *a, gfx_surface_t *s)
{
    char ip[16], right[16] = "";
    const char *title = whose(a, ip);
    if (title != ip && a->ip)
        ip_text(right, a->ip);
    head(s, title, right);
    for (int i = 0; i < PORTS; i++) {
        int x = 12 + i % 4 * 55, y = 34 + i / 4 * 49;
        if (!seen(s, x, y, 51, 44))
            continue;
        bool open = a->open_ports >> i & 1, known = i < a->port;
        soft_box(s, x, y, 51, 44, 8, shade(INK, open ? 1 : known ? 0.1f : 0.04f));
        char text[8];
        snprintf(text, sizeof text, "%u", (unsigned)ports[i]);
        words(s, x + 25, y + 20, text, RowB,
              open ? ink(colours[PORT]) : shade(INK, known ? 0.55f : 0.3f), GFX_CENTER, 48);
        words(s, x + 25, y + 35, port_name(i), Caption,
              open ? ink(WHITE) : shade(INK, known ? 0.55f : 0.3f), GFX_CENTER, 49);
    }
}

/* A typed range of ports, a line each. */

static void paint_range(const toolkit_t *a, gfx_surface_t *s)
{
    char ip[16], right[16] = "", line[40];
    const char *title = whose(a, ip);
    if (title != ip && a->ip)
        ip_text(right, a->ip);
    head(s, title, right);
    if (seen(s, 0, 27, GFX_W, RANGE_TOP - 27)) {
        if (a->ranged)
            text_range_done(os_language(), line, sizeof line, range_open(a), range_count(a));
        else
            text_range_checking(os_language(), line, sizeof line, range_count(a));
        words(s, 12, 44, line, Small, ink(INK), GFX_LEFT, 216);
    }
    for (int i = 0; i < RANGE_ROWS && a->scroll + i < range_count(a); i++) {
        int row = a->scroll + i, y = RANGE_TOP + i * RANGE_H;
        if (!seen(s, 0, y, GFX_W, RANGE_H))
            continue;
        uint8_t state = a->states[row];
        bool open = state == PORT_OPEN;
        char port[8];
        snprintf(port, sizeof port, "%u", (unsigned)(a->lo + row));
        const char *word = !a->ranged  ? "·"
                           : open       ? T(P_OPEN)
                           : state == PORT_CLOSED ? T(P_CLOSED)
                                                  : T(P_SILENT);
        gfx_ink_t ink_l = open ? ink(INK) : shade(INK, a->ranged ? 0.5f : 0.3f);
        gfx_ink_t ink_r = open ? ink(colours[PORT]) : shade(INK, a->ranged ? 0.5f : 0.3f);
        if (open)
            soft_box(s, 8, y, 224, RANGE_H - 2, 5, shade(INK, 0.12f));
        words(s, 14, y + 12, port, open ? RowB : Row, ink_l, GFX_LEFT, 120);
        words(s, 226, y + 12, word, open ? SmallB : Small, ink_r, GFX_RIGHT, 100);
    }
}

/* The sweep of our own network. */

/* The saved name of a swept host, or NULL. */
static const char *host_name(const toolkit_t *a, int row)
{
    uint32_t ip = a->found_ip[row];
    for (int i = 0; i < a->is.count; i++)
        if (a->is.device[i].ip == ip && a->is.device[i].name[0])
            return a->is.device[i].name;
    if (is_router(a, ip))
        return T(ROUTER);
    return NULL;
}

static int sweep_seconds(const toolkit_t *a);

static void paint_sweep(const toolkit_t *a, gfx_surface_t *s)
{
    head(s, T(SWEEP), "");
    if (!a->swept) {
        /* The wait fills the empty screen in the ping style: the seconds so far as the big
         * number with a small "s", and two quiet lines under it so the search never looks
         * stuck while the one answer is on its way. No rows yet. */
        if (!seen(s, 0, 27, GFX_W, GFX_H - 27))
            return;
        char secs[8];
        snprintf(secs, sizeof secs, "%d", sweep_seconds(a));
        number(s, 9, 78, secs, 48, ink(INK));
        words(s, 14 + number_width(secs, 48), 78, "s", Medium, ink(INK), GFX_LEFT, 40);
        /* Both lines keep above 4.5:1 on the palest of the tool backgrounds (yellow, orange, pink):
         * 0.75 of the ink is the floor there, so the quieter second line sits at it and the first a
         * step above. */
        words(s, 12, 104, T(SWEEP_WAIT), Small, shade(INK, 0.85f), GFX_LEFT, 216);
        words(s, 12, 120, T(SWEEP_ABOUT), Small, shade(INK, 0.75f), GFX_LEFT, 216);
        return;
    }
    char line[40];
    if (seen(s, 0, 27, GFX_W, SWEEP_TOP - 27)) {
        if (a->too_many)
            copy_text(line, sizeof line, T(SWEEP_MANY));
        else if (!a->found_count)
            copy_text(line, sizeof line, T(SWEEP_NONE));
        else
            text_sweep_found(os_language(), line, sizeof line, a->found_count);
        words(s, 12, 44, line, Small, ink(INK), GFX_LEFT, 216);
    }
    for (int i = 0; i < SWEEP_ROWS && a->scroll + i < a->found_count; i++) {
        int row = a->scroll + i, y = SWEEP_TOP + i * SWEEP_H;
        if (!seen(s, 0, y, GFX_W, SWEEP_H))
            continue;
        char ip[16];
        ip_text(ip, a->found_ip[row]);
        const char *name = host_name(a, row);
        words(s, 14, y + 13, name ? name : ip, name ? SmallB : Small, ink(INK), GFX_LEFT,
              name ? 208 - width(ip, Small) : 216);
        if (name)
            words(s, 226, y + 13, ip, Small, shade(INK, 0.6f), GFX_RIGHT, 120);
    }
}

enum { WAKE_TOP = 32, WAKE_H = 34 };

static void paint_wake(const toolkit_t *a, gfx_surface_t *s)
{
    head(s, T(WAKE), T(OVER_WIFI));
    int count = sleepers(a), top = top_row(a->at, count);
    for (int i = 0; i < ROWS && top + i < count; i++) {
        int y = WAKE_TOP + i * WAKE_H, who = sleeper(a, top + i), state = a->wake[who];
        if (!seen(s, 0, y, GFX_W, WAKE_H))
            continue;
        bool on = top + i == a->at;
        if (on)
            box(s, 4, y, 232, 32, 11, state == SENT ? SUN : INK);
        unsigned colour = on && state != SENT ? WHITE : INK;
        const gfx_icon_t icon = {moon};
        if (state == SENT)
            sun(s, 25, y + 16, colour);
        else
            gfx_icon(s, &icon, FX(25), FX(y + 16), FX(21), ink(colour));
        const char *right = state == SENT       ? T(SENT)
                            : state == SENDING  ? T(SENDING)
                            : state == NOT_SENT ? T(NOT_SENT)
                            : on                ? T(ENTER)
                                                : "";
        const device_t *d = &a->is.device[who];
        char ip[16];
        ip_text(ip, d->ip);
        words(s, 46, y + 22, d->name[0] ? d->name : ip, on ? Medium : Row, ink(colour), GFX_LEFT,
              172 - width(right, Small));
        words(s, 226, y + 21, right, Small, ink(colour), GFX_RIGHT, 100);
    }
}

static void paint_nobody(toolkit_t *a, gfx_surface_t *s)
{
    head(s, T(WAKE), "");
    big(a, s, 70, T(WHO));
    const gfx_style_t style = {os_font(Small), GFX_LEFT, 0, ink(INK)};
    const char *t = T(WHO_HINT);
    for (int y = 107; *t && y < GFX_H; y += 18) {
        size_t n = line_bytes(t, Small, 216);
        gfx_text(s, 12, y, t, n, &style);
        t = line_next(t, n);
    }
}

enum { ME_TOP = 76, ME_H = 18 };

static void paint_me(const toolkit_t *a, gfx_surface_t *s)
{
    if (a->link != ON) {
        head(s, T(ME), "");
        return;
    }
    const info_t *me = &a->info;
    char text[40];
    text_link(os_language(), text, sizeof text, security(&me->net), me->net.channel);
    head(s, net_name(&me->net), text);
    if (seen(s, 0, 27, GFX_W, ME_TOP - 27)) {
        ip_text(text, me->address);
        int w = number_width(text, 36);
        number(s, 10, 66, text, w > 218 ? 36.0f * 218 / w : 36, ink(INK));
    }
    const char *const labels[] = {T(ROUTER_ROW), T(DNS), T(SIGNAL)};
    const uint32_t ips[] = {me->gateway, me->dns};
    for (int i = 0; i < 3; i++) {
        int y = ME_TOP + i * ME_H;
        if (!seen(s, 0, y, GFX_W, ME_H))
            continue;
        if (i == 2)
            dbm(text, sizeof text, me->net.rssi);
        else
            ip_text(text, ips[i]);
        words(s, 12, y + 14, labels[i], Small, ink(INK), GFX_LEFT, 100);
        words(s, 228, y + 14, i < 2 && !ips[i] ? T(NONE) : text, SmallB, ink(INK), GFX_RIGHT, 130);
    }
}

static void paint_naming(toolkit_t *a, gfx_surface_t *s)
{
    char ip[16];
    ip_text(ip, a->is.device[a->who].ip);
    bool whole = width(T(WHAT_NAME), Medium) + width(ip, Small) <= 208;
    head(s, T(WHAT_NAME), whole ? ip : strrchr(ip, '.'));
    const char *t = a->name;
    while (width(t, Title) > 104) /* The end is where the next letter goes. */
        t = next_char(t);
    big(a, s, 80, t);
    box(s, 14 + 2 * width(t, Title), 52, 4, 32, 2, INK);
    words(s, 12, 125, T(NAME_KEYS), Small, ink(INK), GFX_LEFT, 216);
}

/* One big word with a line below. */
static void paint_word(toolkit_t *a, gfx_surface_t *s, const char *title, const char *word,
                       const char *line)
{
    head(s, title, "");
    big(a, s, 80, word);
    words(s, 12, 125, line, SmallB, ink(INK), GFX_LEFT, 216);
}

static void paint_trouble(toolkit_t *a, gfx_surface_t *s)
{
    const char *tool = say(names[a->tool]);
    if (a->trouble == OFFLINE)
        paint_word(a, s, tool, T(NO_WIFI), a->tool == WIFI ? T(TURN_ON) : T(CONNECT));
    else if (a->trouble == NO_SUCH_NAME)
        paint_word(a, s, a->host, T(UNKNOWN), T(NO_SUCH_NAME));
    else if (a->trouble == TOO_FAR)
        paint_word(a, s, tool, T(TOO_FAR), T(ONLY_NEAR));
    else
        paint_word(a, s, tool, T(FAILED), T(RETRY));
}

/* --- What to paint --- */

typedef enum {
    NO_FACE,
    THE_DRAWER,
    TROUBLE,
    LOOKING,
    NETWORKS,
    WATCHING,
    ADDRESSES,
    PINGING,
    PORT_TILES,
    PORT_RANGE,
    SWEEPING,
    SLEEPERS,
    NOBODY,
    MY_NETWORK,
    A_NAME,
} face_t;

static face_t face(const toolkit_t *a)
{
    if (a->view == DRAWER)
        return THE_DRAWER;
    if (a->trouble)
        return TROUBLE;
    if (a->view != TOOL)
        return a->view != PICK ? A_NAME : a->sweeping ? SWEEPING : ADDRESSES;
    switch ((tool_t)a->tool) {
    case WIFI:
        return a->watching ? WATCHING : a->count < 0 ? LOOKING : NETWORKS;
    case PING:
        return PINGING;
    case PORT:
        return a->hi ? PORT_RANGE : PORT_TILES;
    case WAKE:
        return sleepers(a) ? SLEEPERS : NOBODY;
    default:
        return MY_NETWORK;
    }
}

/* A rectangle of the screen, from the background up. */
static void refresh(toolkit_t *a, gfx_surface_t *s, int x, int y, int w, int h)
{
    gfx_surface_clip(s, &(gfx_rect_t){(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h});
    if (s->clip.w <= 0 || s->clip.h <= 0)
        return;
    face_t f = face(a);
    clear(s, f == THE_DRAWER ? DARK : colours[a->tool]);
    switch (f) {
    case THE_DRAWER:
        paint_drawer(a, s);
        break;
    case TROUBLE:
        paint_trouble(a, s);
        break;
    case LOOKING:
        paint_word(a, s, T(WIFI), T(SEARCHING), a->link == ON ? T(BACK_SOON) : "");
        break;
    case NETWORKS:
        paint_wifi(a, s);
        break;
    case WATCHING:
        paint_monitor(a, s);
        break;
    case ADDRESSES:
        paint_pick(a, s);
        break;
    case PINGING:
        paint_ping(a, s);
        break;
    case PORT_TILES:
        paint_ports(a, s);
        break;
    case PORT_RANGE:
        paint_range(a, s);
        break;
    case SWEEPING:
        paint_sweep(a, s);
        break;
    case SLEEPERS:
        paint_wake(a, s);
        break;
    case NOBODY:
        paint_nobody(a, s);
        break;
    case MY_NETWORK:
        paint_me(a, s);
        break;
    default:
        paint_naming(a, s);
    }
}

/* The white ring around a tile. The rest of the tile stays. */
static void refresh_ring(toolkit_t *a, gfx_surface_t *s, int i)
{
    int x = tile_x(i) - 4, y = tile_y(i) - 4;
    refresh(a, s, x, y, 76, 8);
    refresh(a, s, x, y + 46, 76, 8);
    refresh(a, s, x, y + 8, 8, 38);
    refresh(a, s, x + 68, y + 8, 8, 38);
}

static void show_drawer(toolkit_t *a, gfx_surface_t *s)
{
    shown_t *on = &a->on;
    if (on->chosen != a->tile) {
        refresh_ring(a, s, on->chosen);
        refresh_ring(a, s, a->tile);
    }
    if (on->count != a->link || memcmp(&on->info.net, &a->info.net, sizeof a->info.net))
        refresh(a, s, 90, 0, GFX_W - 90, 25);
}

/* Another network changes nearly all hills, and one cut at its side is rounded differently. */
static void show_networks(toolkit_t *a, gfx_surface_t *s)
{
    if (a->net != a->on.chosen)
        refresh(a, s, 0, 0, GFX_W, GFX_ROWS);
    else if (a->net < 0 && a->searching != a->on.again)
        refresh(a, s, 0, 0, GFX_W, 27);
}

static void show_addresses(toolkit_t *a, gfx_surface_t *s)
{
    const shown_t *on = &a->on;
    int top = top_row(a->at, rows(a));
    bool typed = a->typed[0];
    if (on->chosen != a->at || strcmp(on->text, a->typed) || on->asking != a->asking ||
        on->yes != a->yes || on->info.address != a->to_name)
        refresh(a, s, 0, ADDRESS_TOP, GFX_W, ROW_TOP - ADDRESS_TOP);
    if (on->top != top || on->typed != typed)
        refresh(a, s, 0, ROW_TOP, GFX_W, GFX_H - ROW_TOP);
    else if (on->chosen != a->at) {
        refresh(a, s, 0, ROW_TOP + (on->chosen - top) * ROW_H, GFX_W, ROW_H);
        refresh(a, s, 0, ROW_TOP + (a->at - top) * ROW_H, GFX_W, ROW_H);
    } else if (strcmp(on->line, a->found) && !typed && a->at >= top && a->at < top + ROWS)
        refresh(a, s, 0, ROW_TOP + (a->at - top) * ROW_H, GFX_W, ROW_H); /* The name landed. */
}

/* The columns in which the bars differ, and the words that changed. When a bar changes behind the
 * number, the number is painted once a picture and always whole: an outline cut elsewhere is
 * rounded differently. */
static void show_ping(toolkit_t *a, gfx_surface_t *s, int64_t now)
{
    shown_t *on = &a->on;
    char right[sizeof on->right], line[sizeof on->line], ip[16];
    uint8_t tall[GFX_W], kind[GFX_W];
    const char *title = whose(a, ip);
    int end = number_end(a), was_end = on->number_end;
    bool lost = a->answers && a->past[0] < 0, behind = false;
    find_bars(a, now, tall, kind);
    ping_words(a, right, line);
    /* First what the screen will show, for paint_ping() reads it. */
    for (int x = 0; x < GFX_W; x++) {
        uint8_t t = tall[x], k = kind[x];
        tall[x] = on->tall[x];
        kind[x] = on->kind[x];
        on->tall[x] = t;
        on->kind[x] = k;
    }
    bool new_title = strcmp(title, on->text), new_right = strcmp(right, on->right);
    bool new_line = strcmp(line, on->line), new_number = a->answers != on->info.address;
    int line_end = 14 + width(on->line, SmallB), right_start = 226 - width(on->right, Small);
    copy_text(on->text, sizeof on->text, title);
    copy_text(on->right, sizeof on->right, right);
    copy_text(on->line, sizeof on->line, line);
    on->info.address = a->answers;
    on->number_end = (int16_t)end;
    for (int x = 0, next; x < GFX_W; x = next) {
        next = x + 1;
        if (tall[x] == on->tall[x] && kind[x] == on->kind[x])
            continue;
        while (next < GFX_W && next != end && tall[next] == tall[x] && kind[next] == kind[x] &&
               on->tall[next] == on->tall[x] && on->kind[next] == on->kind[x])
            next++;
        int high = tall[x] > on->tall[x] ? tall[x] : on->tall[x];
        int low = tall[x] < on->tall[x] ? tall[x] : on->tall[x];
        int from = GFX_H - high, to = kind[x] == on->kind[x] ? GFX_H - low : GFX_H;
        if (!lost && x < end && from < NUMBER_END && to > NUMBER_TOP) {
            behind = true;
            if (from < NUMBER_TOP)
                refresh(a, s, x, from, next - x, NUMBER_TOP - from);
            from = to > NUMBER_END ? NUMBER_END : to;
        }
        if (from < to)
            refresh(a, s, x, from, next - x, to - from);
    }
    if (new_number)
        refresh(a, s, 0, NUMBER_TOP, end > was_end ? end : was_end, WORD_END - NUMBER_TOP);
    else if (behind)
        refresh(a, s, 0, NUMBER_TOP, end, NUMBER_END - NUMBER_TOP);
    if (new_title)
        refresh(a, s, 0, 0, GFX_W, NUMBER_TOP);
    else if (new_right) {
        int start = 226 - width(right, Small);
        start = start < right_start ? start : right_start;
        refresh(a, s, start, 0, GFX_W - start, NUMBER_TOP);
    }
    if (new_line) {
        int to = 14 + width(line, SmallB);
        refresh(a, s, 10, LINE_TOP, (to > line_end ? to : line_end) - 10, GFX_H - LINE_TOP);
    }
}

static void show_ports(toolkit_t *a, gfx_surface_t *s)
{
    if ((uint32_t)a->ip != a->on.info.address || a->who != a->on.chosen)
        refresh(a, s, 0, 0, GFX_W, 27);
    for (int i = a->on.count; i < a->port; i++)
        refresh(a, s, 12 + i % 4 * 55, 34 + i / 4 * 49, 51, 44);
}

static void show_range(toolkit_t *a, gfx_surface_t *s)
{
    const shown_t *on = &a->on;
    if ((uint32_t)a->ip != on->info.address || a->who != on->chosen)
        refresh(a, s, 0, 0, GFX_W, 27);
    if (on->count != a->ranged) /* The answer came: the count line and every row change. */
        refresh(a, s, 0, 27, GFX_W, GFX_H - 27);
    else if (on->top != a->scroll)
        refresh(a, s, 0, RANGE_TOP, GFX_W, RANGE_ROWS * RANGE_H);
}

/* The monitor shifts its whole graph on every new sample, so any change in the count, the last
 * level, the drop tally or the link repaints the plot, the heading and the footer together. */
static uint32_t mon_sign(const toolkit_t *a)
{
    return (uint32_t)a->mon_count | (uint32_t)(uint8_t)a->mon_rssi << 8 |
           (uint32_t)a->mon_offline << 16 | a->drops << 17;
}

static void show_monitor(toolkit_t *a, gfx_surface_t *s)
{
    if (a->on.info.address != mon_sign(a))
        refresh(a, s, 0, 0, GFX_W, GFX_ROWS);
}

/* The sweep: its state is the done flags, the count, and the first row shown. */
static uint32_t sweep_sign(const toolkit_t *a)
{
    return (uint32_t)a->swept | (uint32_t)a->too_many << 1 | (uint32_t)a->found_count << 2;
}

static int sweep_seconds(const toolkit_t *a)
{
    if (a->swept || a->job != GET_SWEEP || !a->sent)
        return -1;
    int passed = (int)((a->now - a->sent) / 1000000);
    /* Hold two digits: a sweep this long has stalled, and the count must stay inside the int8_t
     * the shown face keeps, or past 127 s the comparison would never match and the band would be
     * painted on every frame. */
    return passed < 0 ? 0 : passed > 99 ? 99 : passed;
}

static void show_sweep(toolkit_t *a, gfx_surface_t *s)
{
    const shown_t *on = &a->on;
    if (on->info.address != sweep_sign(a)) /* The answer came, or the count changed. */
        refresh(a, s, 0, 27, GFX_W, GFX_H - 27);
    else if (on->count != sweep_seconds(a)) /* Another second of the wait: only the big number. */
        refresh(a, s, 0, 40, 140, 46);
    else if (on->top != a->scroll)
        refresh(a, s, 0, SWEEP_TOP, GFX_W, SWEEP_ROWS * SWEEP_H);
}

static uint8_t wake_sign(const toolkit_t *a, int row)
{
    int top = top_row(a->at, sleepers(a)), who = sleeper(a, top + row);
    return who < 0 ? 0 : (uint8_t)(1 + who * 8 + a->wake[who] * 2 + (top + row == a->at));
}

static void show_sleepers(toolkit_t *a, gfx_surface_t *s)
{
    for (int i = 0; i < ROWS; i++)
        if (a->on.row[i] != wake_sign(a, i))
            refresh(a, s, 0, WAKE_TOP + i * WAKE_H, GFX_W, WAKE_H);
}

static void show_me(toolkit_t *a, gfx_surface_t *s)
{
    const info_t *was = &a->on.info, *is = &a->info;
    if (strcmp(was->net.name, is->net.name) || was->net.channel != is->net.channel ||
        was->net.security != is->net.security)
        refresh(a, s, 0, 0, GFX_W, 27);
    if (was->address != is->address)
        refresh(a, s, 0, 27, GFX_W, ME_TOP - 27);
    if (was->gateway != is->gateway)
        refresh(a, s, 0, ME_TOP, GFX_W, ME_H);
    if (was->dns != is->dns)
        refresh(a, s, 0, ME_TOP + ME_H, GFX_W, ME_H);
    if (was->net.rssi != is->net.rssi)
        refresh(a, s, 0, ME_TOP + 2 * ME_H, GFX_W, ME_H);
}

static void show(toolkit_t *a, gfx_surface_t *s, int64_t now)
{
    a->now = now;
    shown_t *on = &a->on;
    face_t f = face(a);
    if (a->full || on->face != f || on->trouble != a->trouble ||
        (f == MY_NETWORK && on->count != a->link) || (f == LOOKING && on->count != a->link)) {
        memset(on, 0, sizeof *on);
        if (f == PINGING) {
            char ip[16];
            find_bars(a, now, on->tall, on->kind);
            ping_words(a, on->right, on->line);
            copy_text(on->text, sizeof on->text, whose(a, ip));
            on->number_end = (int16_t)number_end(a);
        }
        refresh(a, s, 0, 0, GFX_W, GFX_ROWS);
    } else if (f == THE_DRAWER)
        show_drawer(a, s);
    else if (f == NETWORKS)
        show_networks(a, s);
    else if (f == WATCHING)
        show_monitor(a, s);
    else if (f == ADDRESSES)
        show_addresses(a, s);
    else if (f == PINGING)
        show_ping(a, s, now);
    else if (f == PORT_TILES)
        show_ports(a, s);
    else if (f == PORT_RANGE)
        show_range(a, s);
    else if (f == SWEEPING)
        show_sweep(a, s);
    else if (f == SLEEPERS)
        show_sleepers(a, s);
    else if (f == MY_NETWORK)
        show_me(a, s);
    else if (f == A_NAME && strcmp(on->text, a->name))
        refresh(a, s, 0, 40, GFX_W, 60);
    gfx_surface_clip(s, NULL);

    a->full = false;
    on->face = f;
    on->trouble = a->trouble;
    on->info = a->info;
    on->count = (int8_t)a->link;
    on->again = a->searching;
    on->asking = a->asking;
    on->yes = a->yes;
    if (f == THE_DRAWER)
        on->chosen = a->tile;
    else if (f == NETWORKS)
        on->chosen = a->net;
    else if (f == WATCHING)
        on->info.address = mon_sign(a);
    else if (f == ADDRESSES) {
        on->chosen = a->at;
        on->top = (int8_t)top_row(a->at, rows(a));
        on->typed = a->typed[0];
        on->info.address = a->to_name;
        copy_text(on->text, sizeof on->text, a->typed);
        copy_text(on->line, sizeof on->line, a->found);
    } else if (f == PINGING)
        on->info.address = a->answers;
    else if (f == PORT_TILES) {
        on->chosen = a->who;
        on->count = (int8_t)a->port;
        on->info.address = a->ip;
    } else if (f == PORT_RANGE) {
        on->chosen = a->who;
        on->count = (int8_t)a->ranged;
        on->top = a->scroll;
        on->info.address = a->ip;
    } else if (f == SWEEPING) {
        on->info.address = sweep_sign(a);
        on->top = a->scroll;
        on->count = (int8_t)sweep_seconds(a);
    } else if (f == A_NAME)
        copy_text(on->text, sizeof on->text, a->name);
    for (int i = 0; f == SLEEPERS && i < ROWS; i++)
        on->row[i] = wake_sign(a, i);
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    toolkit_t *a = app;
    work(a, now);
    show(a, s, now);
    int64_t next = a->job ? now + POLL : !wanted(a) ? OS_NEVER : a->due > now ? a->due : now;
    if (face(a) == PINGING && a->answers && slid(a, now) < BAR) {
        int64_t move = a->answered + (slid(a, now) + 1) * (int64_t)SLIDE;
        next = move < next ? move : next;
    }
    return next;
}

static void open_app(void *app, int64_t now)
{
    (void)now;
    toolkit_t *a = app;
    load(a);
    a->full = true;
    a->who = -1;
}

static void close_app(void *app)
{
    (void)app;
    os_cancel();
}

const os_app_t app_toolkit = {SUMIOS_API, sizeof(toolkit_t), open_app, close_app, key, draw};
