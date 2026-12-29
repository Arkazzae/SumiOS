#include "direct.h"
#include <limits.h>
#include <stdarg.h>

void erase_bytes(void *memory, size_t count)
{
    volatile unsigned char *p = memory;
    while (count--)
        *p++ = 0;
}

bool direct_app(const char *s)
{
    return eq(s, "mail") || eq(s, "github") || eq(s, "nami") || eq(s, "news") || eq(s, "docker") ||
           eq(s, "ftp") || eq(s, "ssh");
}
int number(const char *s, int max)
{
    if (!s || !*s)
        return -1;
    int n = 0;
    for (; *s; s++) {
        unsigned v = (unsigned)(*s - '0');
        if (v > 9 || v > (unsigned)max || n > (max - (int)v) / 10)
            return -1;
        n = n * 10 + (int)v;
    }
    return n;
}
bool put(direct_t *d, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(d->out + d->used, d->limit - d->used + 1, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n > d->limit - d->used) {
        d->out[d->used] = 0;
        return false;
    }
    d->used += n;
    return true;
}

/* Keep complete UTF-8 characters, never let a remote field inject a record. */
void clip(char *to, size_t cap, const char *src, bool multiline)
{
    size_t n = 0;
    const unsigned char *p = (const unsigned char *)src;
    while (*p && n + 1 < cap) {
        unsigned c = *p, len = c < 128    ? 1
                               : c < 194  ? 0
                               : c < 224  ? 2
                               : c < 240  ? 3
                               : c <= 244 ? 4
                                          : 0;
        for (unsigned k = 1; k < len; k++)
            if ((p[k] & 192) != 128)
                len = 0;
        if ((len == 3 && ((c == 224 && p[1] < 160) || (c == 237 && p[1] >= 160))) ||
            (len == 4 && ((c == 240 && p[1] < 144) || (c == 244 && p[1] >= 144))))
            len = 0;
        if (!len) {
            to[n++] = '?';
            p++;
            continue;
        }
        if (n + len >= cap)
            break;
        if (c < 32 || c == 127) {
            if (c != '\r')
                to[n++] = (multiline && c == '\n') ? '\n' : ' ';
            p++;
            continue;
        }
        for (unsigned k = 0; k < len; k++)
            to[n++] = (char)*p++;
    }
    to[n] = 0;
}
const char *get_field(const profile_t *p, const char *name)
{
    for (unsigned i = 0; p && i < p->count; i++)
        if (eq(p->key[i], name))
            return p->value[i];
    return "";
}
static bool host(const char *s)
{
    return *s && strlen(s) <= 128 &&
           !s[strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.")];
}
static bool https_url(const char *s)
{
    if (strncmp(s, "https://", 8) || strlen(s) > 320 || strpbrk(s, "@#\\ "))
        return false;
    char authority[144];
    size_t n = strcspn(s + 8, "/?");
    if (n >= sizeof authority)
        return false;
    memcpy(authority, s + 8, n);
    authority[n] = 0;
    char *port = strchr(authority, ':');
    if (port) {
        *port++ = 0;
        if (number(port, 65535) < 1)
            return false;
    }
    return host(authority);
}
/* A login key by its number on the card and the end of its public half in
 * base64, such as "3 IK4h...". The device reads the rest (ssh/key.h). */
static bool key_name(const char *s)
{
    size_t digits = strspn(s, "0123456789");
    return digits >= 1 && digits <= 2 && *s != '0' && s[digits] == ' ' && strlen(s + digits + 1) == 43 &&
           strspn(s + digits + 1, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/") == 43;
}
/* The first field that the service cannot use, or NULL. The form on the
 * device goes back to it. */
const char *direct_fault(const char *id, const profile_t *p)
{
    const char *name = get_field(p, "name"), *user = get_field(p, "user"),
               *secret = get_field(p, "password"), *url = get_field(p, "url"),
               *port = get_field(p, "port");
    if (!*name || strlen(name) > 48)
        return "name";
    if (strlen(user) > 120)
        return "user";
    if (strlen(secret) > 256)
        return "password";
    if (*port && number(port, 65535) < 1)
        return "port";
    if (eq(id, "github")) {
        char repo[104];
        const char *path = get_field(p, "repo");
        if (strlen(get_field(p, "token")) > 256)
            return "token";
        if (strlen(path) >= sizeof repo)
            return "repo";
        strcpy(repo, path);
        char *rest = repo, *owner = strsep(&rest, "/");
        bool good =
            host(owner) && rest && *rest &&
            !rest[strspn(rest,
                         "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._")] &&
            !eq(rest, ".") && !eq(rest, "..") && !eq(owner, ".") && !eq(owner, "..");
        return good ? NULL : "repo";
    }
    if (eq(id, "news"))
        return https_url(url) ? NULL : "url";
    if (eq(id, "nami") && (!https_url(url) || strchr(url, '?')))
        return "url";
    if (!eq(id, "nami") && !host(get_field(p, "host")))
        return "host";
    if (eq(id, "docker"))
        return NULL;
    if (!*user)
        return "user";
    const char *key = eq(id, "ssh") ? get_field(p, "key") : "";
    if (*key && !key_name(key))
        return "key";
    if (!*secret && !*key)
        return "password";
    if (eq(id, "ssh")) {
        const char *pin = get_field(p, "pin");
        return !strncmp(pin, "SHA256:", 7) && strlen(pin) == 50 ? NULL : "pin";
    }
    if (eq(id, "mail"))
        return !eq(get_field(p, "send"), "1") || host(get_field(p, "smtp")) ? NULL : "smtp";
    return strlen(get_field(p, "root")) <= 150 ? NULL : "root";
}
static bool valid(const char *id, const profile_t *p)
{
    return !direct_fault(id, p);
}

static bool known_key(const char *key)
{
    static const char *const keys[] = {"name",    "host", "user",   "password", "from",    "smtp",
                                       "send",    "url",  "token",  "repo",     "actions", "port",
                                       "control", "root", "upload", "implicit", "pin",
                                       "key"};
    for (size_t i = 0; i < sizeof keys / sizeof *keys; i++)
        if (eq(key, keys[i]))
            return true;
    return false;
}

static int parse(const char *id, char *ini, profile_t *profiles, bool editing)
{
    char *s;
    int count = 0;
    while ((s = strsep(&ini, "\n"))) {
        size_t n = strlen(s);
        if (n && s[n - 1] == '\r')
            s[--n] = 0;
        if (!n || s[0] == '#')
            continue;
        for (size_t i = 0; i < n; i++)
            if ((unsigned char)s[i] < 32 || s[i] == 127)
                return -1;
        if (eq(s, "[profile]")) {
            if (count == PROFILES || (count && eq(id, "mail")))
                return -1;
            count++;
            continue;
        }
        char *value = strchr(s, '=');
        if (!count || !value || value == s)
            return -1;
        *value++ = 0;
        if (!known_key(s) && !(editing && eq(s, "keep")))
            return -1;
        profile_t *p = &profiles[count - 1];
        if (p->count == ATTRS)
            return -1;
        for (unsigned i = 0; i < p->count; i++)
            if (eq(p->key[i], s))
                return -1;
        p->key[p->count] = s;
        p->value[p->count++] = value;
    }
    for (int i = 0; i < count; i++)
        if (!editing && !valid(id, profiles + i))
            return -1;
    return count;
}
int direct_profiles(const char *id, char *ini, profile_t profiles[PROFILES])
{
    memset(profiles, 0, PROFILES * sizeof *profiles);
    return parse(id, ini, profiles, false);
}
/* Reuse credentials only for the existing destination and identity. The
 * browser names the old profile by index and never receives a reusable value. */
static bool same_account(const profile_t *a, const profile_t *b)
{
    const char *keys[] = {"host", "smtp", "user", "url", "port", "repo", "pin", "implicit", "from"};
    for (size_t i = 0; i < sizeof keys / sizeof *keys; i++) {
        const char *x = get_field(a, keys[i]), *y = get_field(b, keys[i]);
        if (eq(keys[i], "implicit")) {
            if (eq(x, "1") != eq(y, "1"))
                return false;
        } else if (!eq(x, y))
            return false;
    }
    return true;
}

static const char *ssh_port(const profile_t *p)
{
    const char *port = get_field(p, "port");
    return *port ? port : "22";
}

/* The pin says which server it is, and the client checks it before it sends
 * anything. So a new address is the same server, and so is a new pin at the
 * old address, after the server was installed again. */
static bool other_server(const profile_t *a, const profile_t *b)
{
    return !eq(get_field(a, "pin"), get_field(b, "pin")) &&
           (!eq(get_field(a, "host"), get_field(b, "host")) || !eq(ssh_port(a), ssh_port(b)));
}

/* Whether a login key would get to another server than it was made for, or
 * to two. Its number says which key it is. */
static bool key_moved(const profile_t *profiles, int i, const profile_t *old, int count)
{
    const char *key = get_field(profiles + i, "key");
    size_t number = strcspn(key, " ") + 1;
    if (!*key)
        return false;
    for (int j = 0; j < i; j++)
        if (!strncmp(get_field(profiles + j, "key"), key, number))
            return true;
    for (int j = 0; j < count; j++) {
        const char *was = get_field(old + j, "key");
        if (!strncmp(was, key, number))
            return !eq(was, key) || other_server(profiles + i, old + j);
    }
    return false;
}

static int save_profiles(direct_t *d, const profile_t *old, int count)
{
    if (strlen(d->input) >= CONFIG_BYTES)
        return OS_TOO_LARGE;
    bool empty = !*d->input;
    profile_t profiles[PROFILES] = {0};
    int n = parse(d->app, d->input, profiles, true);
    if (n < 0 || (!n && !empty))
        return OS_DENIED;
    char *ini = calloc(1, CONFIG_BYTES);
    if (!ini)
        return OS_FAILED_REQUEST;
    direct_t dest = {.out = ini, .limit = CONFIG_BYTES - 1};
    int result = OS_TOO_LARGE;
    for (int i = 0; i < n; i++) {
        profile_t *p = profiles + i;
        const char *retain = get_field(p, "keep");
        if (*retain) {
            int k = number(retain, PROFILES - 1);
            if (k < 0 || k >= count || !same_account(p, old + k)) {
                result = OS_CHANGED;
                goto end;
            }
            const char *secret = eq(d->app, "github") ? "token" : "password";
            for (unsigned j = 0; j < p->count; j++)
                if (eq(p->key[j], secret) && !p->value[j][0])
                    p->value[j] = (char *)get_field(old + k, secret);
        }
        if (!valid(d->app, p)) {
            result = OS_DENIED;
            goto end;
        }
        if (eq(d->app, "ssh") && key_moved(profiles, i, old, count)) {
            result = OS_CHANGED;
            goto end;
        }
        if (!put(&dest, "[profile]\n"))
            goto end;
        for (unsigned j = 0; j < p->count; j++) {
            if (!eq(p->key[j], "keep") && !put(&dest, "%s=%s\n", p->key[j], p->value[j]))
                goto end;
        }
    }
    result = profile_store(d->app, ini) ? 0 : OS_FAILED_REQUEST;
end:
    erase_bytes(ini, CONFIG_BYTES);
    free(ini);
    return result;
}

static int dispatch(direct_t *d, profile_t *p, int count)
{
    if (op(d, "settings") && d->portal) {
        for (int i = 0; i < count; i++) {
            if (!put(d, "[profile]\n"))
                return OS_TOO_LARGE;
            if ((*get_field(&p[i], "password") || *get_field(&p[i], "token")) &&
                !put(d, "stored=1\n"))
                return OS_TOO_LARGE;
            for (unsigned k = 0; k < p[i].count; k++) {
                const char *key = p[i].key[k];
                if (!eq(key, "password") && !eq(key, "token") &&
                    !put(d, "%s=%s\n", key, p[i].value[k]))
                    return OS_TOO_LARGE;
            }
        }
        return 0;
    }
    if (!count)
        return OS_UNCONFIGURED;
    bool nami = eq(d->app, "nami"), github = eq(d->app, "github");
    if (op(d, "hosts") || op(d, "servers")) {
        for (int i = 0; i < count; i++) {
            const char *label = github              ? get_field(p + i, "repo")
                                : nami              ? "Subsonic"
                                : eq(d->app, "ftp") ? "FTPS"
                                                    : get_field(p + i, "host");
            if (!put(d, "%s\t%.54s\n", get_field(p + i, "name"), label))
                return OS_TOO_LARGE;
        }
        return 0;
    }
    bool mail = eq(d->app, "mail"), news = eq(d->app, "news");
    if (!mail && !news) {
        char *idx = strsep(&d->input, nami || github ? "\t" : "\n");
        int i = number(idx, INT_MAX);
        if (i < 0 || (!github && i >= count))
            return OS_DENIED;
        d->index = i % count;
        if (!d->input)
            d->input = idx + strlen(idx);
    }
    d->profile = p + d->index;
    if (nami && d->portal &&
        (op(d, "pause") || op(d, "resume") || op(d, "stop") || op(d, "next") || op(d, "prev") ||
         op(d, "state")))
        return music_command(d->action, NULL, 0, 0, d);
    int r = network_ready();
    if (r < 0)
        return r;
    if (mail)
        return mail_request(d);
    if (news) {
        if (!op(d, "list"))
            return OS_DENIED;
        int ok = 0;
        for (int i = 0; i < count && !interrupted(); i++) {
            d->profile = p + i;
            size_t was = d->used;
            r = feed_request(d, 32 / count);
            if (r < 0)
                d->used = was;
            else
                ok++;
        }
        return ok ? 0 : r;
    }
    if (eq(d->app, "ftp"))
        return ftp_request(d);
    if (eq(d->app, "ssh"))
        return ssh_request(d);
    return api_request(d);
}

int direct_run(direct_t *d)
{
    if (!direct_app(d->app))
        return OS_DENIED;
    struct config {
        char ini[CONFIG_BYTES];
        profile_t p[PROFILES];
    } *c = calloc(1, sizeof *c);
    if (!c)
        return OS_FAILED_REQUEST;
    int result = OS_UNCONFIGURED;
    bool saving = op(d, "save") && d->portal;
    char file[20];
    snprintf(file, sizeof file, "%s.ini", d->app);
    if (profile_load(file, c->ini, sizeof c->ini) < 0)
        c->ini[0] = 0;
    int count = parse(d->app, c->ini, c->p, false);
    if (saving)
        result = save_profiles(d, c->p, count);
    else if (count >= 0)
        result = dispatch(d, c->p, count);
    erase_bytes(c, sizeof *c);
    free(c);
    d->profile = NULL;
    return result < 0 ? result : (int)d->used;
}
