#include <stdio.h>
#include <string.h>

#include "sumios.h"
#include "text.h"
#include "../qr/qr.h"

typedef struct {
    os_vpn_status_t last;
    qr_t qr;
    os_vpn_mode_t mode;
    bool dirty, asking, failed;
} app_t;

static void open_app(void *app, int64_t now)
{
    (void)now;
    app_t *a = app;
    a->dirty = true;
}

static void close_app(void *app)
{
    /* The node belongs to the system. Leave no copy of its temporary credentials. */
    memset(app, 0, sizeof(app_t));
}

static bool active(os_vpn_state_t state)
{
    return state == OS_VPN_CONNECTED || state == OS_VPN_LOGIN || state == OS_VPN_STARTING;
}

static bool blocked(os_vpn_state_t state)
{
    return state == OS_VPN_UNAVAILABLE || state == OS_VPN_PORTAL || state == OS_VPN_STOPPING;
}

/* A running session owns the selector. Otherwise each tab only shows its own error. */
static os_vpn_mode_t snapshot(os_vpn_mode_t selected, os_vpn_status_t *status)
{
    os_vpn_status(status);
    os_vpn_mode_t mode = os_vpn_mode();
    if (active(status->state) || status->state == OS_VPN_STOPPING)
        return mode;
    if (selected != mode && !blocked(status->state))
        *status = (os_vpn_status_t){.state = OS_VPN_OFF};
    return selected;
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    app_t *a = app;
    if (k->kind != OS_PRESS)
        return true;
    if (k->code == OS_KEY_ESC && !a->asking)
        return false;
    os_vpn_status_t status;
    os_vpn_mode_t mode = snapshot(a->mode, &status);
    a->dirty = true;
    /* Never turn a press meant to cancel a login into a new connection. */
    if (status.state != a->last.state || mode != a->mode || blocked(status.state))
        return true;
    if (a->asking) {
        a->asking = false;
        if (k->code == OS_KEY_ENTER)
            a->failed = !os_vpn_forget();
    } else if (k->code == OS_KEY_ENTER) {
        a->failed = !(active(status.state) ? os_vpn_disconnect() : os_vpn_start(mode));
    } else if (!active(status.state)) {
        if (k->code == OS_KEY_TAB || k->code == OS_KEY_RIGHT || k->code == OS_KEY_LEFT) {
            a->mode = (mode + (k->code == OS_KEY_LEFT ? 2 : 1)) % 3;
            a->failed = false;
        } else if (mode == OS_VPN_TAILSCALE && (k->code == 'f' || k->code == 'F')) {
            a->asking = true;
        }
    }
    return true;
}

static bool encode(qr_t *q, const char *url)
{
    static const char prefix[] = "https://login.tailscale.com/";
    size_t n = strlen(url);
    if (n < sizeof prefix || memcmp(url, prefix, sizeof prefix - 1))
        return false;
    for (size_t i = sizeof prefix - 1; i < n; ++i)
        if (url[i] <= ' ' || url[i] > '~' || url[i] == '\\')
            return false;
    for (int v = 1; v <= QR_VERSION_MAX; ++v) {
        int bits = qr_bits(url, n, v);
        if (bits <= qr_room(v, QR_L))
            return qr_encode(q, url, n, v, bits <= qr_room(v, QR_M) ? QR_M : QR_L, -1);
    }
    return false;
}

enum {
    DARK = 0x000000,
    CARD = 0x222222,
    MUTED = 0xbbbbbb,
    WHITE = 0xffffff,
    BLUE = 0x90caff,
    GREEN = 0x75edb4,
    RED = 0xff938b
};

static gfx_ink_t ink(const gfx_surface_t *s, unsigned rgb)
{
    if (s->format == GFX_WHITE4) {
        unsigned level = rgb == DARK ? 0 : rgb == CARD ? 2 : rgb == MUTED ? 11 : 15;
        return (gfx_ink_t){level, 255};
    }
    return (gfx_ink_t){gfx_rgb(rgb >> 16, rgb >> 8, rgb), 255};
}

static void label(gfx_surface_t *s, int x, int y, const char *str, os_font_t font, unsigned color)
{
    gfx_style_t style = {os_font(font), GFX_LEFT, 0, ink(s, color)};
    gfx_text_ellipsis(s, x, y, str, strlen(str), GFX_W - x - 8, &style);
}

static void login(app_t *a, gfx_surface_t *s)
{
    const char *language = os_language();
    const qr_t *q = &a->qr;
    /* Four white modules on every edge, integer pixels throughout. */
    int px = GFX_H / (q->size + 8);
    int left = GFX_W - (GFX_H + q->size * px) / 2;
    int top = (GFX_H - q->size * px) / 2;
    gfx_rect(s, GFX_W - GFX_H, 0, GFX_H, GFX_H, ink(s, WHITE));
    label(s, 9, 25, "Tailscale", OS_FONT_19_BOLD, WHITE);
    label(s, 9, 55, text_in(language, TEXT_SCAN), OS_FONT_15_BOLD, BLUE);
    label(s, 9, 74, text_in(language, TEXT_PHONE), OS_FONT_15_BOLD, BLUE);
    label(s, 9, 93, text_in(language, TEXT_SIGN_IN), OS_FONT_14, MUTED);
    label(s, 9, 122, text_in(language, TEXT_CANCEL), OS_FONT_12_BOLD, WHITE);
    for (int y = 0; y < q->size; y++)
        for (int x = 0; x < q->size; x++)
            if (qr_dark(q, x, y))
                gfx_rect(s, left + x * px, top + y * px, px, px, ink(s, 0));
}

static void panel(app_t *a, gfx_surface_t *s)
{
    const char *language = os_language();
    os_vpn_state_t state = a->last.state;
    bool tailscale = a->mode == OS_VPN_TAILSCALE;
    bool check = a->mode == OS_VPN_OPENVPN;
    const char *path = tailscale ? "Tailscale" : check ? "/vpn/client.ovpn" : "/vpn/wg0.conf";
    const char *title, *detail;
    char peers[64], count[11];
    unsigned color = RED;
    if (a->asking) {
        title = text_in(language, TEXT_FORGET_DEVICE);
        detail = text_in(language, TEXT_ERASE_LOCAL);
    } else switch (state) {
    case OS_VPN_CONNECTED:
        color = GREEN;
        title = a->last.ip;
        snprintf(count, sizeof count, "%u", a->last.peers);
        detail = tailscale ? text_peers(language, peers, sizeof peers, count)
                           : text_in(language, TEXT_CONNECTED_WG);
        break;
    case OS_VPN_OFF:
        color = BLUE;
        title = check ? text_in(language, TEXT_PROFILE_ONLY)
                      : text_in(language, TEXT_DISCONNECTED);
        detail = tailscale ? text_in(language, TEXT_SWITCH_MODE) : path;
        break;
    case OS_VPN_STARTING:
        color = BLUE;
        title = text_in(language, TEXT_CONNECTING);
        if (check)
            title = text_in(language, TEXT_CHECKING);
        detail = tailscale ? text_in(language, TEXT_WAITING)
                           : path;
        break;
    case OS_VPN_STOPPING:
        color = MUTED;
        title = text_in(language, TEXT_DISCONNECTING);
        detail = text_in(language, TEXT_WAIT);
        break;
    case OS_VPN_NO_WIFI:
        title = text_in(language, TEXT_NO_WIFI);
        detail = text_in(language, TEXT_CHECK_WIFI);
        break;
    case OS_VPN_PORTAL:
        title = text_in(language, TEXT_PORTAL);
        detail = text_in(language, TEXT_CLOSE_PORTAL);
        break;
    case OS_VPN_NO_MEMORY:
        title = text_in(language, TEXT_LOW_MEMORY);
        detail = text_in(language, TEXT_STOP_AUDIO);
        break;
    case OS_VPN_UNAVAILABLE:
        title = text_in(language, TEXT_UNAVAILABLE);
        detail = text_in(language, TEXT_NO_VPN);
        break;
    case OS_VPN_NO_PROFILE:
        title = text_in(language, TEXT_MISSING_PROFILE);
        detail = path;
        break;
    case OS_VPN_INVALID_PROFILE:
        title = text_in(language, TEXT_INVALID_PROFILE);
        detail = path;
        break;
    case OS_VPN_UNSUPPORTED:
        title = check ? text_in(language, TEXT_NO_TUNNEL)
                      : text_in(language, TEXT_UNSUPPORTED);
        detail = check ? text_in(language, TEXT_NO_ENGINE)
                       : path;
        break;
    case OS_VPN_DNS_FAILED:
        title = text_in(language, TEXT_DNS_ERROR);
        detail = text_in(language, TEXT_CHECK_ADDRESS);
        break;
    case OS_VPN_TIMEOUT:
        title = text_in(language, TEXT_TIMEOUT);
        detail = text_in(language, TEXT_CHECK_NETWORK);
        break;
    case OS_VPN_LOGIN:
    case OS_VPN_AUTH_FAILED:
        title = text_in(language, TEXT_LOGIN_FAILED);
        detail = text_in(language, TEXT_TRY_AGAIN);
        break;
    default:
        title = text_in(language, TEXT_VPN_ERROR);
        detail = text_in(language, TEXT_FAILED);
    }
    const char *tabs[] = {"Tailscale", "WireGuard", "OpenVPN"};
    for (unsigned i = 0; i < 3; i++) {
        int x = 42 + i * 78;
        bool selected = i == a->mode;
        int w = selected ? 76 : 74, h = selected ? 26 : 24;
        gfx_round(s, &(gfx_round_t){GFX_FX(x - w / 2), GFX_FX(18 - h / 2), GFX_FX(w),
                                    GFX_FX(h), GFX_FX(9)}, ink(s, selected ? WHITE : CARD));
        gfx_style_t style = {os_font(OS_FONT_12_BOLD), GFX_CENTER, 0,
                             ink(s, selected ? DARK : MUTED)};
        gfx_text_ellipsis(s, x, 22, tabs[i], strlen(tabs[i]), 70, &style);
    }
    label(s, 12, 60, title, OS_FONT_19_BOLD, color);
    label(s, 12, 83, a->failed ? text_in(language, TEXT_REJECTED) : detail,
          OS_FONT_14, MUTED);
    gfx_round(s, &(gfx_round_t){GFX_FX(4), GFX_FX(100), GFX_FX(232), GFX_FX(31), GFX_FX(9)},
              ink(s, CARD));
    const char *action = a->asking ? text_in(language, TEXT_ERASE)
        : blocked(state) ? text_in(language, TEXT_CLOSE)
        : state == OS_VPN_CONNECTED ? text_in(language, TEXT_DISCONNECT)
        : active(state) ? text_in(language, TEXT_CANCEL)
        : check ? text_in(language, TEXT_CHECK)
        : state == OS_VPN_OFF ? text_in(language, TEXT_CONNECT)
        : text_in(language, TEXT_RETRY);
    label(s, 12, 121, action, OS_FONT_14_BOLD, a->asking ? RED : WHITE);
    if (!blocked(state)) {
        const char *hint = a->asking ? text_in(language, TEXT_ESC_CANCEL)
            : active(state) ? text_in(language, TEXT_CLOSE)
            : tailscale ? text_in(language, TEXT_FORGET) : text_in(language, TEXT_MODE);
        gfx_style_t style = {os_font(OS_FONT_14), GFX_RIGHT, 0, ink(s, MUTED)};
        gfx_text_ellipsis(s, 228, 121, hint, strlen(hint), 87, &style);
    }
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    app_t *a = app;
    os_vpn_status_t next;
    os_vpn_mode_t mode = snapshot(a->mode, &next);
    if (next.state != a->last.state || mode != a->mode) {
        a->mode = mode;
        a->asking = a->failed = false;
        a->dirty = true;
    }
    if (next.state == OS_VPN_CONNECTED &&
        (next.peers != a->last.peers || strcmp(next.ip, a->last.ip)))
        a->dirty = true;
    if (next.state == OS_VPN_LOGIN || a->last.state == OS_VPN_LOGIN) {
        if (next.state != a->last.state || strcmp(next.login_url, a->last.login_url)) {
            memset(&a->qr, 0, sizeof a->qr);
            if (next.state == OS_VPN_LOGIN && !encode(&a->qr, next.login_url))
                a->qr.size = 0;
            a->dirty = true;
        }
    }
    if (a->dirty) {
        a->last = next;
        gfx_clear(s, ink(s, DARK).value);
        if (a->qr.size)
            login(a, s);
        else
            panel(a, s);
        a->dirty = false;
    }
    return next.state == OS_VPN_UNAVAILABLE ? OS_NEVER : now + 250000;
}

const os_app_t app_vpn = {SUMIOS_API, sizeof(app_t), open_app, close_app, key, draw};
