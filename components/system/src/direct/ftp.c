#include "direct.h"
#include <stdarg.h>

int read_line(stream_t *c, char *line, size_t cap)
{
    size_t n = 0;
    char ch;
    while (n + 1 < cap) {
        int r = stream_read(c, &ch, 1);
        if (r <= 0)
            return !n && !r ? -2 : -1;
        if (!ch)
            return -1;
        if (ch == '\n') {
            line[n] = 0;
            return (int)n;
        }
        if (ch != '\r')
            line[n++] = ch;
    }
    return -1;
}
bool command(stream_t *c, const char *fmt, ...)
{
    char buf[1344];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf - 2, fmt, ap);
    va_end(ap);
    bool ok = n > 0 && n < (int)sizeof buf - 2 && !strpbrk(buf, "\r\n");
    if (ok) {
        buf[n++] = '\r';
        buf[n++] = '\n';
        ok = stream_write(c, buf, n);
    }
    erase_bytes(buf, sizeof buf);
    return ok;
}
int server_code(stream_t *c, char *line, size_t cap)
{
    if (read_line(c, line, cap) < 3 || strspn(line, "0123456789") != 3)
        return -1;
    char code[4] = {0};
    memcpy(code, line, 3);
    if (line[3] == '-') {
        do {
            if (read_line(c, line, cap) < 0)
                return -1;
        } while (strncmp(code, line, 3) || line[3] != ' ');
    }
    return number(code, 999);
}
static bool safe_path(const char *s, bool file)
{
    if (!s || (!*s && file) || strlen(s) > 390 || strpbrk(s, "\\:*?\"<>|\t\r\n"))
        return false;
    while (*s) {
        size_t n = strcspn(s, "/");
        if (!n || n > 128 || s[n - 1] == '.' || s[n - 1] == ' ' || s[0] == '.')
            return false;
        for (size_t i = 0; i < n; i++)
            if ((unsigned char)s[i] < 32)
                return false;
        if (!s[n])
            break;
        if (file && n && s[n] == '/' && !s[n + 1])
            return false;
        s += n + 1;
    }
    return true;
}
static bool entries(direct_t *d, stream_t *data)
{
    char line[768];
    int count = 0;
    for (;;) {
        int n = read_line(data, line, sizeof line);
        if (n < 0)
            return n == -2;
        char *name = line, *facts = strsep(&name, " ");
        if (count >= 40 || !name || strchr(name, '/') || !safe_path(name, true))
            continue;
        char *type = NULL, *size = "0", *part;
        while ((part = strsep(&facts, ";"))) {
            if (!strncasecmp(part, "type=", 5))
                type = part + 5;
            if (!strncasecmp(part, "size=", 5))
                size = part + 5;
        }
        if (!type || (strcasecmp(type, "dir") && strcasecmp(type, "file")) || !*size ||
            size[strspn(size, "0123456789")])
            continue;
        if (put(d, "%s\t%s\t%s\n", name, !strcasecmp(type, "dir") ? "dir" : "file", size))
            count++;
    }
}
static int exchange(direct_t *d, stream_t *c, const char *path, int size)
{
    char line[768];
#define CODE() server_code(c, line, sizeof line)
    if (CODE() != 220)
        return OS_FAILED_REQUEST;
    if (!flag(d, "implicit") && (!command(c, "AUTH TLS") || CODE() != 234 || !stream_secure(c)))
        return OS_DENIED;
    if (!command(c, "USER %s", field(d, "user")))
        return OS_FAILED_REQUEST;
    int login = CODE();
    if (login == 331 && command(c, "PASS %s", field(d, "password")))
        login = CODE();
    if (login != 230)
        return OS_DENIED;
    if (!command(c, "PBSZ 0") || CODE() != 200 || !command(c, "PROT P") || CODE() != 200 ||
        !command(c, "TYPE I") || CODE() != 200)
        return OS_FAILED_REQUEST;
    bool list = op(d, "list"), upload = op(d, "put");
    const char *root = field(d, "root");
    if (!command(c, "CWD %s", *root ? root : "/") || CODE() != 250)
        return OS_CHANGED;
    const char *name = strrchr(path, '/');
    int dir = list ? (int)strlen(path) : name ? (int)(name - path) : 0;
    if (dir && (!command(c, "CWD %.*s", dir, path) || CODE() != 250))
        return OS_CHANGED;
    name = name ? name + 1 : path;
    if (!list) {
        if (!command(c, "SIZE %s", name))
            return OS_FAILED_REQUEST;
        int r = CODE();
        if (upload ? r != 550 : r != 213 || number(line + 4, 16777216) != size)
            return OS_CHANGED;
    }
    if (!command(c, "EPSV") || CODE() != 229)
        return OS_FAILED_REQUEST;
    char *port = strstr(line, "(|||");
    if (!port)
        return OS_FAILED_REQUEST;
    port += 4;
    char *end = strchr(port, '|');
    if (!end)
        return OS_FAILED_REQUEST;
    *end = 0;
    int p = number(port, 65535);
    if (p < 1024)
        return OS_DENIED;
    stream_t *data = stream_open(field(d, "host"), p, false);
    if (!data)
        return OS_FAILED_REQUEST;
    char temp[48];
    snprintf(temp, sizeof temp, ".sumi-%08x.part", (unsigned)transfer_nonce());
    int r = OS_FAILED_REQUEST;
    transfer_t *file = list ? NULL : file_start(name, upload, size);
    if (!list && !file) {
        stream_close(data);
        return OS_CHANGED;
    }
    bool sent = list     ? command(c, "MLSD")
                : upload ? command(c, "STOR %s", temp)
                         : command(c, "RETR %s", name);
    int status = sent ? CODE() : 0;
    bool begun = status == 125 || status == 150;
    bool ok = begun && stream_secure(data);
    if (ok && list)
        ok = entries(d, data);
    if (ok && !list) {
        unsigned char buf[2048];
        while (ok && size) {
            int n = size > (int)sizeof buf ? (int)sizeof buf : size;
            if (upload)
                ok = file_piece(file, buf, n) && stream_write(data, buf, n);
            else {
                n = stream_read(data, buf, n);
                ok = n > 0 && file_piece(file, buf, n);
            }
            if (ok)
                size -= n;
        }
        if (ok && !upload)
            ok = stream_read(data, buf, 1) == 0;
    }
    stream_close(data);
    if (ok) {
        int result = CODE();
        ok = result == 226 || result == 250;
    }
    if (file)
        ok = file_end(file, ok);
    if (upload) {
        if (ok)
            ok = command(c, "SIZE %s", name) && CODE() == 550 && command(c, "RNFR %s", temp) &&
                 CODE() == 350 && command(c, "RNTO %s", name) && CODE() == 250;
        if (!ok && begun)
            command(c, "DELE %s", temp);
    }
    if (ok)
        r = 0;
    return r;
#undef CODE
}
int ftp_request(direct_t *d)
{
    bool list = op(d, "list");
    if (!list && !op(d, "get") && !(op(d, "put") && flag(d, "upload")))
        return OS_DENIED;
    char *rest = d->input, *path = strsep(&rest, "\n");
    int n = list ? 0 : number(rest, 16777216);
    if (n < 0 || (list && rest) || !safe_path(path, !list))
        return OS_DENIED;
    bool implicit = flag(d, "implicit");
    int port = *field(d, "port") ? number(field(d, "port"), 65535) : implicit ? 990 : 21;
    stream_t *c = stream_open(field(d, "host"), port, implicit);
    if (!c)
        return OS_FAILED_REQUEST;
    int r = exchange(d, c, path, n);
    stream_close(c);
    return r;
}
