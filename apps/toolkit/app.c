#include "toolkit.h"

static void start(void *app, int64_t now)
{
    (void)app;
    (void)now;
}

static void stop(void *app)
{
    toolkit_t *a = app;
    if (a->status == OS_PENDING)
        os_cancel();
    os_typing(false);
}

static bool number(const char *text, int low, int high, int *out)
{
    char *end;
    long value = strtol(text, &end, 10);
    if (end == text || *end || value < low || value > high)
        return false;
    *out = (int)value;
    return true;
}

static bool address(const char *p)
{
    for (int i = 0; i < 4; i++) {
        const char *part = p;
        int n = 0;
        while (*p >= '0' && *p <= '9') {
            n = n * 10 + *p++ - '0';
            if (n > 255 || p - part > 3)
                return false;
        }
        if (p == part || (i < 3 && *p++ != '.'))
            return false;
    }
    return !*p;
}

static bool connection(toolkit_t *a)
{
    static const char *const keys[] = {"name",    "rssi", "channel", "security",
                                       "address", "mask", "gateway", "dns"};
    if (records(a->reply, 2, 8) != 8)
        return false;
    char *fields[16];
    split(a->reply, fields, 8, 2);
    for (int i = 0; i < 8; i++)
        if (strcmp(fields[2 * i], keys[i]) || (i >= 4 && !address(fields[2 * i + 1])))
            return false;
    connection_t *w = &a->wifi;
    if (!number(fields[3], -127, 0, &w->rssi) || !number(fields[5], 1, CHANNELS, &w->channel) ||
        strlen(fields[1]) >= sizeof w->name || strlen(fields[7]) >= sizeof w->security)
        return false;
    strcpy(w->name, fields[1]);
    strcpy(w->security, fields[7]);
    for (char *p = w->security; *p; p++)
        if (*p >= 'a' && *p <= 'z')
            *p -= 'a' - 'A';
    strcpy(w->address, fields[9]);
    strcpy(w->mask, fields[11]);
    strcpy(w->gateway, fields[13]);
    strcpy(w->dns, fields[15]);
    return true;
}

/* Keep only the strongest level per channel. A row can have an empty name. */
static bool channels(toolkit_t *a)
{
    int rows = records(a->reply, 4, 32);
    if (rows < 0)
        return false;
    char *fields[32 * 4];
    split(a->reply, fields, rows, 4);
    for (int i = 0; i < CHANNELS; i++)
        a->levels[i] = GAP;
    for (int i = 0; i < rows; i++) {
        int channel, level;
        if (!number(fields[4 * i], 1, CHANNELS, &channel) ||
            !number(fields[4 * i + 1], -127, 0, &level))
            return false;
        if (level > a->levels[channel - 1])
            a->levels[channel - 1] = level;
        if (!i)
            a->channel = channel - 1;
    }
    return true;
}

static void sample(monitor_t *m, int level)
{
    if (m->count == HISTORY) {
        memmove(m->samples, m->samples + 1, HISTORY - 1);
        m->count--;
    }
    if (level == GAP && m->count && !m->offline)
        m->drops++;
    m->offline = level == GAP;
    m->samples[m->count++] = (int8_t)level;
}

static bool echo(toolkit_t *a)
{
    ping_t *p = &a->ping;
    char *fields[3];
    if (records(a->reply, 3, 1) != 1)
        return false;
    split(a->reply, fields, 1, 3);
    if (!address(fields[0]) || (*p->address && strcmp(p->address, fields[0])))
        return false;
    strcpy(p->address, fields[0]);
    int ms = -1;
    if (strcmp(fields[1], "-")) {
        if (!number(fields[1], 0, 65535, &ms))
            return false;
        p->sum += ms;
        p->received++;
    }
    p->latency[p->count++] = ms;
    return true;
}

static void schedule(toolkit_t *a, request_t request, int64_t when)
{
    a->request = request;
    a->due = when;
}

static void begin(toolkit_t *a, int64_t now)
{
    os_typing(false);
    a->screen = REPORT;
    a->status = 0;
    a->asked = now;
    a->invalid = false;
    a->monitor = (monitor_t){0};
    a->ping = (ping_t){0};
    static const request_t first[] = {INFO, CHANNEL_MAP, INFO, ECHO, LOOKUP, SEND};
    schedule(a, a->tool == PING && !*a->host ? INFO : first[a->tool], now);
}

static int request(toolkit_t *a)
{
    switch (a->request) {
    case INFO:
        return ask("info", "", 201);
    case LEVEL:
        return ask("signal", "", 9);
    case CHANNEL_MAP:
        return ask("scan", "", sizeof a->reply);
    case ECHO:
        /* Keep all four samples on the same address, even for round-robin DNS. */
        return ask("ping", *a->ping.address ? a->ping.address : a->host, 65);
    case LOOKUP:
        return ask("dns", a->host, 17);
    case SEND:
        return ask("wake", a->mac, 5);
    }
    return OS_DENIED;
}

static bool parse(toolkit_t *a, int64_t now)
{
    switch (a->request) {
    case INFO:
        if (!connection(a))
            return false;
        if (a->tool == PING) {
            strcpy(a->ping.address, a->wifi.gateway);
            schedule(a, ECHO, now);
        }
        return true;
    case LEVEL:
        return number(a->reply, -127, 0, &a->wifi.rssi);
    case CHANNEL_MAP:
        return channels(a);
    case ECHO:
        if (!echo(a))
            return false;
        if (a->ping.count < ECHOES)
            schedule(a, ECHO, now + 1000000);
        return true;
    case LOOKUP: {
        size_t n = strlen(a->reply);
        if (!n || a->reply[n - 1] != '\n')
            return false;
        a->reply[n - 1] = 0;
        return address(a->reply);
    }
    case SEND:
        return !strcmp(a->reply, "sent");
    }
    return false;
}

static void update(toolkit_t *a, int64_t now)
{
    if (a->status != OS_PENDING) {
        if (now < a->due)
            return;
        a->due = OS_NEVER;
        a->status = request(a);
    }
    if (a->status == OS_PENDING)
        a->status = answer(a->reply, sizeof a->reply);
    if (a->status == OS_PENDING)
        return;
    if (a->status >= 0) {
        a->status = parse(a, now) ? 0 : OS_FAILED_REQUEST;
        if (a->request == CHANNEL_MAP || a->request == ECHO)
            erase(a->reply, sizeof a->reply);
    }
    if (a->tool != MONITOR)
        return;
    monitor_t *m = &a->monitor;
    if (a->status == OS_DENIED && a->request == LEVEL) {
        /* Older firmware only has the slower connection snapshot. */
        m->slow = true;
        a->status = 0;
    } else if (!a->status || a->status == OS_OFFLINE) {
        sample(m, a->status ? GAP : a->wifi.rssi);
    } else {
        return;
    }
    schedule(a, m->offline || m->slow ? INFO : LEVEL, now + 1000000);
}

static bool hex_digit(int c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
}

/* Insert separators here so that a MAC needs no Shift key on the Cardputer. */
static void type_mac(char mac[18], int c)
{
    size_t n = strlen(mac);
    if (c == OS_KEY_BACKSPACE && n) {
        mac[--n] = 0;
        if (n && mac[n - 1] == ':')
            mac[n - 1] = 0;
    } else if (hex_digit(c) && n < 17) {
        if (n % 3 == 2)
            mac[n++] = ':';
        mac[n++] = (char)c;
        mac[n] = 0;
    }
}

static bool host_name(const char *text)
{
    bool named = false;
    for (; *text; text++) {
        int c = lower(*text);
        if (c == '.' || (c >= '0' && c <= '9'))
            continue;
        if ((c < 'a' || c > 'z') && c != '-' && c != '_')
            return false;
        named = true;
    }
    return named;
}

static void input(toolkit_t *a, const os_key_t *k, int64_t now)
{
    int c = lower(k->code);
    a->invalid = false;
    if (c == OS_KEY_BACKSPACE && k->held & OS_CTRL) {
        if (a->tool == WAKE)
            a->mac[0] = 0;
        else
            a->host[0] = 0;
        return;
    }
    if (c == OS_KEY_ENTER) {
        if (a->tool == WAKE) {
            if (strlen(a->mac) != 17 || !strchr("02468ace", a->mac[1]) ||
                !strcmp(a->mac, "00:00:00:00:00:00")) {
                a->invalid = true;
                return;
            }
            a->screen = CONFIRM;
            os_typing(false);
        } else if (*a->host ? !host_name(a->host) : a->tool == DNS) {
            a->invalid = true;
        } else {
            begin(a, now);
        }
    } else if (k->held & (OS_CTRL | OS_ALT | OS_OPT)) {
        return;
    } else if (a->tool == WAKE) {
        type_mac(a->mac, c);
    } else {
        /* Keep mistakes visible. Silently dropping a slash could change the requested name. */
        a->invalid = !edit(a->host, sizeof a->host, k, false);
    }
}

static void enter_field(toolkit_t *a)
{
    a->screen = EDIT;
    a->invalid = false;
    os_typing(true);
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    toolkit_t *a = app;
    if (k->kind == OS_RELEASE)
        return true;
    int c = k->code;
    if (k->kind == OS_REPEAT && (c == OS_KEY_ENTER || c == OS_KEY_ESC))
        return true;
    if (a->screen == MENU) {
        if (c == OS_KEY_LEFT || c == OS_KEY_RIGHT || c == OS_KEY_TAB)
            a->tool = a->tool < PING ? PING : CONNECTION;
        else if (arrow(c))
            a->tool = step(a->tool, arrow(c), TOOLS);
        else if (c == OS_KEY_ENTER) {
            if (a->tool >= PING)
                enter_field(a);
            else
                begin(a, now);
        } else
            return false;
    } else if (c == OS_KEY_ESC) {
        stop(a);
        a->status = 0;
        a->due = OS_NEVER;
        if (a->screen == CONFIRM || (a->screen == REPORT && a->tool >= PING))
            enter_field(a);
        else
            a->screen = MENU;
    } else if (a->screen == EDIT) {
        input(a, k, now);
    } else if (a->status != OS_PENDING && !(a->tool == PING && a->due != OS_NEVER)) {
        if (a->tool == BANDS && !a->status && arrow(c))
            a->channel = step(a->channel, arrow(c), CHANNELS);
        else if (c == OS_KEY_ENTER) {
            if (a->screen == REPORT && a->tool >= PING)
                enter_field(a);
            else
                begin(a, now);
        }
    }
    return true;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    toolkit_t *a = app;
    if (a->screen == REPORT)
        update(a, now);
    toolkit_view(a, s, now);
    if (a->screen != REPORT)
        return OS_NEVER;
    return a->status == OS_PENDING ? now + 50000 : a->due;
}

const os_app_t app_toolkit = {SUMIOS_API, sizeof(toolkit_t), start, stop, key, draw};
