/* Cookies, by RFC 6265 and its revision, draft-ietf-httpbis-rfc6265bis. They live in one block of
 * memory, oldest first, and go when the browser closes. Only those of a site that the reader chose
 * to keep are saved, in the device and never on the card.
 *
 * Everything here is C. The work is a few hundred bytes for each answer of a server, and the rules
 * have to be easy to read. */
#pragma once
/* Small rather than fast: this runs for a tag or a key. The loops over every byte are in scan.c. */
#pragma GCC push_options
#pragma GCC optimize("Os")
#include "scan.h"
#include "url.h"

enum {
    JAR_SIZE = 1536,
    JAR_SAVED = 1024,  /* The longest value of os_save. */
    CRUMB_MOST = 1000, /* Name and value together. */
    COOKIE_LINE = 1024,
    DAY = 86400,
};
enum { HOST_ONLY = 1, HIDDEN = 2, STRICT = 4, ANYWHERE = 8, KEEPS = 16 };

/* The texts follow: host, path, name and value, without an end, then up to three zeros. */
typedef struct {
    uint32_t until; /* Seconds since 1970. 0: until the browser closes. */
    uint16_t size;  /* Of the whole record. */
    uint16_t value;
    uint8_t flags; /* HIDDEN is HttpOnly, STRICT and ANYWHERE are SameSite. */
    uint8_t host, path, name;
} crumb_t;

typedef struct {
    char bytes[JAR_SIZE];
    uint16_t used;
    bool changed;
} jar_t;

typedef struct {
    const char *p;
    size_t n;
} part_t;

static crumb_t crumb(const jar_t *j, int at)
{
    crumb_t c;
    memcpy(&c, j->bytes + at, sizeof c);
    return c;
}

static part_t crumb_host(const jar_t *j, int at)
{
    return (part_t){j->bytes + at + sizeof(crumb_t), crumb(j, at).host};
}

static bool same_part(part_t a, part_t b)
{
    return a.n == b.n && !memcmp(a.p, b.p, a.n);
}

/* In any case of the letters. `word` is in lower case. */
static bool is_word(part_t s, const char *word)
{
    size_t n = strlen(word);
    if (s.n != n)
        return false;
    for (size_t i = 0; i < n; i++)
        if (lower((unsigned char)s.p[i]) != word[i])
            return false;
    return true;
}

static part_t trimmed(const char *p, const char *end)
{
    while (p < end && *p == ' ')
        p++;
    while (p < end && end[-1] == ' ')
        end--;
    return (part_t){p, (size_t)(end - p)};
}

static part_t host_of(const char *url)
{
    return (part_t){url + 8, strcspn(url + 8, ":/?#")};
}

static part_t path_of(const char *url)
{
    const char *p = url + 8 + strcspn(url + 8, "/?#");
    return *p == '/' ? (part_t){p, strcspn(p, "?#")} : (part_t){"/", 1};
}

/* ---- Who a name belongs to ---- */

/* Under some names anybody can have a name, as under co.uk. A cookie for all of these would be seen
 * by strangers. Browsers carry a list of about ten thousand such names, too much for here. This
 * rule errs towards caution instead:
 *
 * SHARED, and a cookie for it is refused: one label, the usual words before a country, and hosts of
 * many people's sites.
 * MAYBE, and a cookie for it goes back only to the host that set it: any other name of up to three
 * letters before a country, or of up to two before anything else. wp.pl is such a case.
 *
 * What it misses is longer regional names. There a neighbour could plant a cookie, but not read
 * one. */
enum { OWN, MAYBE, SHARED };

static int shared(part_t d)
{
    static const char *const words[] = {
        "co",     "com",     "net",    "org",    "edu",      "gov",     "ac",   "or",
        "ne",     "go",      "gob",    "gouv",   "govt",     "info",    "name", "asso",
        "firm",   "nom",     "biz",    "mil",    "sch",      "ltd",     "plc",  "nhs",
        "ind",    "gen",     "web",    "store",  "school",   "police",  "waw",  "lodz",
        "krakow", "wroclaw", "poznan", "gdansk", "katowice", "warszawa"};
    static const char *const hosts[] = {
        "github.io",         "gitlab.io",      "pages.dev",      "workers.dev",
        "vercel.app",        "netlify.app",    "web.app",        "firebaseapp.com",
        "herokuapp.com",     "blogspot.com",   "cloudfront.net", "azurewebsites.net",
        "appspot.com",       "run.app",        "fly.dev",        "onrender.com",
        "deno.dev",          "glitch.me",      "neocities.org",  "duckdns.org",
        "trycloudflare.com", "readthedocs.io", "codeberg.page",  "translate.goog",
        "amazonaws.com"};
    const char *end = d.p + d.n, *dot = scan_byte(d.p, end, '.');
    if (dot == end)
        return SHARED;
    static const char cloud[] = ".amazonaws.com";
    if (d.n >= sizeof cloud && !memcmp(end - (sizeof cloud - 1), cloud, sizeof cloud - 1))
        return SHARED;
    for (unsigned i = 0; i < sizeof hosts / sizeof *hosts; i++)
        if (is_word(d, hosts[i]))
            return SHARED;
    part_t first = {d.p, (size_t)(dot - d.p)};
    if (scan_byte(dot + 1, end, '.') != end)
        return OWN;
    bool country = end - dot == 3;
    for (unsigned i = 0; country && i < sizeof words / sizeof *words; i++)
        if (is_word(first, words[i]))
            return SHARED;
    return first.n <= (country ? 3u : 2u) ? MAYBE : OWN;
}

static bool numeric(part_t host)
{
    size_t n = host.n;
    while (n && host.p[n - 1] != '.')
        n--;
    return host.n && host.p[n] >= '0' && host.p[n] <= '9';
}

/* The part of a host that one owner has: site.co.uk of www.shop.site.co.uk. */
static part_t site_of(part_t host)
{
    const char *p = host.p + host.n;
    if (numeric(host))
        return host;
    while (p > host.p) {
        while (p > host.p && p[-1] != '.')
            p--;
        part_t d = {p, (size_t)(host.p + host.n - p)};
        if (shared(d) == OWN)
            return d;
        p -= p > host.p;
    }
    return host;
}

static bool same_site(const char *a, const char *b)
{
    return same_part(site_of(host_of(a)), site_of(host_of(b)));
}

/* ---- Time ---- */

static int64_t seconds(int year, int month, int day, int clock)
{
    year -= month < 3;
    int era = year / 400, y = year - era * 400, m = (month + 9) % 12;
    int days = y * 365 + y / 4 - y / 100 + (153 * m + 2) / 5 + day - 1;
    return ((int64_t)era * 146097 + days - 719468) * DAY + clock;
}

/* 0 while the device does not know it. */
static uint32_t utc(void)
{
    os_time_t t;
    return os_time(&t) ? (uint32_t)(seconds(t.year, t.month, t.day,
                                            (t.hour * 60 + t.minute - t.zone) * 60 + t.second))
                       : 0;
}

/* At most `most` digits with no other behind them. -1 when there are none or more. */
static int number(const char **p, const char *end, int most)
{
    int v = 0, n = 0;
    for (; *p < end && **p >= '0' && **p <= '9'; (*p)++, n++)
        v = n < most ? v * 10 + **p - '0' : v;
    return n && n <= most ? v : -1;
}

/* The forgiving way of RFC 6265 section 5.1.1: parts in any order. False when one is missing. */
static bool cookie_date(const char *p, const char *end, int64_t *out)
{
    static const char names[] = "janfebmaraprmayjunjulaugsepoctnovdec";
    int clock = -1, day = -1, month = -1, year = -1;
    while (p < end) {
        unsigned char c = (unsigned char)*p;
        if ((c >= ' ' && c < '0') || (c > ':' && c < 'A') || (c > 'Z' && c < 'a') || c > 'z') {
            p++;
            continue;
        }
        const char *from = p;
        while (p < end && ((*p >= '0' && *p <= ':') || (lower(*p) >= 'a' && lower(*p) <= 'z')))
            p++;
        const char *q = from;
        int a = number(&q, p, 4), digits = (int)(q - from);
        if (a >= 0 && digits < 3 && q < p && *q == ':' && clock < 0) {
            q++;
            int minute = number(&q, p, 2), second = -1;
            if (q < p && *q == ':') {
                q++;
                second = number(&q, p, 2);
            }
            if (minute >= 0 && second >= 0) {
                if (a > 23 || minute > 59 || second > 59)
                    return false;
                clock = (a * 60 + minute) * 60 + second;
                continue;
            }
        }
        if (a >= 0 && digits < 3 && day < 0)
            day = a;
        else if (!digits && month < 0 && p - from >= 3) {
            for (int i = 0; i < 12; i++)
                if (starts(from, (char[]){names[i * 3], names[i * 3 + 1], names[i * 3 + 2], 0}))
                    month = i + 1;
        } else if (a >= 0 && digits > 1 && year < 0)
            year = a < 70 ? a + 2000 : a < 100 ? a + 1900 : a;
    }
    if (clock < 0 || month < 0 || day < 1 || day > 31 || year < 1601)
        return false;
    *out = seconds(year, month, day, clock);
    return true;
}

/* ---- The jar ---- */

static void jar_cut(jar_t *j, int at)
{
    int size = crumb(j, at).size;
    memmove(j->bytes + at, j->bytes + at + size, j->used - at - size);
    j->used -= size;
    erase(j->bytes + j->used, size);
    j->changed = true;
}

static bool jar_keeps(const jar_t *j, part_t site)
{
    for (int at = 0; at < j->used; at += crumb(j, at).size)
        if (crumb(j, at).flags & KEEPS && same_part(crumb_host(j, at), site))
            return true;
    return false;
}

static bool jar_add(jar_t *j, int at, crumb_t c, const part_t text[4])
{
    size_t size = sizeof c + text[0].n + text[1].n + text[2].n + text[3].n;
    c.size = (uint16_t)((size + 3) & ~3u);
    if (j->used + c.size > JAR_SIZE)
        return false;
    char *p = j->bytes + at;
    memmove(p + c.size, p, j->used - at);
    memset(p + c.size - 4, 0, 4);
    memcpy(p, &c, sizeof c);
    p += sizeof c;
    for (int i = 0; i < 4; p += text[i++].n)
        memcpy(p, text[i].p, text[i].n);
    j->used += c.size;
    return j->changed = true;
}

/* Make room for a cookie of `site` by dropping what is missed least: what has ended, then the
 * oldest of this site when it has more than half of the jar, then the oldest of sites that are not
 * kept. So one site cannot push out the others. */
static void jar_room(jar_t *j, int *place, size_t size, part_t site, uint32_t now)
{
    while (j->used + size > JAR_SIZE) {
        int own = 0, best = 0, victim = -1;
        for (int at = 0; at < j->used; at += crumb(j, at).size)
            if (same_part(site_of(crumb_host(j, at)), site))
                own += crumb(j, at).size;
        for (int at = 0; at < j->used; at += crumb(j, at).size) {
            crumb_t c = crumb(j, at);
            part_t its = site_of(crumb_host(j, at));
            int worth = c.flags & KEEPS                              ? 0
                        : c.until && c.until <= now                  ? 5
                        : same_part(its, site) && own > JAR_SIZE / 2 ? (c.flags & HIDDEN ? 3 : 4)
                        : jar_keeps(j, its)                          ? 1
                                                                     : 2;
            if (worth > best) {
                best = worth;
                victim = at;
            }
        }
        if (victim < 0)
            return;
        if (victim < *place)
            *place -= crumb(j, victim).size;
        jar_cut(j, victim);
    }
}

/* One value of Set-Cookie from the answer of `url`. What is wrong with it in any way is left out.
 */
static void jar_take(jar_t *j, const char *url, const char *p, const char *end, uint32_t now)
{
    for (const char *q = p; q < end; q++)
        if ((unsigned char)*q < ' ' || *q == 127)
            return;
    const char *stop = scan_byte(p, end, ';'), *is = scan_byte(p, stop, '=');
    if (is == stop)
        return;
    part_t host = host_of(url), name = trimmed(p, is), value = trimmed(is + 1, stop);
    part_t path = {0}, domain = {0};
    bool secure = false, lasts = false, by_age = false;
    int64_t until = 0;
    crumb_t c = {0};
    if (!name.n || name.n > 255 || name.n + value.n > CRUMB_MOST)
        return;
    while (stop < end) {
        p = stop + 1;
        stop = scan_byte(p, end, ';');
        is = scan_byte(p, stop, '=');
        part_t key = trimmed(p, is), v = is < stop ? trimmed(is + 1, stop) : (part_t){stop, 0};
        if (is_word(key, "secure"))
            secure = true;
        else if (is_word(key, "httponly"))
            c.flags |= HIDDEN;
        else if (is_word(key, "samesite")) {
            c.flags &= ~(STRICT | ANYWHERE);
            c.flags |= is_word(v, "strict") ? STRICT : is_word(v, "none") ? ANYWHERE : 0;
        } else if (is_word(key, "path"))
            path = v;
        else if (is_word(key, "domain"))
            domain = v;
        else if (is_word(key, "max-age")) {
            const char *q = v.p, *last = v.p + v.n;
            bool minus = q < last && *q == '-';
            q += minus;
            int64_t age = 0;
            const char *first = q;
            for (; q < last && *q >= '0' && *q <= '9'; q++)
                age = age < 400 * DAY ? age * 10 + *q - '0' : age;
            if (q < last || q == first)
                continue;
            by_age = true;
            age = minus ? 0 : age;
            until = now + age;
            lasts = now || !age;
        } else if (is_word(key, "expires") && !by_age)
            lasts = cookie_date(v.p, v.p + v.n, &until) || lasts;
    }
    /* A device that does not know the time cannot tell when a cookie ends, except for a date long
     * past, which is how a site takes one back. Such a cookie goes when the browser closes. */
    bool over = lasts && until <= (now ? now : seconds(2026, 1, 1, 0));
    if (until > now + (int64_t)400 * DAY)
        until = now + (int64_t)400 * DAY;
    c.until = lasts && now && !over ? (uint32_t)until : 0;

    c.flags |= HOST_ONLY;
    part_t owner = host;
    bool named = domain.n > 0;
    if (named && *domain.p == '.')
        domain.p++, domain.n--;
    if (domain.n) {
        if (domain.n > host.n)
            return;
        owner = (part_t){host.p + host.n - domain.n, domain.n};
        for (size_t i = 0; i < owner.n; i++)
            if (lower((unsigned char)domain.p[i]) != owner.p[i])
                return;
        bool whole = owner.n == host.n;
        int kind = shared(owner);
        if (!whole && (owner.p[-1] != '.' || numeric(host) || kind == SHARED))
            return;
        if (kind == OWN && !numeric(host))
            c.flags &= ~HOST_ONLY;
        else
            owner = host;
    }
    bool rooted = path.n == 1 && *path.p == '/';
    if (!path.n || *path.p != '/') {
        path = path_of(url);
        while (path.n > 1 && path.p[path.n - 1] != '/')
            path.n--;
        path.n -= path.n > 1;
    }
    if (owner.n > 255 || path.n > 255 || (c.flags & ANYWHERE && !secure))
        return;
    if (is_word((part_t){name.p, name.n < 9 ? name.n : 9}, "__secure-") && !secure)
        return;
    if (is_word((part_t){name.p, name.n < 7 ? name.n : 7}, "__host-") &&
        (!secure || named || !rooted))
        return;
    c.host = (uint8_t)owner.n;
    c.path = (uint8_t)path.n;
    c.name = (uint8_t)name.n;
    c.value = (uint16_t)value.n;
    const part_t text[4] = {owner, path, name, value};
    size_t key = owner.n + path.n + name.n;
    int place = j->used;
    for (int at = 0; at < j->used; at += crumb(j, at).size) {
        crumb_t o = crumb(j, at);
        const char *t = j->bytes + at + sizeof o;
        if (o.host != c.host || o.path != c.path || o.name != c.name ||
            (o.flags ^ c.flags) & (HOST_ONLY | KEEPS) || memcmp(t, owner.p, owner.n) ||
            memcmp(t + owner.n, path.p, path.n) || memcmp(t + owner.n + path.n, name.p, name.n))
            continue;
        jar_cut(j, at);
        place = at; /* It stays as old as it was. */
        break;
    }
    if (over)
        return;
    jar_room(j, &place, (sizeof c + key + value.n + 3) & ~(size_t)3, site_of(owner), now);
    jar_add(j, place, c, text);
}

/* All values of an answer, each ended by \n, as OS_HTTP_COOKIES gives them. */
static void jar_answer(jar_t *j, const char *url, const char *lines, size_t size)
{
    const char *end = lines + size;
    uint32_t now = utc();
    for (int i = 0; i < 64 && lines < end; i++) {
        const char *stop = scan_byte(lines, end, '\n');
        jar_take(j, url, lines, stop, now);
        lines = stop + 1;
    }
}

/* What goes back to `url`: "a=b; c=d", longer paths first. `foreign` when another site led there,
 * and then only what its owner allows. A cookie that no longer fits is left out whole. */
static size_t jar_line(const jar_t *j, char *out, size_t room, const char *url, bool foreign,
                       bool post)
{
    part_t host = host_of(url), path = path_of(url);
    uint32_t now = utc();
    size_t n = 0;
    for (int longest = 256, next; longest; longest = next) {
        next = 0;
        for (int at = 0; at < j->used; at += crumb(j, at).size) {
            crumb_t c = crumb(j, at);
            const char *t = j->bytes + at + sizeof c, *to = host.p + host.n - c.host;
            if (c.flags & KEEPS || c.path > longest || (c.until && now && c.until <= now))
                continue;
            if (c.path < longest) {
                next = c.path > next ? c.path : next;
                continue;
            }
            if (c.host > host.n || memcmp(t, to, c.host) ||
                (c.host < host.n && (c.flags & HOST_ONLY || to[-1] != '.')))
                continue;
            const char *way = t + c.host, *pair = way + c.path;
            if (c.path > path.n || memcmp(way, path.p, c.path) ||
                (c.path < path.n && way[c.path - 1] != '/' && path.p[c.path] != '/'))
                continue;
            if (foreign && (c.flags & STRICT || (post && !(c.flags & ANYWHERE))))
                continue;
            size_t more = c.name + 1u + c.value + (n ? 2 : 0);
            if (n + more >= room)
                continue;
            if (n) {
                out[n++] = ';';
                out[n++] = ' ';
            }
            memcpy(out + n, pair, c.name);
            n += c.name;
            out[n++] = '=';
            memcpy(out + n, pair + c.name, c.value);
            n += c.value;
        }
    }
    out[n] = 0;
    return n;
}

static int jar_count(const jar_t *j, part_t site)
{
    int n = 0;
    for (int at = 0; at < j->used; at += crumb(j, at).size)
        n += !(crumb(j, at).flags & KEEPS) && same_part(site_of(crumb_host(j, at)), site);
    return n;
}

static void jar_forget(jar_t *j, part_t site)
{
    for (int at = 0; at < j->used;)
        if (same_part(site_of(crumb_host(j, at)), site))
            jar_cut(j, at);
        else
            at += crumb(j, at).size;
}

static void jar_keep(jar_t *j, part_t site, bool keep)
{
    for (int at = 0; at < j->used; at += crumb(j, at).size)
        if (crumb(j, at).flags & KEEPS && same_part(crumb_host(j, at), site)) {
            if (!keep)
                jar_cut(j, at);
            return;
        }
    int place = 0;
    size_t size = (sizeof(crumb_t) + site.n + 3) & ~(size_t)3;
    if (!keep || site.n > 255)
        return;
    jar_room(j, &place, size, site, utc());
    jar_add(j, 0, (crumb_t){.flags = KEEPS, .host = (uint8_t)site.n},
            (const part_t[4]){site, {"", 0}, {"", 0}, {"", 0}});
}

/* ---- Between two starts of the browser ---- */

/* The value of os_save: a version, then the records of sites that are kept. Returns its size, 0
 * when no site is. Those that scripts of a page may not see come first, because a sign-in is one.
 */
static size_t jar_pack(const jar_t *j, char out[JAR_SAVED])
{
    size_t n = 1;
    uint32_t now = utc();
    out[0] = 1;
    for (int turn = 0; turn < 3; turn++)
        for (int at = 0; at < j->used; at += crumb(j, at).size) {
            crumb_t c = crumb(j, at);
            int due = c.flags & KEEPS ? 0 : c.flags & HIDDEN ? 1 : 2;
            if (due != turn || n + c.size > JAR_SAVED || (c.until && c.until <= now) ||
                !jar_keeps(j, site_of(crumb_host(j, at))))
                continue;
            /* One that would go with the browser lasts a month when its site is kept. */
            if (turn && !c.until && now)
                c.until = now + 30 * DAY;
            memcpy(out + n, j->bytes + at, c.size);
            memcpy(out + n, &c, sizeof c);
            n += c.size;
        }
    return n > 1 ? n : 0;
}

/* Saved values are as untrusted as the network: another version may have written them. */
static bool jar_unpack(jar_t *j, const char *in, size_t size)
{
    *j = (jar_t){0};
    if (size < 1 || size > JAR_SAVED || in[0] != 1)
        return false;
    memcpy(j->bytes, in + 1, size - 1);
    for (size_t at = 0; at < size - 1; at += crumb(j, (int)at).size) {
        crumb_t c;
        size_t left = size - 1 - at;
        bool good = left >= sizeof c;
        if (good)
            memcpy(&c, j->bytes + at, sizeof c);
        size_t text = good ? (size_t)c.host + c.path + c.name + c.value : 0;
        good =
            good && c.size <= left && c.size == ((sizeof c + text + 3) & ~(size_t)3) && c.host &&
            (c.flags & KEEPS ? text == c.host : c.path && c.name && c.name + c.value <= CRUMB_MOST);
        for (size_t i = 0; good && i < text; i++) {
            unsigned char b = (unsigned char)j->bytes[at + sizeof c + i];
            good = b >= ' ' && b != 127 && b != ';';
        }
        if (!good) {
            erase(j, sizeof *j);
            return false;
        }
    }
    j->used = (uint16_t)(size - 1);
    return true;
}
#pragma GCC pop_options
