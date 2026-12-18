/* Compile with components/vpn/openvpn.c, -Icomponents/vpn/include and -Icomponents/vpn.
 * The PEM payloads are deliberately synthetic: this tests the profile grammar only. */
#include "profile.h"
#include <assert.h>
#include <string.h>

#define CA_BLOCK "<ca>\n-----BEGIN CERTIFICATE-----\nQUJD\n-----END CERTIFICATE-----\n</ca>\n"
#define CERT_BLOCK "<cert>\n-----BEGIN CERTIFICATE-----\nQUJD\n-----END CERTIFICATE-----\n</cert>\n"
#define KEY_BLOCK "<key>\n-----BEGIN PRIVATE KEY-----\nREVG\n-----END PRIVATE KEY-----\n</key>\n"
#define COMMON "client\r\ndev tun\nproto udp\nremote-cert-tls server\n"
#define AUTH "auth-user-pass\n" CA_BLOCK
#define REMOTE "remote vpn.example.test 1194\n"
#define PROFILE COMMON REMOTE AUTH

static vpn_state_t check(const char *text, size_t n)
{
    char copy[16385] = {0};
    assert(n < sizeof copy);
    memcpy(copy, text, n);
    vpn_state_t state = vpn_openvpn_profile(copy, n);
    assert(state == VPN_INVALID_PROFILE || state == VPN_UNSUPPORTED);
    return state;
}

#define GOOD(s) assert(check(s, sizeof(s) - 1) == VPN_UNSUPPORTED)
#define BAD(s) assert(check(s, sizeof(s) - 1) == VPN_INVALID_PROFILE)

int main(void)
{
    GOOD(PROFILE);
    GOOD("# comment\n\tclient\ndev   tun\nproto tcp-client\nremote\t192.0.2.1 65535\n"
         "remote-cert-tls server\nnobind\n" CA_BLOCK KEY_BLOCK CERT_BLOCK);
    BAD("");
    BAD(COMMON REMOTE);
    BAD(REMOTE AUTH);
    BAD(COMMON AUTH "remote 999.0.0.1 1194");
    BAD(COMMON AUTH "remote vpn..invalid 1");
    BAD(COMMON AUTH "remote -vpn.test 1");
    BAD(COMMON AUTH "remote https://vpn.test 443");
    BAD(COMMON AUTH "remote vpn.test 0");
    BAD(COMMON AUTH "remote vpn.test 65536");
    BAD(COMMON AUTH "remote vpn.test +1194");
    BAD(COMMON AUTH "remote vpn.test 1194 extra");
    BAD(PROFILE REMOTE);
    BAD(PROFILE "dev tap");
    BAD(PROFILE "proto tcp-server");
    BAD(PROFILE "up /tmp/run");
    BAD(PROFILE "plugin evil");
    BAD(PROFILE "config other.ovpn");
    BAD(PROFILE "auth-user-pass credentials");
    BAD(PROFILE "script-security 2");
    BAD(PROFILE "ca file.pem");
    BAD(PROFILE "\0up run");
    BAD(PROFILE "verb 1\rdown run");
    BAD(PROFILE CERT_BLOCK);
    BAD(PROFILE KEY_BLOCK);
    BAD(PROFILE "<key>\n</cert>");
    BAD(PROFILE "<tls-auth>\ninvalid\n</tls-auth>");
    BAD(COMMON REMOTE "auth-user-pass\n<ca>\n-----BEGIN CERTIFICATE-----\nQU?D\n"
        "-----END CERTIFICATE-----\n</ca>");
    BAD(COMMON REMOTE "auth-user-pass\n<ca>\n-----BEGIN CERTIFICATE-----\nQUJD\n"
        "-----END CERTIFICATE-----\n</key>");
    char large[16386] = PROFILE;
    memset(large + sizeof(PROFILE) - 1, ' ', sizeof large - sizeof(PROFILE));
    assert(vpn_openvpn_profile(large, 16385) == VPN_INVALID_PROFILE);
    assert(vpn_openvpn_profile(large, 16384) == VPN_INVALID_PROFILE);
    large[16384] = 0;
    assert(vpn_openvpn_profile(large, 16384) == VPN_UNSUPPORTED);
    assert(vpn_openvpn_profile(NULL, 4) == VPN_INVALID_PROFILE);
    for (size_t n = 0; n < sizeof(PROFILE) - 2; n++)
        assert(check(PROFILE, n) == VPN_INVALID_PROFILE);
    return 0;
}
