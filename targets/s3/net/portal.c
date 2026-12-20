/* The Portal is a foreground owner of the application page. The only
 * state retained after exit is the deadline to reconnect Serial/JTAG. */
#include "internal.h"
#include "../usb/otg.h"
#include "../vault.h"
#include "../boot/loader/sha256.h"

static s3_net_t *net;
static s3_portal_view_t view;
static enum { IDLE, START, DETACHED, LISTEN, STOP, RESTORE } phase;
static uint32_t since;

static void random_bytes(void *context, void *out, size_t size)
{
    (void)context;
    if (net->failed || !vault_random(out, size)) {
        memset(out, 0, size);
        net->failed = true;
    }
}

static void hash(void *context, const void *input, size_t size, uint8_t digest[32])
{
    (void)context;
    s3_sha256_t sha;
    s3_sha256_begin(&sha);
    s3_sha256_add(&sha, input, size);
    s3_sha256_end(&sha, digest);
}

const s3_portal_view_t *s3_portal(void)
{
    return &view;
}

bool s3_portal_pending(void)
{
    return phase != IDLE;
}

void s3_portal_close(void)
{
    memset(&view, 0, sizeof view);
    if (!net)
        return;
    if (phase != IDLE) {
        ncm_close();
        phase = STOP;
    }
    for (unsigned i = 0; i < CLIENTS; ++i)
        http_cancel(&net->clients[i].http);
    s3_files_release();
    vault_wipe(net, sizeof *net);
    net = NULL;
}

static void fail(void)
{
    s3_portal_close();
    view.state = USB_FAILED;
}

void s3_portal_open(void)
{
    static const portal_io_t io = {.random = random_bytes, .sha256 = hash};
    if (phase != IDLE || view.state != USB_OFF)
        return;
    net = s3_net_memory();
    if (!net) {
        view.state = USB_FAILED;
        return;
    }
    memset(net, 0, sizeof *net);
    /* Independent, locally administered addresses for this private link.
     * The host sees its own address in iMACAddress. */
    random_bytes(NULL, net->mac, 6);
    net->mac[0] = (net->mac[0] & 0xfc) | 2;
    memcpy(net->peer, net->mac, 6);
    net->peer[5] ^= 1;
    random_bytes(NULL, net->secret, sizeof net->secret);
    portal_auth_start(&net->auth, &io);
    if (net->failed || !ncm_open(&net->usb, net->peer)) {
        fail();
        return;
    }
    phase = START;
    view.state = USB_START;
}

static void refresh(void)
{
    memcpy(view.code, net->auth.code, sizeof view.code);
    const char *name = portal_mdns_held(&net->dns);
    memset(view.host, 0, sizeof view.host);
    if (name)
        memcpy(view.host, name, strnlen(name, sizeof view.host - 1));
    view.paired = 0;
    for (unsigned i = 0; i < PORTAL_SESSIONS; ++i)
        view.paired += net->auth.sessions[i].on;
}

bool s3_portal_step(uint32_t now, int battery)
{
    switch (phase) {
    case IDLE: return false;
    case STOP: case START:
        since = now;
        phase = phase == START ? DETACHED : RESTORE;
        return false;
    case RESTORE:
        if (now - since >= 25) {
            otg_release();
            phase = IDLE;
        }
        return false;
    case DETACHED:
        if (now - since < 25)
            return false;
        otg_connect(true);
        phase = LISTEN;
        break;
    case LISTEN:
        break;
    }
    if (!ncm_step()) {
        fail();
        return true;
    }
    if (!ncm_online()) {
        if (view.state == USB_LISTEN || now - since >= 30000) {
            fail();
            return true;
        }
        return false;
    }
    s3_portal_view_t before;
    memcpy(&before, &view, sizeof view);
    if (view.state == USB_START) {
        portal_mdns_begin(&net->dns, "sumi", USB_ADDRESS);
        net->last_dns = now;
        view.state = USB_LISTEN;
    }
    net->now = now;
    net->battery = battery;
    uint8_t *out = ncm_transmit();
    if (out) {
        const uint8_t *data = NULL;
        unsigned len = ncm_receive(&data);
        unsigned size = net_step(net, data, len, out);
        if (net->failed || (size && !ncm_submit(size))) {
            fail();
            return true;
        }
    }
    refresh();
    return memcmp(&before, &view, sizeof view) != 0;
}
