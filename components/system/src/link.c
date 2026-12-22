#include "link.h"

#include <string.h>

#include "board/keyboard.h"
#include "portal/device.h"
#include "radio/radio.h"
#include "system/store.h"
#include "system/update.h"

/* The shell and the radios do not know each other, so each has its own names for the same things.
 */
_Static_assert((int)LINK_NAME_MAX == (int)RADIO_NAME_MAX, "names");
_Static_assert((int)LINK_PASSWORD_MAX == (int)WIFI_PASSWORD_MAX, "passwords");
_Static_assert((int)LINK_NEAR_MAX >= (int)WIFI_FOUND_MAX, "networks in reach");
_Static_assert((int)LINK_KNOWN_MAX >= (int)WIFI_KNOWN_MAX, "known networks");
_Static_assert((int)LINK_DEVICES_MAX >= (int)BT_DEVICES_MAX, "devices");
_Static_assert((int)LINK_OFF == (int)RADIO_OFF && (int)LINK_SEARCHING == (int)RADIO_SEARCHING &&
                   (int)LINK_CONNECTING == (int)RADIO_CONNECTING &&
                   (int)LINK_ONLINE == (int)RADIO_ONLINE && (int)LINK_FAILED == (int)RADIO_FAILED,
               "states");
_Static_assert(LINK_OUT_OF_REACH == 0 && (int)LINK_WRONG_PASSWORD == RADIO_WRONG_PASSWORD - 1 &&
                   (int)LINK_NO_ADDRESS == RADIO_NO_ADDRESS - 1 &&
                   (int)LINK_NO_MEMORY == RADIO_NO_MEMORY - 1 &&
                   (int)LINK_NOT_ALLOWED == RADIO_NOT_ALLOWED - 1 &&
                   (int)LINK_FULL == RADIO_FULL - 1,
               "reasons count from 0 here and from 1 there");

_Static_assert((int)LINK_PORTAL_OFF == (int)PORTAL_OFF && (int)LINK_PORTAL_ON == (int)PORTAL_ON &&
                   (int)LINK_PORTAL_FAILED == (int)PORTAL_FAILED &&
                   (int)LINK_PORTAL_NOT_STARTED == (int)PORTAL_NOT_STARTED &&
                   (int)LINK_HOST_MAX == (int)PORTAL_HOST_MAX,
               "the portal's facts");

#ifdef SUMIOS_USB_PORTAL
_Static_assert((int)LINK_PORTAL_USB_DISCONNECTED == (int)PORTAL_USB_DISCONNECTED,
               "the USB portal's failure");
#endif

static uint32_t wifi_version, bt_version;
static portal_facts_t portal;
static uint8_t joins; /* Asked for here. */

static link_name_t to_link(const radio_name_t *n)
{
    link_name_t out = {.len = n->length};
    memcpy(out.bytes, n->bytes, sizeof out.bytes);
    return out;
}

static radio_name_t to_radio(const link_name_t *n)
{
    radio_name_t out = {.length = n->len};
    memcpy(out.bytes, n->bytes, sizeof out.bytes);
    return out;
}

static uint8_t reason(uint8_t r)
{
    return r ? (uint8_t)(r - 1) : 0;
}

void link_start(link_t *link, const settings_t *s)
{
#ifdef SUMIOS_USB_PORTAL
    link->portal_usb_available = true;
#endif
    link->wifi.on = s->wifi;
    link->bluetooth.on = s->bluetooth;
    radio_start(&(radio_config_t){.wifi = s->wifi,
                                  .bluetooth = s->bluetooth,
                                  .clock = s->automatic,
                                  .keep = true,
                                  .changed = keyboard_wake});
}

/* The facts are 1.4 KB, so they are on the stack only here. */
static __attribute__((noinline)) bool wifi_update(link_t *link)
{
    wifi_facts_t f;
    f.version = wifi_version;
    if (!wifi_facts(&f))
        return false;
    wifi_version = f.version;
    /* Until the last join has begun, the state is still that of what came before it. */
    link->wifi.state = f.joins == joins ? f.state : (uint8_t)LINK_CONNECTING;
    link->wifi.reason = reason(f.reason);
    link->wifi.connected = link->wifi.state == LINK_ONLINE ? 0 : -1;
    link->wifi.near_count = f.found_count;
    link->wifi.known_count = f.known_count;
    for (int i = 0; i < f.found_count; i++)
        link->wifi.near[i] =
            (link_network_t){to_link(&f.found[i].name), f.found[i].bars, f.found[i].locked};
    for (int i = 0; i < f.known_count; i++)
        link->wifi.known[i] = to_link(&f.known[i]);
    memcpy(link->wifi.country, f.country, sizeof link->wifi.country);
    link->synced = f.synced;
    return true;
}

static bool bt_update(link_t *link)
{
    bt_facts_t f;
    f.version = bt_version;
    if (!bt_facts(&f))
        return false;
    bt_version = f.version;
    link->bluetooth.pairing = f.pairing;
    link->bluetooth.failed = f.reason != 0;
    link->bluetooth.reason = reason(f.reason);
    link->bluetooth.count = f.count;
    link->bluetooth.connected = f.connected;
    link->bluetooth.code = f.code;
    for (int i = 0; i < f.count; i++)
        link->bluetooth.devices[i] = to_link(&f.devices[i]);
    return true;
}

/* The web portal's state, address, code and name, for its page in Settings. */
static bool portal_update(link_t *link)
{
    if (!portal_facts(&portal))
        return false;
    link->portal = (link_portal_t){.state = portal.state, .why = portal.why,
                                   .address = portal.address, .https = portal.https};
#ifdef SUMIOS_USB_PORTAL
    link->portal.usb = portal.usb;
#endif
    memcpy(link->portal.code, portal.code, sizeof link->portal.code);
    memcpy(link->portal.host, portal.host, sizeof link->portal.host);
    return true;
}

bool link_update(link_t *link)
{
    bool wifi = wifi_update(link), bt = bt_update(link), update = update_facts(&link->update);
    bool web = portal_update(link), store = store_facts(&link->store);
    return wifi || bt || update || web || store;
}

static bool known(const link_t *link, const link_name_t *name)
{
    for (int i = 0; i < link->wifi.known_count; i++) {
        const link_name_t *k = &link->wifi.known[i];
        if (k->len == name->len && !memcmp(k->bytes, name->bytes, k->len))
            return true;
    }
    return false;
}

void link_ask(link_t *link, link_request_t *r)
{
    radio_name_t name = to_radio(&r->name);
    switch (r->ask) {
    case LINK_SCAN:
        wifi_search();
        break;
    case LINK_JOIN:
        joins++;
        link->wifi.state = LINK_CONNECTING;
        if (!r->password[0] && known(link, &r->name))
            wifi_connect(&name);
        else
            wifi_join(&name, r->password);
        break;
    case LINK_STOP:
        wifi_stop_joining();
        break;
    case LINK_FORGET:
        wifi_forget(&name);
        break;
    case LINK_WIFI:
        link->wifi.on = r->on;
        wifi_allow(r->on);
        break;
    case LINK_SYNC:
        wifi_sync();
        break;
    case LINK_BLUETOOTH:
        link->bluetooth.on = r->on;
        bt_allow(r->on);
        break;
    case LINK_PAIR:
        bt_pair();
        break;
    case LINK_PAIR_STOP:
        bt_stop_pairing();
        break;
    case LINK_FORGET_DEVICE:
        bt_forget(r->device);
        break;
    case LINK_UPDATE_LOOK:
        update_look();
        break;
    case LINK_UPDATE_INSTALL:
        update_install();
        break;
    case LINK_UPDATE_STOP:
        update_stop();
        break;
    case LINK_TEST_VERSIONS:
        update_test_versions(r->on);
        break;
    case LINK_PORTAL:
        portal_switch(r->on);
        break;
    case LINK_PORTAL_USB:
#ifdef SUMIOS_USB_PORTAL
        portal_switch_usb(r->on);
#endif
        break;
    /* The list the shell shows is let go of at once, before the store writes or frees it. */
    case LINK_STORE_LOOK:
        link->store = (link_store_t){.state = LINK_STORE_CONNECTING};
        store_look();
        break;
    case LINK_STORE_PAGE:
        if (link->store.token == r->store.token && store_page(r->store.page))
            store_peek(&link->store);
        break;
    case LINK_STORE_INSTALL:
        store_install(r->app, r->store.token);
        store_peek(&link->store);
        break;
    case LINK_STORE_STOP:
        store_stop();
        break;
    case LINK_STORE_REMOVE:
        store_remove(r->app, r->store.token);
        store_peek(&link->store);
        break;
    case LINK_STORE_CLOSE:
        link->store = (link_store_t){0};
        store_close();
        break;
    case LINK_CLOCK:
    case LINK_ERASE:
    case LINK_DRIVE:
    case LINK_DRIVE_CLOSE:
    case LINK_INTERNET:
        break; /* Not for the radios. */
    }
}

uint8_t link_bars(const link_t *link)
{
    if (link->wifi.state != LINK_ONLINE)
        return 0;
    const link_name_t *name = &link->wifi.known[0];
    for (int i = 0; i < link->wifi.near_count; i++) {
        const link_network_t *n = &link->wifi.near[i];
        if (n->name.len == name->len && !memcmp(n->name.bytes, name->bytes, name->len))
            return n->bars;
    }
    return 3; /* Connected without a search. */
}
