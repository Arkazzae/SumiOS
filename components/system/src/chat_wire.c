#include "chat_wire.h"

#include <stdio.h>
#include <string.h>

#include "gfx/text.h"

static char *line(char **cursor, const char *key)
{
    char *start = *cursor;
    if (!start || strncmp(start, key, strlen(key)))
        return NULL;
    char *end = strchr(start, '\n');
    if (end) {
        *cursor = end + 1;
        if (end != start && end[-1] == '\r')
            --end;
        *end = 0;
    } else {
        *cursor = NULL;
    }
    start += strlen(key);
    for (char *p = start; *p; ++p)
        if (*p < 33 || *p > 126)
            return NULL;
    return start;
}

/* Only canonical decimal RFC 1918 IPv4 literals may use cleartext. No DNS,
 * alternative numeric notation, userinfo, encoded authority or redirects. */
static bool private_ip(const char *p, const char *end)
{
    unsigned octets[4] = {0};
    for (int i = 0; i < 4; ++i) {
        const char *start = p;
        while (p < end && *p >= '0' && *p <= '9') {
            octets[i] = octets[i] * 10 + (*p++ - '0');
            if (octets[i] > 255)
                return false;
        }
        if (p == start || (p - start > 1 && *start == '0'))
            return false;
        if (i < 3 && (p == end || *p++ != '.'))
            return false;
    }
    return p == end && (octets[0] == 10 || (octets[0] == 192 && octets[1] == 168) ||
                        (octets[0] == 172 && octets[1] >= 16 && octets[1] <= 31));
}

static bool endpoint(const char *url, bool ollama)
{
    bool local = ollama && !strncmp(url, "http://", 7);
    if (!local && strncmp(url, "https://", 8))
        return false;
    const char *host = url + (local ? 7 : 8);
    const char *p = host + strspn(host, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                        "0123456789.-");
    if (p == host || host[0] == '.' || p[-1] == '.' || (local && !private_ip(host, p)))
        return false;
    if (*p == ':') {
        unsigned port = 0;
        for (++p; *p >= '0' && *p <= '9'; ++p) {
            port = port * 10 + (*p - '0');
            if (port > 65535)
                return false;
        }
        if (!port)
            return false;
    }
    return *p == '/' && p[1] && !strpbrk(p, "?#@\\\"");
}

/* Cut out just this section before interpreting fields. An incomplete or
 * unknown section can never lend its key to a neighbouring one. */
static char *section(char *config, unsigned selected)
{
    static const char *const names[] = {"[ollama]", "[google]", "[openai]", "[anthropic]",
                                        "[custom]"};
    char *result = NULL;
    bool active = false;
    if (!strncmp(config, "url=", 4) && selected == OS_CHAT_CUSTOM)
        return config;
    for (char *p = config; p && *p;) {
        char *end = strchr(p, '\n');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        if (n && p[n - 1] == '\r')
            --n;
        if (*p == '[') {
            bool match = n == strlen(names[selected]) && !memcmp(p, names[selected], n);
            if (active)
                *p = 0;
            active = match;
            if (active) {
                if (result)
                    return NULL;
                result = end ? end + 1 : NULL;
            }
        }
        p = end ? end + 1 : NULL;
    }
    return result;
}

bool chat_profile(chat_profile_t *profile, unsigned selected, char *config)
{
    static const char *const urls[OS_CHAT_PROFILES] = {
        [OS_CHAT_GOOGLE] = "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions",
        [OS_CHAT_OPENAI] = "https://api.openai.com/v1/chat/completions",
        [OS_CHAT_ANTHROPIC] = "https://api.anthropic.com/v1/chat/completions",
    };
    memset(profile, 0, sizeof *profile);
    if (selected >= OS_CHAT_PROFILES || !config || strlen(config) >= CHAT_CONFIG)
        return false;
    config = section(config, selected);
    if (!config || strlen(config) >= 768)
        return false;
    const char *url = urls[selected] ? urls[selected] : line(&config, "url=");
    char *model = line(&config, "model=");
    char *key = config && !strncmp(config, "key=", 4) ? line(&config, "key=") : "";
    if (!url || !model || !*model || !key || (config && config[strspn(config, "\r\n")]) ||
        (urls[selected] && !*key) || (selected == OS_CHAT_OLLAMA && *key) ||
        !endpoint(url, selected == OS_CHAT_OLLAMA) || strlen(url) >= sizeof profile->settings.url ||
        strlen(model) >= sizeof profile->settings.model || strlen(key) >= 384 ||
        model[strspn(model, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:/_")])
        return false;
    strcpy(profile->settings.url, url);
    strcpy(profile->settings.model, model);
    profile->settings.key = *key != 0;
    if (*key) {
        strcpy(profile->authorization, "Bearer ");
        strcpy(profile->authorization + 7, key);
    }
    return true;
}

static bool utf8(const char *p, size_t n)
{
    const char *end = p + n;
    while (p < end) {
        const char *start = p;
        if (gfx_utf8(&p, end) == 0xfffd && p - start != 3)
            return false;
    }
    return true;
}

/* Model already validated. At worst each text byte doubles, plus role wrappers. */
bool chat_body(char out[CHAT_BODY], const char *model, const os_chat_message_t *messages,
               unsigned count)
{
    if (!messages || !count || count > OS_CHAT_MESSAGES || messages[count - 1].assistant)
        return false;
    _Static_assert(CHAT_BODY >= 2 * OS_CHAT_CONTEXT + 40 * OS_CHAT_MESSAGES + 200, "body");
    if (!model || strlen(model) >= sizeof ((os_chat_settings_t *)0)->model)
        return false;
    char *p = out + snprintf(out, CHAT_BODY, "{\"model\":\"%s\",\"stream\":true,\"messages\":[",
                             model);
    size_t left = OS_CHAT_CONTEXT;
    for (unsigned i = 0; i < count; ++i) {
        const char *s = messages[i].text;
        if (!s || !*s)
            return false;
        size_t n = strnlen(s, left + 1);
        if (n > left || !utf8(s, n))
            return false;
        left -= n;
        p += snprintf(p, CHAT_BODY - (size_t)(p - out), "%s{\"role\":\"%s\",\"content\":\"",
                      i ? "," : "", messages[i].assistant ? "assistant" : "user");
        for (; *s; ++s) {
            if (*s == '\n' || *s == '\r' || *s == '\t') {
                *p++ = '\\';
                *p++ = *s == '\n' ? 'n' : *s == '\r' ? 'r' : 't';
            } else {
                if ((unsigned char)*s < 32)
                    return false;
                if (*s == '"' || *s == '\\')
                    *p++ = '\\';
                *p++ = *s;
            }
        }
        *p++ = '"';
        *p++ = '}';
    }
    strcpy(p, "]}");
    return true;
}

static bool event(void *arg, const json_t *j, json_kind_t kind, const char *text, size_t n)
{
    chat_reader_t *r = arg;
    if (j->depth == 1 && !strcmp(json_key(j), "error"))
        return false;
    if (j->depth < 3 || (j->arrays & 7) != 2 || strcmp(j->key[1], "choices") || j->index[2])
        return true;
    if (j->depth == 3 && !strcmp(j->key[3], "finish_reason") && kind == JSON_STRING) {
        r->finished = !strcmp(text, "stop");
        return true;
    }
    if (j->depth != 4 || (j->arrays & 8) ||
        strcmp(j->key[3], r->plain ? "message" : "delta") || strcmp(j->key[4], "content") ||
        kind == JSON_NULL)
        return true;
    if (kind != JSON_STRING || !utf8(text, n))
        return false;
    if (n >= sizeof r->reply - r->used) {
        r->limit = true;
        return false;
    }
    memcpy(r->reply + r->used, text, n + 1);
    r->used += n;
    return true;
}

static void start(chat_reader_t *r)
{
    json_start(&r->json, event, r);
    r->json.value = r->value;
    r->json.capacity = sizeof r->value;
    r->object = true;
}

/* Chat Completions sends one JSON object per data line. Ignore comments and
 * SSE metadata. A broken or truncated stream must never look complete. */
static bool stream(chat_reader_t *r, char c)
{
    if (c == '\r' || c == '\n') {
        if (r->object && !json_end(&r->json))
            return false;
        if (r->data && !r->object) {
            if (r->at != 6 || memcmp(r->prefix, "[DONE]", 6))
                return false;
            r->done = true;
        }
        r->at = 0;
        r->object = r->data = false;
        return true;
    }
    if (!r->data) {
        if (r->at < 5)
            r->prefix[r->at++] = c;
        if (r->at == 5 && !memcmp(r->prefix, "data:", 5)) {
            r->data = true;
            r->at = 0;
        }
        return true;
    }
    if (!r->object && !r->at) {
        if (c == ' ' || c == '\t')
            return true;
        if (c == '{')
            start(r);
    }
    if (r->object)
        return json_feed(&r->json, &c, 1);
    if (r->at >= 6)
        return false;
    r->prefix[r->at++] = c;
    return true;
}

os_chat_state_t chat_feed(chat_reader_t *r, const char *bytes, size_t n)
{
    if (n > CHAT_WIRE - r->total)
        return OS_CHAT_LIMIT;
    r->total += n;
    for (size_t i = 0; i < n; ++i) {
        char c = bytes[i];
        if (!r->started) {
            if (c && strchr(" \r\n\t", c))
                continue;
            r->started = true;
            if ((r->plain = c == '{'))
                start(r);
        }
        if (!(r->plain ? json_feed(&r->json, &c, 1) : stream(r, c)))
            return r->limit ? OS_CHAT_LIMIT : OS_CHAT_FAILED;
        if (r->done)
            return chat_end(r);
    }
    return OS_CHAT_LOADING;
}

os_chat_state_t chat_end(chat_reader_t *r)
{
    if (!r->used)
        return OS_CHAT_FAILED;
    if (r->plain)
        return json_end(&r->json) ? OS_CHAT_DONE : OS_CHAT_FAILED;
    /* Some compatible servers close cleanly after a stop event. An incomplete
     * final line or a connection ending mid-answer still fails. */
    return r->done || (r->finished && !r->data && !r->at) ? OS_CHAT_DONE : OS_CHAT_FAILED;
}
