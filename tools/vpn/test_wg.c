/* Parsing and transport policy only. The repetitive strings below exercise Base64
 * syntax, never enter a cryptographic API and are not usable credentials. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "wg.h"

#define A "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA="
#define B "BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBA="
#define C "CCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCA="
#define D "DDDDDDDDDDDDDDDDDDDDDDDDDDDDDDDDDDDDDDDDDDA="
#define PROFILE "[Interface]\r\nAddress = 10.77.0.2/32 # local\r\nPrivateKey=" B \
                "\n[Peer]\nPublicKey=" C "\nEndpoint=vpn.example.test:51820\nAllowedIPs="

static wg_config_t c;
static vpn_state_t parse(const char *source)
{
    char text[1024];
    assert(strlen(source) < sizeof text);
    strcpy(text, source);
    return wg_parse(&c, text, strlen(text));
}

int main(void)
{
    assert(parse(PROFILE "10.77.0.1/32\nPersistentKeepalive=25\nPresharedKey=" D) == VPN_STARTING);
    assert(c.local == 0x0a4d0002 && c.network == 0x0a4d0001 && c.mask == UINT32_MAX);
    assert(!strcmp(c.host, "vpn.example.test") && c.port == 51820 && c.keepalive == 25);
    assert(!strcmp(c.psk, D));
    assert(parse(PROFILE "10.77.0.0/24") == VPN_STARTING);
    assert(c.mask == 0xffffff00 && !c.keepalive && !*c.psk);
    assert(parse(PROFILE "192.168.10.0/24") == VPN_UNSUPPORTED);
    assert(parse(PROFILE "10.77.0.3/24") == VPN_INVALID_PROFILE);
    assert(parse(PROFILE "0.0.0.0/0") == VPN_UNSUPPORTED);
    assert(parse(PROFILE "10.77.0.1/32, 10.77.0.3/32") == VPN_UNSUPPORTED);
    assert(parse(PROFILE "::/0") == VPN_UNSUPPORTED);
    assert(parse(PROFILE "10.77.0.2/32") == VPN_INVALID_PROFILE);
    assert(parse(PROFILE "10.77.0.1/32\n[Peer]") == VPN_UNSUPPORTED);
    assert(parse(PROFILE "10.77.0.1/32\nPersistentKeepalive=65536") == VPN_INVALID_PROFILE);
    assert(parse(PROFILE "10.77.0.1/32\nPersistentKeepalive=180") == VPN_UNSUPPORTED);
    assert(parse(PROFILE "10.77.0.1/32\nEndpoint=server:1234") == VPN_INVALID_PROFILE);
    assert(parse(PROFILE "10.77.0.1/32\nPresharedKey=" A) == VPN_INVALID_PROFILE);
    assert(parse("[Interface]\nPrivateKey=bad\n") == VPN_INVALID_PROFILE);
    assert(parse("[Interface]\nPostUp=anything") == VPN_UNSUPPORTED);
    assert(parse("[Interface]\nDNS=1.1.1.1") == VPN_UNSUPPORTED);
    assert(parse("[Interface]\n[Peer]\nEndpoint=vpn..test:53") == VPN_INVALID_PROFILE);
    assert(parse("[Interface]\n[Peer]\nEndpoint=10.0.0.1:0") == VPN_INVALID_PROFILE);
    assert(parse("[Interface]\n[Peer]\nEndpoint=257.0.0.1:1234") == VPN_INVALID_PROFILE);
    assert(parse("[Interface]\n[Peer]\nEndpoint=10.0.0.1:1234") == VPN_INVALID_PROFILE);
    char nul[] = PROFILE "10.77.0.1/32\0x";
    assert(wg_parse(&c, nul, sizeof nul - 1) == VPN_INVALID_PROFILE);

    uint32_t local = 0x0a4d0002, peer = 0x0a4d0001, endpoint = 0xc0000201;
    uint32_t lan = 0xc0a80123, subnet = 0xffffff00;
    assert(wg_route_ok(local, peer, UINT32_MAX, endpoint, lan, subnet));
    assert(wg_route_ok(local, peer & subnet, subnet, endpoint, lan, subnet));
    assert(!wg_route_ok(local, peer, UINT32_MAX, peer, lan, subnet));
    assert(!wg_route_ok(local, peer, UINT32_MAX, local, lan, subnet));
    assert(!wg_route_ok(local, peer & subnet, subnet, peer, lan, subnet));
    assert(!wg_route_ok(local, lan, UINT32_MAX, endpoint, lan, subnet));
    assert(!wg_route_ok(lan, peer, UINT32_MAX, endpoint, lan, subnet));
    assert(!wg_route_ok(local, lan & 0xffff0000, 0xffff0000, endpoint, lan, subnet));

    wg_progress_t progress = {0};
    assert(wg_progress(&progress, 0, false, false) == VPN_STARTING);
    assert(wg_progress(&progress, 1000, true, false) == VPN_STARTING);
    assert(wg_progress(&progress, 2000, false, true) == VPN_STARTING);
    assert(wg_progress(&progress, 30000000, false, true) == VPN_TIMEOUT);
    progress = (wg_progress_t){0};
    assert(wg_progress(&progress, 1000, true, true) == VPN_CONNECTED);
    assert(wg_progress(&progress, 70000000, true, true) == VPN_CONNECTED);
    assert(wg_progress(&progress, 71000000, false, true) == VPN_STARTING);
    assert(wg_progress(&progress, 101000000, false, true) == VPN_TIMEOUT);
    return 0;
}
