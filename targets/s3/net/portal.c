/* The Portal works between the turns of the shell and an app. The only
 * state retained after exit is the deadline to reconnect Serial/JTAG. */
#include "internal.h"
#include "../app.h"
#include "../playback.h"
#include "../usb/otg.h"
#include "../vault.h"
#include "../card/blocks.h"
#include "../boot/loader/sha256.h"
#include "shell/link.h"
#ifdef S3_WIFI_SHOWN
#include "../wifi/manager.h"
#endif
#ifdef __XTENSA__
#include "ram_plan.h"
#endif

/* Memory of the Portal's mode alone (tools/ram). A large app and the player
 * use it at other times, so it is cleared at the start and at the end. */
#ifdef __XTENSA__
_Static_assert(sizeof(s3_net_t) <= RAM_PORTAL_NET_SIZE, "the Portal's place in tools/ram");
_Static_assert(_Alignof(s3_net_t) <= 16, "the alignment of that place");
#define memory (*(s3_net_t *)(void *)ram_portal_net)
#else
static s3_net_t memory;
#endif
static s3_net_t *net; /* While it is the Portal's. */
static s3_portal_view_t view;
static enum { IDLE, OPENED, DETACHED, LISTEN, STOP, RESTORE } phase;
static uint32_t since;

enum {
    WIFI_PATIENCE = 90000, /* ms for the search, the join and the address. */
    WIFI_LOOK = 50,        /* ms between two looks at how far they are. */
};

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

bool s3_portal_on(void)
{
    return net;
}

bool s3_portal_pending(void)
{
    return phase != IDLE;
}

bool s3_portal_runs(void)
{
    return net || phase != IDLE;
}

void s3_portal_close(void)
{
    memset(&view, 0, sizeof view);
    if (!net)
        return;
    const bool wifi = net->wifi;
    if (!wifi && phase != IDLE) {
        ncm_close();
        phase = STOP;
    }
    os_error_t before = s3_files_guest(true, OS_OK);
    net_stop(net);
    s3_files_release();
    s3_files_guest(false, before);
    vault_wipe(net, sizeof *net);
    net = NULL;
    s3_play_refuse(false);
#ifdef S3_WIFI_SHOWN
    if (wifi)
        s3_wifi_release();
#endif
}

static void fail(void)
{
    s3_portal_close();
    view.state = USB_FAILED;
}

/* Off, and the switch in Settings says why. */
static void end(link_portal_why_t why)
{
    s3_portal_close();
    view.ended = true;
    view.why = why;
}

/* The memory, which nothing else that has it uses now. */
static bool begin(void)
{
    if (blocks_lent() || *s3_app_id() || s3_app_waiting())
        return false;
    s3_play_refuse(true);
    s3_play_stop();
    net = &memory;
    memset(net, 0, sizeof *net);
    return true;
}

static const portal_io_t io = {.random = random_bytes, .sha256 = hash};

void s3_portal_open_wifi(bool free)
{
    if (net || view.state != USB_OFF)
        return;
    memset(&view, 0, sizeof view);
#ifdef S3_WIFI_SHOWN
    if (!s3_wifi_allowed())
        return end(LINK_PORTAL_WIFI_OFF);
    if (!free || !begin())
        return end(LINK_PORTAL_NOT_STARTED);
    net->wifi = true;
    s3_wifi_hold();
    portal_auth_start(&net->auth, &io);
    if (net->failed)
        return end(LINK_PORTAL_NOT_STARTED);
    view.wifi = true;
    view.state = USB_START;
#else
    (void)free;
    end(LINK_PORTAL_NOT_STARTED);
#endif
}

void s3_portal_open(void)
{
    if (phase != IDLE || view.state != USB_OFF)
        return;
    memset(&view, 0, sizeof view);
    if (!begin()) {
        view.state = USB_FAILED;
        return;
    }
    /* Independent, locally administered addresses for this private link.
     * The host sees its own address in iMACAddress. */
    random_bytes(NULL, net->mac, 6);
    net->mac[0] = (net->mac[0] & 0xfc) | 2;
    memcpy(net->peer, net->mac, 6);
    net->peer[5] ^= 1;
    uint8_t seed[32];
    random_bytes(NULL, seed, sizeof seed);
    net_start(net, seed);
    vault_wipe(seed, sizeof seed);
    portal_auth_start(&net->auth, &io);
    if (net->failed || !ncm_open(&net->usb, net->peer)) {
        fail();
        return;
    }
    phase = OPENED;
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

/* One step of what carries the Portal, and whether the screen shows less or
 * more than before. */
static bool turn(uint32_t now, int battery, bool app)
{
    s3_portal_view_t before;
    memcpy(&before, &view, sizeof view);
    net->battery = battery;
    net->app = app;
    net_step(net, now);
    if (net->failed || net->broken) {
        if (net->wifi)
            end(LINK_PORTAL_NOT_STARTED);
        else
            fail();
        return true;
    }
    refresh();
    bool changed = net->changed;
    net->changed = false;
    return changed || memcmp(&before, &view, sizeof view) != 0;
}

#ifdef S3_WIFI_SHOWN
/* What anybody can read and change the owner has to know as open. */
static bool closed(const s3_wifi_net_t *in)
{
    return in->security == S3_WIFI_WPA2 || in->security == S3_WIFI_WPA3;
}

/* The network may go, and come back as another one, between any two steps. */
static bool over_wifi(uint32_t now, int battery, bool app)
{
    s3_wifi_net_t in;
    ip_link_t *link = svc_net_link();
    bool there = s3_wifi_joined(&in) && link && link->up && link->address;
    if (!s3_wifi_allowed())
        return end(LINK_PORTAL_WIFI_OFF), true;
    if (there && !closed(&in))
        return end(LINK_PORTAL_OPEN_NETWORK), true;
    if (view.state == USB_START) {
        if (!net->air.waits)
            since = now;
        net->air.waits = true;
        if (!there) {
            bool failed = s3_wifi_state() == LINK_FAILED;
            if (!failed && now - since < WIFI_PATIENCE)
                return false;
            end(failed && s3_wifi_reason() == LINK_NO_MEMORY ? LINK_PORTAL_NO_MEMORY : LINK_PORTAL_NO_WIFI);
            return true;
        }
        if (!net_air(net, link, now))
            return end(LINK_PORTAL_NOT_STARTED), true;
        view.state = USB_LISTEN;
        view.address = link->address;
        turn(now, battery, app);
        return true;
    }
    if (!there || link != net->air.link)
        return end(LINK_PORTAL_NO_WIFI), true;
    const bool moved = link->address != net->air.address;
    if (moved)
        net_air_moved(net);
    if (now - net->air.asked >= FORGOTTEN)
        return end(LINK_PORTAL_FORGOTTEN), true;
    view.address = link->address;
    bool changed = turn(now, battery, app);
    if (net && net->air.wrong >= WRONG_CODES)
        return end(LINK_PORTAL_WRONG_CODES), true;
    return changed || moved;
}
#endif

static bool work(uint32_t now, int battery, bool app)
{
    switch (phase) {
    case IDLE:
#ifdef S3_WIFI_SHOWN
        if (net)
            return over_wifi(now, battery, app);
#endif
        return false;
    case STOP: case OPENED:
        since = now;
        phase = phase == OPENED ? DETACHED : RESTORE;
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
        /* Linux cdc_ncm briefly selects data altsetting 0 while it reads
         * the NCM parameters before selecting 1 again. Only a host that no
         * longer owns the interface, or a start that has timed out, fails. */
        if ((view.state == USB_LISTEN && !ncm_attached()) || now - since >= 30000) {
            fail();
            return true;
        }
        net->eager = false;
        return false;
    }
    since = now;
    bool found = view.state == USB_START;
    if (found) {
        net_begin(net, now);
        view.state = USB_LISTEN;
    }
    return turn(now, battery, app) || found;
}

bool s3_portal_step(uint32_t now, int battery, bool app)
{
    if (!s3_portal_runs())
        return false;
    const uint32_t library = s3_apps_generation();
    os_error_t before = s3_files_guest(true, OS_OK);
    bool changed = work(now, battery, app);
    s3_files_guest(false, before);
    return changed || library != s3_apps_generation();
}

void s3_portal_yield(void)
{
    if (!net)
        return;
    os_error_t before = s3_files_guest(true, OS_OK);
    http_yield(net);
    s3_files_guest(false, before);
}

bool s3_portal_writes(void)
{
    return net && http_writes(net);
}

uint32_t s3_portal_wait(void)
{
    if (net && net->eager)
        return 0;
    /* Nothing of the port, which has a buffer for a millisecond. */
    if (net && net->wifi && phase == IDLE)
        return view.state == USB_START ? WIFI_LOOK : SVC_NET_POLL;
    return 1;
}

bool s3_portal_key(uint16_t held[S3_PORTAL_HELD], os_key_t *out)
{
    return watch_key(net, held, out);
}

bool s3_portal_keys(const uint16_t held[S3_PORTAL_HELD])
{
    return watch_keys(net, held);
}
