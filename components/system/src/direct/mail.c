/* IMAPS and implicit TLS SMTP. Fetch only the envelope for the inbox and
 * a bounded MIME prefix when opening a message. Never download attachments. */
#include "direct.h"
#include <ctype.h>
enum { PREFIX = 12288, HEADER = 3072 };
/* A copy of the FETCH line, and a buffer for bytes past the cap. They live
 * in the message block, not on the stack, which the MIME recursion already
 * deepens. */
enum { META = 1024, SKIP = 256 };
static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static const char *find_ci(const char *s, const char *pattern)
{
    size_t n = strlen(pattern);
    for (; *s; s++)
        if (!strncasecmp(s, pattern, n))
            return s;
    return NULL;
}
static void encode(char *dst, const char *s, size_t n)
{
    const unsigned char *p = (const unsigned char *)s;
    while (n) {
        unsigned x = p[0] << 16;
        if (n > 1)
            x |= p[1] << 8;
        if (n > 2)
            x |= p[2];
        *dst++ = alphabet[x >> 18];
        *dst++ = alphabet[x >> 12 & 63];
        *dst++ = n > 1 ? alphabet[x >> 6 & 63] : '=';
        *dst++ = n > 2 ? alphabet[x & 63] : '=';
        if (n <= 3)
            break;
        n -= 3;
        p += 3;
    }
    *dst = 0;
}
static void decode(char *s, bool b64, bool header)
{
    char *to = s;
    unsigned bits = 0, value = 0;
    for (char *p = s; *p; p++) {
        if (b64) {
            const char *digit = strchr(alphabet, *p);
            if (*p == '=')
                break;
            if (!digit)
                continue;
            value = (value << 6) | (unsigned)(digit - alphabet);
            bits += 6;
            if (bits >= 8) {
                bits -= 8;
                *to++ = (char)(value >> bits);
            }
        } else if (*p == '=' && p[1] == '\r' && p[2] == '\n')
            p += 2;
        else if (*p == '=' && p[1] == '\n')
            p++;
        else if (*p == '=' && isxdigit((unsigned char)p[1]) && isxdigit((unsigned char)p[2])) {
            char hex[3] = {p[1], p[2], 0};
            *to++ = (char)strtol(hex, NULL, 16);
            p += 2;
        } else
            *to++ = header && *p == '_' ? ' ' : *p;
    }
    *to = 0;
}
static void words(char *s)
{
    char *p = s;
    while ((p = strstr(p, "=?"))) {
        char *type = strchr(p + 2, '?');
        if (!type || !type[1] || type[2] != '?')
            break;
        char *end = strstr(type + 3, "?=");
        if (!end)
            break;
        *end = 0;
        decode(type + 3, tolower((unsigned char)type[1]) == 'b', true);
        size_t n = strlen(type + 3);
        memmove(p, type + 3, n);
        p += n;
        memmove(p, end + 2, strlen(end + 2) + 1);
    }
}
static void header(const char *s, const char *key, char *out, size_t cap)
{
    size_t n = strlen(key);
    out[0] = 0;
    while (*s && *s != '\r' && *s != '\n') {
        if (!strncasecmp(s, key, n) && s[n] == ':') {
            s += n + 1;
            while (*s == ' ' || *s == '\t')
                s++;
            size_t k = 0;
            while (*s && k + 1 < cap) {
                if (*s == '\n' && s[1] != ' ' && s[1] != '\t')
                    break;
                if (*s != '\r' && *s != '\n')
                    out[k++] = *s;
                s++;
            }
            out[k] = 0;
            words(out);
            clip(out, cap, out, false);
            return;
        }
        s = strchr(s, '\n');
        if (!s)
            return;
        s++;
    }
}
static void address(char *s, char *to, size_t cap)
{
    char *p = strchr(s, '<');
    if (p) {
        *p++ = 0;
        p[strcspn(p, ">")] = 0;
    } else
        p = s;
    clip(to, cap, p, false);
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '"'))
        s[--n] = 0;
    if (*s == '"')
        memmove(s, s + 1, strlen(s));
}
static void mime(char *s, direct_t *d, int depth)
{
    if (depth > 4 || d->used)
        return;
    char ct[240], enc[64], disp[64];
    header(s, "Content-Type", ct, sizeof ct);
    header(s, "Content-Transfer-Encoding", enc, sizeof enc);
    header(s, "Content-Disposition", disp, sizeof disp);
    if (!strncasecmp(disp, "attachment", 10))
        return;
    char *body = strstr(s, "\r\n\r\n");
    if (body)
        body += 4;
    else if ((body = strstr(s, "\n\n")))
        body += 2;
    else
        return;
    if (!strncasecmp(ct, "multipart/", 10)) {
        const char *key = find_ci(ct, "boundary=");
        if (!key)
            return;
        key += 9;
        while (*key == ' ' || *key == '"')
            key++;
        size_t n = strcspn(key, "\";\r\n");
        if (!n || n > 88)
            return;
        char marker[96];
        snprintf(marker, sizeof marker, "--%.*s", (int)n, key);
        char *p = strstr(body, marker);
        while (p && !d->used) {
            p += n + 2;
            if (!strncmp(p, "--", 2))
                break;
            while (*p == '\r' || *p == '\n')
                p++;
            char *next = strstr(p, marker);
            if (next)
                *next = 0;
            mime(p, d, depth + 1);
            p = next;
        }
        return;
    }
    bool html = !strncasecmp(ct, "text/html", 9);
    if (*ct && !html && strncasecmp(ct, "text/plain", 10))
        return;
    if (!strcasecmp(enc, "base64"))
        decode(body, true, false);
    if (!strcasecmp(enc, "quoted-printable"))
        decode(body, false, false);
    if (html)
        plain_text(body);
    clip(d->out, d->limit + 1, body, true);
    d->used = strlen(d->out);
}
static bool digits(const char *s)
{
    return s && *s && strlen(s) <= 10 && !s[strspn(s, "0123456789")];
}
static bool quote(char *dst, size_t cap, const char *s)
{
    size_t n = 0;
    while (*s) {
        if (n + 2 >= cap || *s == '\r' || *s == '\n')
            return false;
        if (*s == '"' || *s == '\\')
            dst[n++] = '\\';
        dst[n++] = *s++;
    }
    dst[n] = 0;
    return true;
}
typedef struct {
    char line[1024], valid[12], message[196];
    int count;
} inbox_t;
_Static_assert(META >= sizeof ((inbox_t *)0)->line, "the FETCH copy holds a whole line");
static bool tagged(stream_t *c, inbox_t *box)
{
    char *s = box->line;
    while (read_line(c, s, sizeof box->line) >= 0) {
        if (!strncmp(s, "A ", 2))
            return !strncasecmp(s + 2, "OK", 2);
        const char *v = find_ci(s, "[UIDVALIDITY ");
        if (v) {
            v += 13;
            size_t n = strspn(v, "0123456789");
            if (n && n <= 10) {
                memcpy(box->valid, v, n);
                box->valid[n] = 0;
            }
        }
        if (!strncmp(s, "* ", 2) && find_ci(s, " EXISTS"))
            box->count = (int)strtol(s + 2, NULL, 10);
    }
    return false;
}
/* FETCH can put UID and FLAGS on either side of the header literal. */
static const char *attribute(const char *before, const char *after, const char *name)
{
    const char *match = find_ci(before, name);
    return match ? match : find_ci(after, name);
}
static void envelope(direct_t *d, const char *data, const char *before, const char *after,
                     const char *valid)
{
    const char *uid = attribute(before, after, "UID ");
    if (!uid)
        return;
    uid += 4;
    int key = (int)strspn(uid, "0123456789");
    if (key < 1 || key > 10)
        return;
    char from[180], addr[120], reply[180], subject[156], date[64];
    header(data, "From", from, sizeof from);
    address(from, addr, sizeof addr);
    header(data, "Reply-To", reply, sizeof reply);
    if (*reply)
        address(reply, addr, sizeof addr);
    header(data, "Subject", subject, sizeof subject);
    header(data, "Date", date, sizeof date);
    char *time = strchr(date, ':');
    if (time && time - date >= 2 && strlen(time) >= 3) {
        time -= 2;
        time[5] = 0;
    } else
        time = "";
    clip(from, 76, from, false);
    size_t was = d->used;
    if (put(d, "%s\t%s\t%s\t%s%s\t%s\t%s:%.*s\n", *from ? from : addr, subject, time,
            attribute(before, after, "\\Seen") ? "" : "u",
            attribute(before, after, "\\Flagged") ? "*" : "", addr, valid, key, uid)) {
        /* FETCH normally runs oldest first. Reverse complete records only. */
        size_t n = d->used - was;
        char row[512];
        if (n <= sizeof row) {
            memcpy(row, d->out + was, n);
            memmove(d->out + n, d->out, was);
            memcpy(d->out, row, n);
        }
    }
}
static int literals(stream_t *c, inbox_t *box, direct_t *d, bool list, bool reply)
{
    size_t cap = list || reply ? HEADER : PREFIX;
    char *data = malloc(cap + 1 + META + SKIP);
    if (!data)
        return OS_FAILED_REQUEST;
    char *meta = data + cap + 1, *skip = meta + META;
    int r = OS_FAILED_REQUEST;
    bool found = false;
    char *s = box->line;
    while (read_line(c, s, sizeof box->line) >= 0) {
        if (!strncmp(s, "A ", 2)) {
            if (!strncasecmp(s + 2, "OK", 2))
                r = list || found ? 0 : OS_CHANGED;
            break;
        }
        char *start = strrchr(s, '{');
        if (!start || !find_ci(s, " FETCH "))
            continue;
        char *end = strchr(++start, '}');
        if (!end)
            break;
        *end = 0;
        int n = number(start, 131072);
        if (n < 0)
            break;
        if (list)
            clip(meta, META, s, false);
        int kept = 0;
        while (n) {
            size_t left = cap - kept;
            size_t want = left ? left : SKIP;
            int k = stream_read(c, left ? data + kept : skip, want > (size_t)n ? (size_t)n : want);
            if (k <= 0)
                goto done;
            if (left)
                kept += k;
            n -= k;
        }
        data[kept] = 0;
        if (read_line(c, s, sizeof box->line) < 0)
            break;
        found = true;
        if (list)
            envelope(d, data, meta, s, box->valid);
        else if (reply)
            header(data, "Message-ID", box->message, sizeof box->message);
        else
            mime(data, d, 0);
    }
done:
    erase_bytes(data, cap + 1 + META + SKIP);
    free(data);
    return r;
}

static int imap(stream_t *c, direct_t *d, inbox_t *box, char *uid, bool reply)
{
    char user[250], pass[530];
    if (read_line(c, box->line, sizeof box->line) < 0 || strncasecmp(box->line, "* OK", 4))
        return OS_FAILED_REQUEST;
    if (!quote(user, sizeof user, field(d, "user")) ||
        !quote(pass, sizeof pass, field(d, "password")))
        return OS_DENIED;
    bool login = command(c, "A LOGIN \"%s\" \"%s\"", user, pass);
    erase_bytes(pass, sizeof pass);
    if (!login || !tagged(c, box))
        return OS_DENIED;
    if (!command(c, "A SELECT INBOX") || !tagged(c, box) || !*box->valid)
        return OS_FAILED_REQUEST;
    if (op(d, "list")) {
        if (!box->count)
            return 0;
        int start = box->count > 19 ? box->count - 19 : 1;
        if (!command(
                c, "A FETCH %d:* (UID FLAGS BODY.PEEK[HEADER.FIELDS (FROM REPLY-TO SUBJECT DATE)])",
                start))
            return OS_FAILED_REQUEST;
        return literals(c, box, d, true, false);
    }
    char *value = uid, *full = strsep(&value, "\t"), *key = full, *v = strsep(&key, ":");
    if (!digits(key) || !eq(v, box->valid))
        return OS_CHANGED;
    if (op(d, "star")) {
        if (!eq(value, "1") && !eq(value, "0"))
            return OS_DENIED;
        return command(c, "A UID STORE %s %cFLAGS.SILENT (\\Flagged)", key,
                       *value == '1' ? '+' : '-') &&
                       tagged(c, box)
                   ? 0
                   : OS_FAILED_REQUEST;
    }
    if (!command(c, "A UID FETCH %s (UID %s)", key,
                 reply ? "BODY.PEEK[HEADER.FIELDS (MESSAGE-ID)]" : "BODY[]<0.12288>"))
        return OS_FAILED_REQUEST;
    return literals(c, box, d, false, reply);
}
static bool email(const char *s)
{
    if (!s || strlen(s) > 160 || strpbrk(s, " <>()[],;:\\\"\t\r\n"))
        return false;
    const char *at = strchr(s, '@');
    return at && at != s && at[1] && !strchr(at + 1, '@');
}
static int smtp(stream_t *c, direct_t *d, inbox_t *box, const char *to, const char *subject,
                const char *body)
{
    char user[168], pass[350], text[512];
    const char *sender = *field(d, "from") ? field(d, "from") : field(d, "user");
    if (!email(sender))
        return OS_DENIED;
    encode(user, field(d, "user"), strlen(field(d, "user")));
    encode(pass, field(d, "password"), strlen(field(d, "password")));
#define CODE() server_code(c, box->line, sizeof box->line)
    bool auth = CODE() == 220 && command(c, "EHLO sumios.local") && CODE() == 250 &&
                command(c, "AUTH LOGIN") && CODE() == 334 && command(c, "%s", user) &&
                CODE() == 334 && command(c, "%s", pass) && CODE() == 235;
    erase_bytes(pass, sizeof pass);
    if (!auth)
        return OS_DENIED;
    if (!command(c, "MAIL FROM:<%s>", sender) || CODE() != 250 || !command(c, "RCPT TO:<%s>", to))
        return OS_FAILED_REQUEST;
    int rc = CODE();
    if ((rc != 250 && rc != 251) || !command(c, "DATA") || CODE() != 354 ||
        !command(c, "From: %s", sender) || !command(c, "To: %s", to))
        return OS_FAILED_REQUEST;
    if (box->message[0] == '<' && strchr(box->message, '>') && !strpbrk(box->message, "\r\n \t") &&
        !command(c, "In-Reply-To: %s", box->message))
        return OS_FAILED_REQUEST;
    bool first = true;
    do {
        size_t n = strlen(subject);
        if (n > 42) {
            n = 42;
            while (n && ((unsigned char)subject[n] & 192) == 128)
                n--;
        }
        if (!n && *subject)
            return OS_DENIED;
        encode(text, subject, n);
        if (!command(c, "%s =?UTF-8?B?%s?=", first ? "Subject:" : "", text))
            return OS_FAILED_REQUEST;
        first = false;
        subject += n;
    } while (*subject);
    if (!command(c, "MIME-Version: 1.0") ||
        !command(c, "Content-Type: text/plain; charset=UTF-8") ||
        !command(c, "Content-Transfer-Encoding: base64") || !stream_write(c, "\r\n", 2))
        return OS_FAILED_REQUEST;
    while (*body) {
        size_t n = strlen(body);
        if (n > 57)
            n = 57;
        encode(text, body, n);
        if (!command(c, "%s", text))
            return OS_FAILED_REQUEST;
        body += n;
    }
    return command(c, ".") && CODE() == 250 ? 0 : OS_FAILED_REQUEST;
#undef CODE
}
int mail_request(direct_t *d)
{
    bool send = op(d, "send");
    if (!op(d, "list") && !op(d, "read") && !op(d, "star") && !(send && flag(d, "send")))
        return OS_DENIED;
    char *body = d->input, *uid = body, *to = NULL, *subject = NULL;
    if (send) {
        uid = strsep(&body, "\n");
        to = strsep(&uid, "\t");
        subject = strsep(&uid, "\t");
        if (!uid || !body || !*body || !email(to) || !subject || strlen(subject) > 300 ||
            strpbrk(subject, "\t\r"))
            return OS_DENIED;
    }
    inbox_t box = {0};
    if (!send || *uid) {
        stream_t *c = stream_open(field(d, "host"), 993, true);
        if (!c)
            return OS_FAILED_REQUEST;
        int r = imap(c, d, &box, uid, send);
        stream_close(c);
        if (r || !send)
            return r;
    }
    stream_t *c = stream_open(field(d, "smtp"), 465, true);
    if (!c)
        return OS_FAILED_REQUEST;
    int r = smtp(c, d, &box, to, subject, body);
    stream_close(c);
    return r;
}
