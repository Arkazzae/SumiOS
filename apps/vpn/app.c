#include <stdio.h>
#include <string.h>

#include "sumios.h"
#include "../qr/qr.h"

typedef struct {
    os_vpn_status_t last;
    qr_t qr;
    os_vpn_mode_t mode;
    bool dirty, asking, failed, pl;
} app_t;

#define SAY(en, pol) (a->pl ? (pol) : (en))

static void open_app(void *app, int64_t now)
{
    (void)now;
    app_t *a = app;
    a->pl = !strcmp(os_language(), "pl");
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

enum { WHITE = 0xffffff, DARK = 0x13263e, MUTED = 0x465c72, BLUE = 0x125bc6,
       GREEN = 0x007654, RED = 0xb53424 };

static gfx_ink_t ink(const gfx_surface_t *s, unsigned rgb)
{
    if (s->format == GFX_WHITE4) {
        unsigned level = rgb == WHITE ? 15 : rgb == 0xdbe3eb ? 13 : rgb == MUTED ? 5
                         : rgb == DARK ? 2 : rgb == 0 ? 0 : 3;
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
    const qr_t *q = &a->qr;
    /* Four white modules on every edge, integer pixels throughout. */
    int px = GFX_H / (q->size + 8);
    int left = GFX_W - (GFX_H + q->size * px) / 2;
    int top = (GFX_H - q->size * px) / 2;
    label(s, 9, 25, "Tailscale", OS_FONT_19_BOLD, DARK);
    label(s, 9, 55, SAY("Scan with", "Zeskanuj"), OS_FONT_15_BOLD, BLUE);
    label(s, 9, 74, SAY("your phone", "telefonem"), OS_FONT_15_BOLD, BLUE);
    label(s, 9, 93, SAY("to sign in", "i zaloguj się"), OS_FONT_14, MUTED);
    label(s, 9, 122, SAY("Enter  Cancel", "Enter  Anuluj"), OS_FONT_12_BOLD, DARK);
    for (int y = 0; y < q->size; y++)
        for (int x = 0; x < q->size; x++)
            if (qr_dark(q, x, y))
                gfx_rect(s, left + x * px, top + y * px, px, px, ink(s, 0));
}

static void panel(app_t *a, gfx_surface_t *s)
{
    os_vpn_state_t state = a->last.state;
    bool tailscale = a->mode == OS_VPN_TAILSCALE;
    bool check = a->mode == OS_VPN_OPENVPN;
    const char *path = tailscale ? "Tailscale" : check ? "/vpn/client.ovpn" : "/vpn/wg0.conf";
    const char *title, *detail;
    char peers[40];
    unsigned color = RED;
    if (a->asking) {
        title = SAY("Forget this device?", "Usunąć klucze?");
        detail = SAY("Only local keys will be erased.", "Usuniesz tylko lokalne klucze.");
    } else switch (state) {
    case OS_VPN_CONNECTED:
        color = GREEN;
        title = a->last.ip;
        snprintf(peers, sizeof peers, SAY("Connected   /   Peers  %u", "Połączono   /   Urządzenia  %u"),
                 a->last.peers);
        detail = tailscale ? peers : SAY("Connected   /   wg0.conf", "Połączono   /   wg0.conf");
        break;
    case OS_VPN_OFF:
        color = BLUE;
        title = check ? SAY("Profile check only", "Tylko kontrola pliku")
                      : SAY("Disconnected", "Rozłączono");
        detail = tailscale ? SAY("Tab   Switch VPN type", "Tab   Zmień rodzaj VPN") : path;
        break;
    case OS_VPN_STARTING:
        color = BLUE;
        title = SAY("Connecting...", "Łączenie...");
        if (check)
            title = SAY("Checking profile...", "Sprawdzam profil...");
        detail = tailscale ? SAY("Waiting for Wi-Fi and Tailscale", "Czekam na Wi-Fi i Tailscale")
                           : path;
        break;
    case OS_VPN_STOPPING:
        color = MUTED;
        title = SAY("Disconnecting...", "Rozłączanie...");
        detail = SAY("Please wait", "Poczekaj chwilę");
        break;
    case OS_VPN_NO_WIFI:
        title = SAY("No Wi-Fi", "Brak Wi-Fi");
        detail = SAY("Check Wi-Fi in Settings.", "Sprawdź Wi-Fi w Ustawieniach.");
        break;
    case OS_VPN_PORTAL:
        title = SAY("Portal active", "Portal aktywny");
        detail = SAY("Close Portal to use VPN.", "Zamknij Portal, aby użyć VPN.");
        break;
    case OS_VPN_NO_MEMORY:
        title = SAY("Low memory", "Za mało pamięci");
        detail = SAY("Stop audio and try again.", "Zatrzymaj odtwarzanie.");
        break;
    case OS_VPN_UNAVAILABLE:
        title = SAY("VPN unavailable", "VPN niedostępny");
        detail = SAY("No VPN in this firmware.", "Ta wersja systemu nie ma VPN.");
        break;
    case OS_VPN_NO_PROFILE:
        title = SAY("Profile not found", "Nie znaleziono pliku");
        detail = path;
        break;
    case OS_VPN_INVALID_PROFILE:
        title = SAY("Invalid profile", "Błędny profil");
        detail = path;
        break;
    case OS_VPN_UNSUPPORTED:
        title = check ? SAY("No OpenVPN tunnel", "Brak tunelu OpenVPN")
                      : SAY("Unsupported option", "Nieobsługiwana opcja");
        detail = check ? SAY("File found. No VPN engine.", "Plik znaleziony. Brak silnika.")
                       : path;
        break;
    case OS_VPN_DNS_FAILED:
        title = SAY("DNS error", "Błąd DNS");
        detail = SAY("Check the server address.", "Sprawdź adres serwera.");
        break;
    case OS_VPN_TIMEOUT:
        title = SAY("Timed out", "Przekroczono czas");
        detail = SAY("Check the network and server.", "Sprawdź sieć i serwer.");
        break;
    case OS_VPN_LOGIN:
    case OS_VPN_AUTH_FAILED:
        title = SAY("Login failed", "Błąd logowania");
        detail = SAY("Try connecting again.", "Spróbuj połączyć się ponownie.");
        break;
    default:
        title = SAY("VPN error", "Błąd VPN");
        detail = SAY("Failed or timed out.", "Błąd lub przekroczono czas.");
    }
    const char *tabs[] = {"Tailscale", "WireGuard", "OpenVPN"};
    for (unsigned i = 0; i < 3; i++) {
        int x = 40 + i * 80;
        bool selected = i == a->mode;
        if (selected)
            gfx_round(s, &(gfx_round_t){GFX_FX(x - 37), GFX_FX(5), GFX_FX(74), GFX_FX(24),
                                        GFX_FX(7)}, ink(s, DARK));
        gfx_style_t style = {os_font(OS_FONT_12_BOLD), GFX_CENTER, 0,
                             ink(s, selected ? WHITE : MUTED)};
        gfx_text_ellipsis(s, x, 21, tabs[i], strlen(tabs[i]), 74, &style);
    }
    label(s, 12, 59, title, OS_FONT_19_BOLD, color);
    label(s, 12, 82, a->failed ? SAY("Request rejected", "Odrzucono żądanie") : detail,
          OS_FONT_14, MUTED);
    gfx_rect(s, 12, 99, 216, 1, ink(s, 0xdbe3eb));
    const char *action = a->asking ? SAY("Enter  Erase", "Enter  Usuń")
        : blocked(state) ? SAY("G0  Close", "G0  Zamknij")
        : state == OS_VPN_CONNECTED ? SAY("Enter  Disconnect", "Enter  Rozłącz")
        : active(state) ? SAY("Enter  Cancel", "Enter  Anuluj")
        : check ? SAY("Enter  Check", "Enter  Sprawdź")
        : state == OS_VPN_OFF ? SAY("Enter  Connect", "Enter  Połącz")
        : SAY("Enter  Retry", "Enter  Ponów");
    label(s, 12, 122, action, OS_FONT_14_BOLD, a->asking ? RED : BLUE);
    if (!blocked(state))
        label(s, 145, 122, a->asking ? SAY("Esc  Cancel", "Esc  Anuluj")
            : active(state) ? SAY("G0  Close", "G0  Zamknij")
            : tailscale ? SAY("F  Forget", "F  Zapomnij") : SAY("Tab  Mode", "Tab  Tryb"),
            OS_FONT_14, MUTED);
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
        gfx_clear(s, ink(s, WHITE).value);
        if (a->qr.size)
            login(a, s);
        else
            panel(a, s);
        a->dirty = false;
    }
    return next.state == OS_VPN_UNAVAILABLE ? OS_NEVER : now + 250000;
}

const os_app_t app_vpn = {SUMIOS_API, sizeof(app_t), open_app, close_app, key, draw};
