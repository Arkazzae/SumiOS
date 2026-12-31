/* Runs one app in real time for sim.mjs. Built with -DAPP=<the app's os_app_t>
 * and -DAPP_ID=<its id as a text>, and with -DAPP_NETWORK=<what tools/apps/network.py printed> when
 * there is an app.json. An app's requests are checked as on a device and then end as offline.
 *
 * Commands come as lines on stdin. Records go out on stdout: a letter, the length in 4 bytes with
 * the lowest first, then the content. P is a picture of 240 x 135 in RGB565, J is JSON with what
 * changed. The app, the stage and the sanitizers write to stderr. The card and the saved values are
 * kept in the working folder, in card/ and values. */
#define _XOPEN_SOURCE 700

#include <ftw.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "stage/stage.h"
#include "system/keymap.h"

#include "../../sdk/large.h"

extern const os_app_t APP;

enum {
    W = 240,
    H = 135,
    REFRESH = 16812,
    PASS_MAX = 100000, /* Microseconds of real time one pass may count, whatever came in between. */
    REPEAT_AFTER = 350000,
    REPEAT_EVERY = 90000,
    SAVE_AFTER = 300000,
    DOWN_MAX = 8,
    KNOWN_MAX = 4096,
};

static int out;
static char in[4096];
static size_t have;

static void quit(void);

static int64_t real_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

static void put(const void *data, size_t size)
{
    for (const char *p = data; size;) {
        ssize_t n = write(out, p, size);
        if (n <= 0)
            quit();
        p += n;
        size -= (size_t)n;
    }
}

static void record(char kind, const void *data, size_t size)
{
    uint8_t head[5] = {(uint8_t)kind, (uint8_t)size, (uint8_t)(size >> 8), (uint8_t)(size >> 16),
                       (uint8_t)(size >> 24)};
    put(head, sizeof head);
    put(data, size);
}

static void event(const char *json)
{
    record('J', json, strlen(json));
}

/* --- The card in card/ and the values in values --- */

/* A path that can live in card/: from the root, no empty parts, no . or .. and nothing that the
 * card cannot store. */
static bool fits(const char *path)
{
    if (path[0] != '/' || strlen(path) > OS_PATH_MAX || strpbrk(path, "\\:*?\"<>|"))
        return false;
    for (const char *p = path; p; p = strchr(p + 1, '/')) {
        size_t n = strcspn(p + 1, "/");
        if (!n || (p[1] == '.' && (n == 1 || (n == 2 && p[2] == '.'))))
            return false;
    }
    return true;
}

/* What each path in card/ held when it was last read or written. A save changes only what the app
 * changed since, and never touches a path that is not here: those belong to somebody else. */
static struct known {
    char path[OS_PATH_MAX + 1]; /* Empty when the place is free. */
    uint64_t sum;
    bool folder, seen;
} paths[KNOWN_MAX], *gone[KNOWN_MAX];

/* FNV-1a, 64 bits. */
static uint64_t sum(const uint8_t *data, size_t size)
{
    uint64_t h = 14695981039346656037u;
    for (size_t i = 0; i < size; i++)
        h = (h ^ data[i]) * 1099511628211u;
    return h;
}

static struct known *known_as(const char *path)
{
    for (int i = 0; i < KNOWN_MAX; i++)
        if (!strcmp(paths[i].path, path))
            return &paths[i];
    return NULL;
}

static void remember(struct known *k, const char *path, bool folder, uint64_t s)
{
    if (!k && !(k = known_as("")))
        return;
    snprintf(k->path, sizeof k->path, "%s", path);
    k->folder = folder;
    k->sum = s;
    k->seen = true;
}

/* True when every folder on the way to card<name> is a real folder and not a link. With `make`,
 * the missing ones are made. */
static bool way(const char *name, bool make)
{
    char path[OS_PATH_MAX + 8];
    struct stat st;
    snprintf(path, sizeof path, "card%s", name);
    for (char *p = strchr(path, '/'); p; p = strchr(p + 1, '/')) {
        *p = 0;
        if (lstat(path, &st) ? !make || mkdir(path, 0755) : !S_ISDIR(st.st_mode))
            return false;
        *p = '/';
    }
    return true;
}

/* Writes a file next to the values and then puts it in place, so that it is whole or not there. */
static bool replace(const char *path, const void *data, size_t size)
{
    FILE *f = fopen("saving", "wb");
    bool ok = f && (!size || fwrite(data, size, 1, f) == 1);
    ok = f && !fclose(f) && ok;
    return ok && !rename("saving", path);
}

static bool keep(const char *name, bool folder, const void *data, size_t size)
{
    char path[OS_PATH_MAX + 8];
    struct stat st;
    snprintf(path, sizeof path, "card%s", name);
    if (!way(name, true))
        return false;
    if (!folder)
        return replace(path, data, size);
    return !mkdir(path, 0755) || (!lstat(path, &st) && S_ISDIR(st.st_mode));
}

static int load_one(const char *path, const struct stat *st, int type, struct FTW *at)
{
    const char *name = path + strlen("card");
    (void)at;
    if (!*name || (type != FTW_F && type != FTW_D))
        return 0;
    if (!fits(name)) {
        fprintf(stderr, "%s stays off the card: the card cannot store its name\n", name);
        return 0;
    }
    if (type == FTW_D) {
        os_make_folder(name);
        remember(NULL, name, true, 0);
        return 0;
    }
    FILE *f = fopen(path, "rb");
    uint8_t *data = malloc((size_t)st->st_size + 1);
    if (f && data && fread(data, 1, (size_t)st->st_size, f) == (size_t)st->st_size) {
        stage_bytes(name, data, (size_t)st->st_size);
        remember(NULL, name, false, sum(data, (size_t)st->st_size));
    } else {
        fprintf(stderr, "%s cannot be read\n", path);
    }
    free(data);
    if (f)
        fclose(f);
    return 0;
}

static void load(void)
{
    size_t size;
    void *values = stage_values(&size);
    FILE *f = fopen("values", "rb");
    if (f && fread(values, size, 1, f) != 1)
        memset(values, 0, size);
    if (f)
        fclose(f);
    nftw("card", load_one, 16, FTW_PHYS);
}

static int longer_first(const void *a, const void *b)
{
    size_t x = strlen((*(struct known *const *)a)->path);
    size_t y = strlen((*(struct known *const *)b)->path);
    return (x < y) - (x > y);
}

/* A file changed on disk but not by the app stays as it is on disk. */
static void save(void)
{
    size_t size, n = 0;
    const void *data = stage_values(&size);
    if (!replace("values", data, size))
        perror("values");

    for (int i = 0; i < KNOWN_MAX; i++)
        paths[i].seen = false;
    bool folder;
    const char *name;
    for (int at = 0; (name = stage_card_next(&at, &folder, &data, &size));) {
        if (!fits(name)) {
            fprintf(stderr, "%s stays on the stage: the name leads outside the card\n", name);
            continue;
        }
        struct known *k = known_as(name);
        uint64_t s = folder ? 0 : sum(data, size);
        if (k)
            k->seen = true;
        if (k && k->folder == folder && k->sum == s)
            continue;
        if (keep(name, folder, data, size))
            remember(k, name, folder, s);
        else
            fprintf(stderr, "%s is not saved in card/ yet, the next save tries again\n", name);
    }

    for (int i = 0; i < KNOWN_MAX; i++)
        if (*paths[i].path && !paths[i].seen)
            gone[n++] = &paths[i];
    qsort(gone, n, sizeof *gone, longer_first); /* What is inside a folder goes before it. */
    for (size_t i = 0; i < n; i++) {
        char path[OS_PATH_MAX + 8];
        snprintf(path, sizeof path, "card%s", gone[i]->path);
        if (way(gone[i]->path, false) && gone[i]->folder)
            rmdir(path); /* Fails when it holds something unknown, which then stays. */
        else if (way(gone[i]->path, false))
            unlink(path);
        *gone[i]->path = 0;
    }
}

/* --- The world around the app --- */

static void set_clock(bool known)
{
    time_t t = time(NULL);
    struct tm l = *localtime(&t), u = *gmtime(&t);
    int days = l.tm_year != u.tm_year ? l.tm_year - u.tm_year : l.tm_yday - u.tm_yday;
    os_time_t now = {
        (int16_t)(l.tm_year + 1900),
        (uint8_t)(l.tm_mon + 1),
        (uint8_t)l.tm_mday,
        (uint8_t)((l.tm_wday + 6) % 7),
        (uint8_t)l.tm_hour,
        (uint8_t)l.tm_min,
        (uint8_t)l.tm_sec,
        (int16_t)(days * 1440 + (l.tm_hour - u.tm_hour) * 60 + l.tm_min - u.tm_min),
    };
    stage_time(known ? &now : NULL);
}

static size_t quote(char *to, const char *text)
{
    char *p = to;
    if (!text)
        return (size_t)sprintf(to, "null");
    *p++ = '"';
    for (const unsigned char *c = (const unsigned char *)text; *c; c++) {
        if (*c < 32 || *c == '"' || *c == '\\')
            p += sprintf(p, "\\u%04x", *c);
        else
            *p++ = (char)*c;
    }
    *p++ = '"';
    *p = 0;
    return (size_t)(p - to);
}

/* The card on the home screen as JSON. Its texts have at most 127 bytes each. */
static void describe(char *to)
{
    const os_card_t *c = stage_home_card();
    if (!c) {
        strcpy(to, "{\"card\":null}");
        return;
    }
    to += sprintf(to, "{\"card\":{\"title\":");
    to += quote(to, c->title);
    to += sprintf(to, ",\"line\":");
    to += quote(to, c->line);
    to += sprintf(to, ",\"alert\":");
    to += quote(to, c->alert);
    sprintf(to, ",\"colour\":%u,\"seconds\":%lld,\"picture\":%s}}", c->colour,
            (long long)((c->end - c->start) / 1000000), c->picture ? "true" : "false");
}

/* The notifications of the app as JSON: those that wait, then those that came. */
static void notices(char *to)
{
    const os_notice_t *n;
    bool waits;
    to += sprintf(to, "{\"notices\":[");
    for (int i = 0; (n = stage_notice(i, &waits)); i++) {
        to += sprintf(to, "%s{\"title\":", i ? "," : "");
        to += quote(to, n->title);
        to += sprintf(to, ",\"line\":");
        to += quote(to, n->line);
        to += sprintf(to, ",\"at\":%lld,\"waits\":%s}", (long long)n->at, waits ? "true" : "false");
    }
    strcpy(to, "]}");
}

/* --- Time and keys --- */

static int speed = 100; /* Percent of real time. */
static int64_t at, next = OS_NEVER;
static unsigned sent, changes;
static bool typing, open_sent, full, cyrillic;
static char card_sent[3072];
/* 32 notifications with two texts of 47 bytes, each at most six characters in JSON. */
static char notices_sent[32 * (2 * 47 * 6 + 80)];

static struct {
    unsigned from, to, held;
} down[DOWN_MAX];
static int repeating; /* 1 + the place in down[] of the key that repeats, or 0. */
static int64_t repeat_at;

/* The values of the app's account come from the file account, a line such as token=secret each. */
static void open_network(void)
{
#ifdef APP_NETWORK
#include APP_NETWORK
    stage_declares(app_network, sizeof app_network);
    char values[2304] = "";
    FILE *f = fopen("account", "r");
    if (f) {
        values[fread(values, 1, sizeof values - 1, f)] = 0;
        fclose(f);
    }
    stage_account(values);
#endif
}

static void open_app(void)
{
    open_network();
    memset(down, 0, sizeof down);
    repeating = 0;
    stage_turn(0, 0, 0);
    stage_id(APP_ID);
    stage_open(&APP);
    if (!strcmp(APP_ID, "passwords"))
        cyrillic = false;
    event(cyrillic ? "{\"cyrillic\":true}" : "{\"cyrillic\":false}");
    sent = 0;
}

/* While nobody types, ; , . and / are the arrows of the device, also with Shift. */
static unsigned meaning(unsigned code)
{
    static const char keys[] = ";:,<.>/?";
    static const uint16_t arrows[] = {OS_KEY_UP,   OS_KEY_UP,   OS_KEY_LEFT,  OS_KEY_LEFT,
                                      OS_KEY_DOWN, OS_KEY_DOWN, OS_KEY_RIGHT, OS_KEY_RIGHT};
    const char *k = code && code < 128 ? strchr(keys, (int)code) : NULL;
    return k && !stage_typing() ? arrows[k - keys] : code;
}

/* A physical key has its own identity, even when it types the same character
 * as another key after a change of layout. */
enum { BOARD = 65536, CAPS = 32 };

static void key(unsigned code, unsigned held, unsigned kind)
{
    int i = 0;
    while (i < DOWN_MAX && down[i].from != (kind == OS_PRESS ? 0 : code))
        i++;
    if (i == DOWN_MAX || !code)
        return;
    if (kind == OS_PRESS) {
        unsigned to;
        if (code >= BOARD) {
            unsigned pos = code - BOARD;
            keymap_t map = {.typing = stage_typing(), .caps = held & CAPS,
                            .held = held & (OS_SHIFT | OS_CTRL | OS_ALT),
                            .cyrillic = cyrillic && stage_typing()};
            if (!pos) /* Backquote is Fn + the top left key. Esc has a key of its own. */
                map.held |= OS_FN;
            os_key_t k;
            if (!keymap_event(&map, (key_event_t){pos, true}, stage_now(), &k))
                return;
            to = k.code;
            held = k.held;
        } else {
            to = meaning(code);
        }
        down[i].from = code;
        down[i].to = to;
        down[i].held = held;
        repeating = i + 1;
        repeat_at = stage_now() + REPEAT_AFTER;
        stage_key(down[i].to, held, OS_PRESS);
        return;
    }
    stage_key(down[i].to, down[i].held, OS_RELEASE);
    down[i].from = 0;
    repeating = repeating == i + 1 ? 0 : repeating;
}

static void repeat(void)
{
    if (!repeating || at < repeat_at)
        return;
    stage_run(repeat_at);
    stage_key(down[repeating - 1].to, down[repeating - 1].held, OS_REPEAT);
    repeat_at += REPEAT_EVERY;
    repeat_at = repeat_at <= at ? at + REPEAT_EVERY : repeat_at;
}

/* --- Commands --- */

static void quit(void)
{
    stage_close();
    save();
    exit(EXIT_SUCCESS);
}

/* Bytes that follow a command, from what was read already and from stdin. */
static void take(char *to, size_t size)
{
    size_t n = have < size ? have : size;
    memcpy(to, in, n);
    memmove(in, in + n, have - n);
    have -= n;
    for (ssize_t got; n < size; n += (size_t)got)
        if ((got = read(0, to + n, size - n)) <= 0)
            quit();
}

static void report(void);

/* Draws what is due at `at` and sends it. */
static void pass(void)
{
    repeat();
    next = stage_run(at);
    report();
}

static void command(const char *line)
{
    unsigned a, b, c;
    int x, y, z, n;
    char name[OS_PATH_MAX + 2];
    if (sscanf(line, "key %u %u %u", &a, &b, &c) == 3 && a <= 0xFFFF && b < 32 &&
        (c == OS_PRESS || c == OS_RELEASE))
        key(a, b, c);
    else if (sscanf(line, "board %u %u %u", &a, &b, &c) == 3 && a < KEY_COUNT && b < 64 &&
             (c == OS_PRESS || c == OS_RELEASE))
        key(BOARD + a, b, c);
    else if (!strcmp(line, "layout") && stage_is_open() && stage_typing() &&
             !strcmp(os_language(), "ru")) {
        cyrillic = !cyrillic;
        event(cyrillic ? "{\"cyrillic\":true}" : "{\"cyrillic\":false}");
    }
    else if (sscanf(line, "speed %u", &a) == 1 && a <= 100)
        speed = (int)a;
    else if (!strcmp(line, "step")) {
        /* At once, because more steps may have arrived with this one. */
        at = next == OS_NEVER ? at + REFRESH : next > at ? next : at;
        pass();
    } else if (!strcmp(line, "g0"))
        stage_close();
    else if (!strcmp(line, "open") && !stage_is_open())
        open_app();
    else if (sscanf(line, "card %u", &a) == 1)
        stage_card_in(a);
    else if (sscanf(line, "full %u", &a) == 1)
        stage_card_space((full = a) ? 0 : 1u << 20);
    else if (sscanf(line, "clock %u", &a) == 1)
        set_clock(a);
    else if (sscanf(line, "tilt %d %d %d", &x, &y, &z) == 3)
        stage_tilt(&(os_tilt_t){(int16_t)x, (int16_t)y, (int16_t)z});
    else if (sscanf(line, "turn %d %d %d", &x, &y, &z) == 3)
        stage_turn((int16_t)x, (int16_t)y, (int16_t)z);
    else if (!strcmp(line, "tilt none"))
        stage_tilt(NULL);
    else if (sscanf(line, "language %2[a-z]%n", name, &n) == 1 && n == 11 && !line[n]) {
        bool was_open = stage_is_open();
        stage_close();
        stage_language(name);
        cyrillic = false;
        if (was_open)
            open_app();
    } else if (sscanf(line, "file %u %n", &a, &n) == 1 && strlen(line + n) <= OS_PATH_MAX) {
        char *data = malloc(a + 1u);
        if (!data)
            quit();
        take(data, a);
        if (fits(line + n) && !full)
            stage_bytes(line + n, data, a);
        else
            fprintf(stderr, "%s is not on the card: %s\n", line + n,
                    full ? "the card is full" : "the card cannot store its name");
        free(data);
    } else {
        fprintf(stderr, "the simulator does not know \"%s\"\n", line);
    }
}

static void read_commands(void)
{
    ssize_t n = read(0, in + have, sizeof in - have);
    if (n <= 0)
        quit();
    have += (size_t)n;
    for (char *end; (end = memchr(in, '\n', have));) {
        char line[OS_PATH_MAX + 64] = "";
        size_t length = (size_t)(end - in);
        if (length < sizeof line)
            memcpy(line, in, length);
        have -= length + 1;
        memmove(in, end + 1, have);
        command(line);
    }
    if (have == sizeof in)
        have = 0;
}

/* --- Out --- */

static void report(void)
{
    char json[sizeof card_sent];
    const uint16_t *pixels = stage_pixels();
    if (pixels && stage_drawn() != sent)
        record('P', pixels, W * H * sizeof *pixels);
    sent = stage_drawn();
    if (stage_is_open() != open_sent) {
        open_sent = stage_is_open();
        os_asks_t asks;
        os_asks(APP.memory, &asks);
        snprintf(json, sizeof json, "{\"open\":%s,\"memory\":%u,\"block\":%u}",
                 open_sent ? "true" : "false", (unsigned)asks.state, (unsigned)asks.block);
        event(json);
    }
    if (stage_typing() != typing) {
        typing = stage_typing();
        event(typing ? "{\"typing\":true}" : "{\"typing\":false}");
    }
    unsigned hz = stage_tone();
    if (hz) {
        snprintf(json, sizeof json, "{\"tone\":[%u,%u]}", hz, stage_tone_ms());
        event(json);
    }
    /* The wave, then the notes that are down. */
    static char notes_sent[64] = "{\"notes\":[0]}";
    uint8_t notes[OS_NOTES_MAX];
    os_wave_t wave;
    int count = stage_notes(notes, &wave), used = snprintf(json, sizeof json, "{\"notes\":[%d", wave);
    for (int i = 0; i < count; i++)
        used += snprintf(json + used, sizeof json - (size_t)used, ",%d", notes[i]);
    snprintf(json + used, sizeof json - (size_t)used, "]}");
    if (strcmp(json, notes_sent)) {
        strcpy(notes_sent, json);
        event(json);
    }
    describe(json);
    if (strcmp(json, card_sent)) {
        strcpy(card_sent, json);
        event(json);
    }
    static char list[sizeof notices_sent];
    notices(list);
    if (strcmp(list, notices_sent)) {
        strcpy(notices_sent, list);
        event(list);
    }
}

/* The argument is the language, such as "pl". */
int main(int argc, char **argv)
{
    /* Ctrl+C in the terminal reaches sim.mjs, which closes stdin, so the app can save. */
    signal(SIGINT, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);
    out = dup(1);
    dup2(2, 1);
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc > 1 && strlen(argv[1]) == 2)
        stage_language(argv[1]);
    load();
    changes = stage_changes();
    stage_random((uint32_t)time(NULL));
    set_clock(true);
    open_app();
    at = stage_now();
    next = stage_run(at);
    report();

    int64_t clock = real_us(), save_at = 0;
    for (;;) {
        /* While time runs, wake at least every PASS_MAX, so that it runs for an idle app too. */
        int64_t wake = repeating && repeat_at < next ? repeat_at : next;
        int64_t idle = speed ? PASS_MAX : INT64_MAX;
        if (speed && wake != OS_NEVER && (wake - at) * 100 / speed < idle)
            idle = (wake - at) * 100 / speed;
        if (save_at && save_at - clock < idle)
            idle = save_at - clock;
        struct pollfd p = {0, POLLIN, 0};
        int ms = idle == INT64_MAX ? -1 : idle <= 0 ? 0 : (int)((idle + 999) / 1000);
        bool ready = poll(&p, 1, ms) > 0;

        int64_t t = real_us();
        at += (t - clock < PASS_MAX ? t - clock : PASS_MAX) * speed / 100;
        clock = t;
        stage_run(at);
        if (ready)
            read_commands();
        pass();

        if (stage_changes() != changes && !save_at)
            save_at = clock + SAVE_AFTER;
        if (save_at && clock >= save_at) {
            save();
            changes = stage_changes();
            save_at = 0;
        }
    }
}
