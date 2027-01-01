/* QEMU only. Drive the real desktop, scheduler and USB controller with
 * one synthetic browser request. No physical input, network or card. */
#include "app.h"
#include "desktop.h"
#include "keys.h"
#include "net/internal.h"
#include "tests/files_disk.h"
#include "tests/usb_model.h"
#include "uart.h"
#include "vault.h"
#include "clock.h"
#include "format.h"

/* What starts with session_ stays in flash, see mapped.ld. */
static unsigned step = 1, polls, used, offset, length;
static uint8_t received[1600], request[256], local[6];
static char code[7], token[33];

bool s3_keys_init(void)
{
    usb_model_init();
    files_fixture(true);
    return true;
}

bool s3_button(void) { return false; }

bool __wrap_vault_random(uint8_t *out, size_t size)
{
    static uint8_t next;
    while (size--)
        *out++ = next++;
    return true;
}

static int session_fail(const char *message)
{
    emit(message);
    step = 100;
    return 0;
}

static unsigned session_sum(const uint8_t *p, unsigned len, unsigned initial)
{
    for (unsigned i = 0; i < len; ++i)
        initial += (unsigned)p[i] << (i % 2 ? 0 : 8);
    while (initial >> 16)
        initial = (initial & 65535) + (initial >> 16);
    return initial ^ 65535;
}

/* One segment from the browser, in a block of its own. A SYN names segments of
 * 1460 bytes, as a browser's does. Without it an answer comes in pieces of 536,
 * and the cookie of the pairing is in the first one or not depending on the
 * Store's addresses, which stand before it and differ between the channels. */
static void session_prepare(unsigned port, unsigned flags, uint32_t seq, uint32_t ack, const char *text)
{
    bool syn = flags & 2;
    unsigned size = syn ? 4 : strlen(text);
    static const uint8_t ntb[30] = {
        'N','C','M','H',12,0,0,0,0,0,12,0,'N','C','M','0',16,0,0,0,30,
    };
    memset(request, 0, sizeof request);
    memcpy(request, ntb, sizeof ntb);
    offset = 0;
    unsigned segment = 20 + size;
    length = 64 + segment;
    if (length >= sizeof request) {
        session_fail("!portal-request\n");
        return;
    }
    request[8] = length;
    request[22] = length - 30;
    uint8_t *frame = request + 30, *ip = frame + 14, *tcp = ip + 20;
    memcpy(frame, local, 6);
    memcpy(frame + 6, local, 6);
    frame[11] ^= 1;
    frame[12] = 8;
    ip[0] = 0x45;
    put16(ip + 2, segment + 20);
    ip[8] = 64;
    ip[9] = 6;
    put32(ip + 12, USB_PEER);
    put32(ip + 16, USB_ADDRESS);
    put16(ip + 10, session_sum(ip, 20, 0));
    put16(tcp, port);
    put16(tcp + 2, 80);
    put32(tcp + 4, seq);
    put32(tcp + 8, ack);
    tcp[12] = syn ? 0x60 : 0x50;
    tcp[13] = flags;
    put16(tcp + 14, 4096);
    memcpy(tcp + 20, syn ? "\2\4\5\264" : text, size);
    if (!strncmp(text, "POST", 4))
        memcpy(tcp + segment - 8, code, 6);
    put16(tcp + 16, session_sum(tcp, segment, 65535 - session_sum(ip + 12, 8, 6 + segment)));
}

/* Consume one full-speed packet per scheduler input tick. */
static bool session_transfer(void)
{
    if (offset < length) {
        unsigned n = length - offset;
        if (n > 64)
            n = 64;
        if (usb_model_bulk(request + offset, n))
            offset += n;
    }
    uint8_t bytes[64];
    int n = usb_model_take(2, bytes);
    if (n == -1)
        return false;
    if (n < 0 || used + n > 30 + NCM_FRAME)
        return session_fail("!portal-size\n");
    if (used + n <= sizeof received)
        memcpy(received + used, bytes, n);
    used += n;
    if (n == 64)
        return false;
    if (used < 84 || memcmp(received, "NCMH", 4) || memcmp(received + 12, "NCM0", 4) ||
        received[20] != 30 || received[8] + 256u * received[9] != used)
        return session_fail("!portal-ntb\n");
    used = 0;
    return true;
}

/* A download as fast as the board gives it. The host takes a packet when
 * full speed USB has had time for one, and acknowledges every segment at
 * once. Prints "R", the bytes and the milliseconds. Once with the page of
 * the Portal in front and once with an app. */
static struct {
    enum { OFF, SYN, GET, BODY, OVER } state;
    unsigned bytes, port;
    uint32_t start, next, wire;
} load;

static uint32_t ticks(void)
{
    uint32_t t;
    __asm__ volatile ("rsr.ccount %0" : "=a"(t));
    return t;
}

static void session_number(char *out, uint32_t value)
{
    for (int i = 7; i >= 0; --i, value >>= 4)
        out[i] = "0123456789abcdef"[value & 15];
}

static void session_download(uint32_t now)
{
    enum { WIRE_US = 52 };
    static const char get[] = "GET /fonts/inter.woff2 HTTP/1.1\r\nHost: 192.168.77.1\r\n\r\n";
    uint32_t t = ticks();
    if (t - load.wire < WIRE_US * s3_ticks_us)
        return;
    load.wire = t;
    const uint8_t *tcp = received + 64;
    if (load.state == SYN) {
        session_prepare(load.port, 2, 11, 0, "");
        load.state = GET;
    }
    if (!session_transfer() || received[53] != 6 || be16(tcp + 2) != load.port)
        return;
    if (load.state == GET && tcp[13] == 18) {
        load.next = be32(tcp + 4) + 1;
        load.start = now;
        session_prepare(load.port, 24, 12, load.next, get);
        load.state = BODY;
    } else if (load.state == BODY && be32(tcp + 4) == load.next) {
        unsigned n = be16(received + 46) - 40;
        bool end = tcp[13] & 1;
        load.bytes += n;
        load.next += n + end;
        session_prepare(load.port, 16, 12 + sizeof get - 1, load.next, "");
        if (end) {
            char line[] = "R00000000 00000000\n";
            session_number(line + 1, load.bytes);
            session_number(line + 10, now - load.start);
            emit(line);
            load.state = OVER;
        }
    }
}

/* The live screen in the same browser, from the page with the code to an app
 * that its keys open. The host tests compare pixels. Here the real desktop and
 * its strips are behind it, and it counts what they let out. */
static struct {
    enum { L_OFF, L_SYN, L_ASK, L_MORE, L_HEAD, L_ON, L_BYE } state;
    enum { L_NOTHING, L_PRIVATE, L_SHOWS } screen;
    uint32_t seq, next, wire, columns; /* A bit for each eight. */
    unsigned place, size, kind, frames;
    char text[24];
} live;

static void session_say(const char *text)
{
    session_prepare(39004, 24, live.seq, live.next, text);
    live.seq += strlen(text);
}

/* Keys of the browser. The mask leaves no zero in the frame. */
static void session_press(uint16_t key, unsigned times)
{
    char frame[160], *out = frame;
    while (times--) {
        char text[48];
        int n = s3_snprintf(text, sizeof text, "{\"key\":%u,\"held\":0,\"kind\":\"press\"}", key);
        *out++ = 0x81;
        *out++ = 0x80 | n;
        for (int i = 0; i < 4; ++i)
            *out++ = 0x80;
        for (int i = 0; i < n; ++i)
            *out++ = text[i] ^ 0x80;
    }
    *out = 0;
    session_say(frame);
}

/* A byte of what came after the answer. */
static void session_frame(uint8_t b)
{
    if (live.place < 2 || (live.size == 126 && live.place < 4)) {
        if (!live.place)
            live.kind = b & 15;
        else if (live.place == 1)
            live.size = b;
        else if (live.place == 2)
            live.text[0] = b;
        else
            live.size = (uint8_t)live.text[0] << 8 | b;
        live.place = live.place == 3 ? 128 : live.place + 1; /* From 128 on after a long size. */
        if (live.place == 2 && !live.size)
            live.place = 0;
        return;
    }
    unsigned at = live.place - (live.place >= 128 ? 128 : 2);
    ++live.place;
    if (at < sizeof live.text)
        live.text[at] = b;
    if (at + 1 < live.size)
        return;
    live.place = 0;
    if (live.kind == 1)
        live.screen = !memcmp(live.text, "{\"screen\":\"private\"}", live.size) ? L_PRIVATE :
                      !memcmp(live.text, "{\"screen\":\"on\"}", live.size) ? L_SHOWS : L_NOTHING;
    else if (live.kind == 2 && live.size == 1 && live.text[0] == 2)
        ++live.frames;
    else if (live.kind == 2 && live.text[0] == 1 && live.screen == L_SHOWS)
        live.columns |= 1u << (uint8_t)live.text[1] / 8;
    else if (live.kind == 2)
        session_fail("!portal-leak\n");
}

static void session_live(void)
{
    uint32_t t = ticks();
    if (t - live.wire < 52 * s3_ticks_us)
        return;
    live.wire = t;
    const uint8_t *tcp = received + 64;
    if (live.state == L_SYN) {
        session_prepare(39004, 2, 11, 0, "");
        live.seq = 12;
        live.state = L_ASK;
    } else if (live.state == L_MORE && offset == length) {
        session_say("Connection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Version: 13\r\n"
                    "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n");
        live.state = L_HEAD;
    }
    if (!session_transfer() || received[53] != 6 || be16(tcp + 2) != 39004)
        return;
    unsigned n = be16(received + 46) - 40;
    if (live.state == L_ASK && tcp[13] == 18) {
        char head[160];
        live.next = be32(tcp + 4) + 1;
        s3_snprintf(head, sizeof head, "GET /api/screen HTTP/1.1\r\nHost: 192.168.77.1\r\n"
                 "Origin: http://192.168.77.1\r\nCookie: sumi=%s\r\n", token);
        session_say(head);
        live.state = L_MORE;
        return;
    }
    if (!n || be32(tcp + 4) != live.next)
        return;
    live.next += n;
    const uint8_t *from = tcp + 20, *end = from + n;
    if (live.state == L_HEAD) {
        /* The answer comes alone. The key and what it gives are the example of RFC 6455. */
        static const char ok[] = "HTTP/1.1 101 ", sum[] = "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n\r\n";
        if (n < sizeof sum || memcmp(from, ok, sizeof ok - 1) || memcmp(end - sizeof sum + 1, sum, sizeof sum - 1)) {
            session_fail("!portal-upgrade\n");
            return;
        }
        live.state = L_ON;
    } else {
        while (from < end)
            session_frame(*from++);
    }
    if (offset == length)
        session_prepare(39004, 16, live.seq, live.next, "");
}

bool __real_s3_portal_step(uint32_t now, int battery, bool app);
bool __wrap_s3_portal_step(uint32_t now, int battery, bool app)
{
    if (load.state != OFF && load.state != OVER)
        session_download(now);
    if (live.state != L_OFF)
        session_live();
    return __real_s3_portal_step(now, battery, app);
}

int s3_key_typing(bool typing)
{
    (void)typing;
    if (++polls < 6)
        return 0;
    uint8_t packet[64];
    int n;
    const s3_portal_view_t *view = s3_portal();
    uint8_t *tcp = received + 64;
    if (step >= 7 && step <= 10)
        usb_model_take(1, packet);
    switch (step) {
    case 1: ++step; return S3_KEY_ENTER;
    case 2: ++step; return 'c';
    case 3: ++step; return 'p';
    case 4:
        if (view->state != USB_START)
            return session_fail("!portal-start\n");
        if (!usb_model_connected())
            return 0;
        usb_model_event(3u << 12);
        break;
    case 5:
        usb_model_setup(0, 5, 7, 0, 0);
        break;
    case 6: case 7:
        n = usb_model_take(0, packet);
        if (n == -1)
            return 0;
        if (n)
            return session_fail("!portal-config\n");
        if (step == 6)
            usb_model_setup(0, 9, 1, 0, 0);
        else
            usb_model_setup(1, 11, 1, 1, 0);
        break;
    case 8:
        n = usb_model_take(0, packet);
        if (n == -1)
            return 0;
        if (n || view->state != USB_LISTEN || strlen(view->code) != 6)
            return session_fail("!portal-listen\n");
        memcpy(code, view->code, sizeof code);
        emit("@portal-link\n");
        break;
    case 9:
        if (!session_transfer())
            return 0;
        memcpy(local, received + 36, 6); /* first mDNS probe */
        session_prepare(39001, 2, 11, 0, "");
        break;
    case 10:
        if (!session_transfer() || received[53] != 6)
            return 0;
        if (tcp[13] != 18 || be32(tcp + 8) != 12)
            return session_fail("!portal-syn\n");
        session_prepare(39001, 24, 12, be32(tcp + 4) + 1, "POST /api/pair HTTP/1.1\r\nHost: 192.168.77.1\r\n"
            "Origin: http://192.168.77.1\r\nContent-Length: 17\r\n\r\n{\"code\":\"000000\"}");
        break;
    case 11:
        if (!session_transfer() || received[53] != 6)
            return 0;
        if (be16(received + 46) < 55 || memcmp(tcp + 20, "HTTP/1.1 200 OK", 15) ||
            view->paired != 1 || !strcmp(view->code, code) || !usb_model_valid())
            return session_fail("!portal-pair\n");
        for (const char *p = (char *)tcp + 20, *end = p + be16(received + 46) - 40;
             !token[0] && p + 5 + sizeof token - 1 <= end; ++p)
            if (!memcmp(p, "sumi=", 5))
                memcpy(token, p + 5, sizeof token - 1);
        if (!token[0])
            return session_fail("!portal-cookie\n");
        emit("@portal-paired\n");
        load.port = 39002;
        load.state = SYN;
        break;
    case 12:
        if (load.state != OVER)
            return 0;
        if (load.bytes < 20000 || !usb_model_valid())
            return session_fail("!portal-load\n");
        emit("@portal-loaded\n");
        live.state = L_SYN;
        break;
    case 13:
        if (live.screen != L_PRIVATE)
            return 0;
        emit("@portal-private\n");
        ++step;
        return GO_HOME; /* The Portal goes on. */
    case 14:
        if (live.screen != L_SHOWS || live.columns != (1u << 30) - 1 || !live.frames || offset < length)
            return 0;
        emit("@portal-live\n");
        session_press(OS_KEY_RIGHT, 2);
        polls = 0;
        break;
    case 15:
        if (offset < length)
            return 0;
        if (*s3_app_id() || view->state != USB_LISTEN || !s3_portal_on())
            return session_fail("!portal-home\n");
        session_press(OS_KEY_ENTER, 1);
        break;
    case 16:
        if (!*s3_app_id() || offset < length)
            return 0;
        emit("@portal-keys\n");
        live.state = L_OFF; /* The browser is gone without a word. */
        load.port = 39003;
        load.bytes = 0;
        load.state = SYN;
        ++step;
        return '7'; /* Something to draw meanwhile. */
    case 17:
        if (load.state != OVER)
            return 0;
        if (load.bytes < 20000 || !*s3_app_id() || view->paired != 1 || !usb_model_valid())
            return session_fail("!portal-beside\n");
        emit("@portal-beside\n");
        ++step;
        return GO_HOME;
    case 18: case 19: ++step; return S3_KEY_LEFT;
    case 20: ++step; return S3_KEY_ENTER;
    case 21: ++step; return 'c';
    case 22:
        if (*s3_app_id() || view->state != USB_LISTEN || strlen(view->code) != 6)
            return session_fail("!portal-again\n");
        ++step;
        return S3_KEY_ESC; /* Leave with the first response still unacknowledged. */
    case 23:
        if (s3_portal_pending())
            return 0;
        if (!usb_model_restored() || view->state || view->paired || view->code[0])
            return session_fail("!portal-close\n");
        emit("@portal-ok\n");
        break;
    default: return 0;
    }
    ++step;
    return 0;
}
