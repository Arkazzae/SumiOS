# VPN for Cardputer ADV

WireGuard runs on SumiOS's own client. How it works, what it costs and how it is tested against
other implementations is in [the services README](../../targets/s3/svc/README.md#vpn). Tailscale
is not ported and the app reports it as unsupported. The packaged board does not link the VPN
yet, and Wi-Fi cannot be joined there yet.

## Direct WireGuard

Prepare the card locally on a trusted computer. Create a plain text file named
`/vpn/wg0.conf` (maximum 4096 bytes). Replace the two bracketed placeholders
with the correct Base64 credentials and use your own server, port and addresses.
The peer must already accept the Cardputer's public key and tunnel address.

```ini
[Interface]
Address = 10.77.0.2/32
PrivateKey = <device-private-key>

[Peer]
PublicKey = <server-public-key>
Endpoint = vpn.example.test:51820
AllowedIPs = 10.77.0.1/32
PersistentKeepalive = 25
```

Open VPN, select WireGuard and connect. A connected state requires session
keys from an authenticated handshake and a live tunnel interface. It does not
guarantee that a service behind the peer is reachable. The initial handshake
times out after 30 seconds. Disconnect before switching modes. Closing the
app leaves the session running.

* One IPv4 interface and one peer. Optional `PresharedKey` in the peer section.
  Keys must be 32 bytes encoded as canonical Base64. Keepalive defaults to
  off and accepts 0–120 seconds. UDP uses an ephemeral source port.
* Use private RFC 1918 addresses. A single remote /32 is routed as a
  point-to-point destination. For a connected subnet, use its network address,
  e.g. `AllowedIPs = 10.77.0.0/24`. Prefixes /16–/31 must contain the local
  address and match the interface prefix unless the interface uses /32.
  Overlap with Wi-Fi or the outer endpoint is refused.
* Endpoint accepts IPv4 or a DNS name, resolved on connect. Reconnect to
  refresh it. The tunnel MTU is 1420. IPv6, /0, multiple routes, independent
  remote subnets, profile DNS settings, scripts and other directives are
  unsupported. There is no kill switch. During setup, link loss or
  disconnection ordinary traffic can leave outside the tunnel.
* The card contains plaintext secrets. Never share the file or place copies
  elsewhere on the card. Apps do not see the file or the keys. Retire a
  WireGuard identity by revoking it at the peer and removing the local profile.

## OpenVPN profile check

The OpenVPN option reads `/vpn/client.ovpn` (up to 16384 bytes) locally.
It checks the structure of a self-contained client profile only. There is
no OpenVPN tunnel, authentication, DNS lookup or execution of scripts.
An unsupported result does not certify the profile or its credentials.

## Tests

Run the SDK authorization, parser, route and handshake state tests offline.
These checks do not establish a WireGuard session.

```sh
sh tools/vpn/test.sh
```
