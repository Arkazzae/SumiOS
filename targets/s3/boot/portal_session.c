/* QEMU only. Drive the real desktop, scheduler and USB controller with
 * one synthetic browser request. No physical input, network or card. */
#include "keys.h"
#include "net/internal.h"
#include "tests/files_disk.h"
#include "tests/usb_model.h"
#include "uart.h"
#include "vault.h"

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

static int fail(const char *message)
{
    emit(message);
    step = 100;
    return 0;
}

static unsigned sum(const uint8_t *p, unsigned len, unsigned initial)
{
    for (unsigned i = 0; i < len; ++i)
        initial += (unsigned)p[i] << (i % 2 ? 0 : 8);
    while (initial >> 16)
        initial = (initial & 65535) + (initial >> 16);
    return initial ^ 65535;
}

static void prepare(bool syn, uint32_t ack)
{
    static const char post[] = "POST /api/pair HTTP/1.1\r\nHost: 192.168.77.1\r\n"
        "Origin: http://192.168.77.1\r\nContent-Length: 17\r\n\r\n{\"code\":\"000000\"}";
    static const uint8_t ntb[30] = {
        'N','C','M','H',12,0,0,0,0,0,12,0,'N','C','M','0',16,0,0,0,30,
    };
    _Static_assert(84 + sizeof post < sizeof request, "test POST length");
    memset(request, 0, sizeof request);
    memcpy(request, ntb, sizeof ntb);
    offset = 0;
    unsigned segment = 20 + (syn ? 0 : sizeof post - 1);
    length = 64 + segment;
    request[6] = !syn;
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
    put16(ip + 10, sum(ip, 20, 0));
    put16(tcp, 39001);
    put16(tcp + 2, 80);
    put32(tcp + 4, syn ? 11 : 12);
    put32(tcp + 8, ack);
    tcp[12] = 0x50;
    tcp[13] = syn ? 2 : 24;
    put16(tcp + 14, 4096);
    if (!syn) {
        memcpy(tcp + 20, post, sizeof post - 1);
        memcpy(tcp + segment - 8, code, 6);
    }
    put16(tcp + 16, sum(tcp, segment, 65535 - sum(ip + 12, 8, 6 + segment)));
}

/* Consume one full-speed packet per scheduler input tick. */
static bool transfer(void)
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
        return fail("!portal-size\n");
    if (used + n <= sizeof received)
        memcpy(received + used, bytes, n);
    used += n;
    if (n == 64)
        return false;
    if (used < 84 || memcmp(received, "NCMH", 4) || memcmp(received + 12, "NCM0", 4) ||
        received[20] != 30 || received[8] + 256u * received[9] != used)
        return fail("!portal-ntb\n");
    used = 0;
    return true;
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
            return fail("!portal-start\n");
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
            return fail("!portal-config\n");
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
            return fail("!portal-listen\n");
        memcpy(code, view->code, sizeof code);
        emit("@portal-link\n");
        break;
    case 9:
        if (!transfer())
            return 0;
        memcpy(local, received + 36, 6); /* first mDNS probe */
        prepare(true, 0);
        break;
    case 10:
        if (!transfer() || received[53] != 6)
            return 0;
        if (tcp[13] != 18 || be32(tcp + 8) != 12)
            return fail("!portal-syn\n");
        prepare(false, be32(tcp + 4) + 1);
        break;
    case 11:
        if (!transfer() || received[53] != 6)
            return 0;
        if (be16(received + 46) < 55 || memcmp(tcp + 20, "HTTP/1.1 200 OK", 15) ||
            view->paired != 1 || !strcmp(view->code, code) || !usb_model_valid())
            return fail("!portal-pair\n");
        emit("@portal-paired\n");
        ++step;
        return S3_KEY_ESC; /* Leave with the response still unacknowledged. */
    case 12:
        if (s3_portal_pending())
            return 0;
        if (!usb_model_restored() || view->state || view->paired || view->code[0])
            return fail("!portal-close\n");
        emit("@portal-ok\n");
        break;
    default: return 0;
    }
    ++step;
    return 0;
}
