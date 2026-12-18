# Experimental VPN for Cardputer ADV

The normal firmware builds offline without MicroLink and reports OS_VPN_UNAVAILABLE.
For the experimental build, activate ESP-IDF 6.1.1 with Python 3.12 or newer and run
the following from the project root. Use a fresh build directory so existing SDK
configuration does not override the experimental defaults.

```sh
python tools/vpn/prepare.py
IDF_COMPONENT_MANAGER=0 idf.py -B build/vpn -DSUMIOS_VPN=ON build
```

The first command downloads [MicroLink 2.3.0](https://github.com/CamM2325/microlink/tree/ebfd26ac770422f84492756efc298a11363d0f30)
and [cJSON 1.7.19](https://github.com/DaveGamble/cJSON/tree/v1.7.19).
It verifies both archive digests, reuses cached archives and recreates the two generated
component directories under build/vpn-deps. It adapts the NVS partition name, turns off
MicroLink logging, sizes WireGuard for six peers, reduces queues and retains one relay
per region. Include the MicroLink, wireguard-lwip, x25519 and cJSON notices from LICENSES
when distributing binaries.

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
keys from an authenticated handshake and a live lwIP interface. It does not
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
* Endpoint accepts IPv4 or a DNS name resolved through existing Wi-Fi DNS
  on connect. Reconnect to refresh it. The upstream transport excludes
  100.64.0.0/10 endpoints. The tunnel MTU is 1280. IPv6, /0, multiple routes,
  independent remote subnets, profile DNS settings, scripts and other
  directives are unsupported. The device keeps Wi-Fi as its default route.
  There is no kill switch. During setup, link loss or disconnection ordinary
  traffic can leave over Wi-Fi.
* The card contains plaintext secrets. Never share the file or place copies
  elsewhere on the card. Only use trusted native code. Runtime buffers are
  cleared after use, and the VPN service does not copy WireGuard credentials
  into NVS. A timestamp floor persists for replay protection. Forget applies
  to Tailscale only. Retire a WireGuard identity by revoking it at the peer
  and removing the local profile.

## OpenVPN profile check

The OpenVPN option reads `/vpn/client.ovpn` (up to 16384 bytes) locally.
It checks the structure of a self-contained client profile only. There is
no OpenVPN tunnel, authentication, DNS lookup or execution of scripts.
An unsupported result does not certify the profile or its credentials.

## Tailscale scope and limits

* This is a third-party beta client. Only tailnet IPv4 addresses use its lwIP interface
  (100.64.0.0/10). Internet traffic keeps its normal Wi-Fi route. There is no exit node,
  subnet routing, MagicDNS service or guarantee that traffic stays in a tunnel if VPN stops.
* The device uses interactive sign-in, Noise with the upstream pinned Tailscale server
  public key for coordination, verified TLS for DERP and inbound ACL enforcement.
  The experimental firmware disables crash dumps and the MicroLink web server.
  Portal and VPN are mutually exclusive. Only the app with ID vpn can use the SDK calls.
  This check assumes trusted native apps, which share the firmware address space.
* Machine identity persists in the settings partition in ordinary NVS. Anyone able
  to read the flash may recover it. Disconnect keeps the identity. Forget clears
  local namespaces, which does not revoke the device in the Tailscale admin console
  or securely wipe old flash pages. Remove the node there as well when retiring it.
* Tailscale supports up to six peers at a time on this device. If more than six
  other devices are active, the peer you want may have no slot and be unreachable.
  The peer count can include cached devices that are offline.
* Use a small test tailnet. Streaming map buffers grow on demand, with a 64 KiB JSON
  limit. A parsed map, TLS and packet buffers must also fit in RAM. Even smaller maps
  can exhaust the heap. Stop streaming audio and disable Bluetooth before testing.
  Startup waits up to 25 seconds for 96 KiB plus the 16 KiB radio reserve after
  Wi-Fi connects. Daily update checks resume after VPN shutdown.
  An unsuccessful initial login or reconnect times out after about five minutes.
  Loss of Wi-Fi stops the session. Connect again after Wi-Fi returns.

## Tests

Run the SDK authorization, parser, route and handshake state tests offline.
These checks do not establish a WireGuard session.

```sh
sh tools/vpn/test.sh
```

After preparing the pinned dependencies, run the map tests offline with a host
C compiler supporting AddressSanitizer and UndefinedBehaviorSanitizer. They use
synthetic frames to check buffer growth, trimming, partial reads and DERP parsing.
The region test also verifies that a truncated map or allocation failure leaves the
relay table intact and an unreadable update clears stale rules for new connections.

```sh
python3 -B tools/vpn/test_buffers.py
python3 -B tools/vpn/test_regions.py
```

For a separately authorized device test, use an isolated test account and a trusted
Wi-Fi network. Check that Connect fails while Portal is active, then close Portal.
Connect from the VPN app. Open the private https://login.tailscale.com/ link directly
on a trusted device, verify the displayed node and authorize it. Keep the link and
QR code out of recordings and logs. Verify that Portal remains unavailable.
Check the node's IPv4 address against the admin console. From an allowed peer,
send an ordinary ICMP ping to this address and verify replies. A connected state
checks registration and interface readiness only.
Disconnect and check the replies stop. Reconnect and verify the same identity returns.
Repeat while observing free heap and largest block, including cancellation during login.
Finally forget the test identity and remove the test device in the admin console.
