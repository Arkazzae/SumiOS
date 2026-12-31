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

/* What starts with session_ stays in flash, see mapped.ld. */
static unsigned step = 1, polls, used, offset, length;
static uint8_t received[128], request[256], local[6]; /* Of an answer only its start. */
static char code[7];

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

/* One segment from the browser, in a block of its own. */
static void session_prepare(unsigned port, unsigned flags, uint32_t seq, uint32_t ack, const char *text)
{
    unsigned size = strlen(text);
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
    tcp[12] = 0x50;
    tcp[13] = flags;
    put16(tcp + 14, 4096);
    memcpy(tcp + 20, text, size);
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

bool __real_s3_portal_step(uint32_t now, int battery, bool app);
bool __wrap_s3_portal_step(uint32_t now, int battery, bool app)
{
    if (load.state != OFF && load.state != OVER)
        session_download(now);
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
        emit("@portal-paired\n");
        load.port = 39002;
        load.state = SYN;
        break;
    case 12:
        if (load.state != OVER)
            return 0;
        if (load.bytes < 30000 || !usb_model_valid())
            return session_fail("!portal-load\n");
        emit("@portal-loaded\n");
        ++step;
        return GO_HOME; /* The Portal goes on. */
    case 13: case 14: ++step; return S3_KEY_RIGHT;
    case 15:
        if (*s3_app_id() || view->state != USB_LISTEN || !s3_portal_on())
            return session_fail("!portal-home\n");
        ++step;
        return S3_KEY_ENTER;
    case 16:
        if (!*s3_app_id())
            return session_fail("!portal-app\n");
        load.port = 39003;
        load.bytes = 0;
        load.state = SYN;
        ++step;
        return '7'; /* Something to draw meanwhile. */
    case 17:
        if (load.state != OVER)
            return 0;
        if (load.bytes < 30000 || !*s3_app_id() || view->paired != 1 || !usb_model_valid())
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
