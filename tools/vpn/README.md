# Experimental Tailscale node for Cardputer ADV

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
MicroLink logging, sizes WireGuard for three peers, reduces queues and retains one relay
per region. Include the MicroLink, wireguard-lwip, x25519 and cJSON notices from LICENSES
when distributing binaries.

## Scope and limits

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
* Use a small test tailnet. Streaming map buffers grow on demand, with a 64 KiB JSON
  limit. A parsed map, TLS and packet buffers must also fit in RAM. Even smaller maps
  can exhaust the heap. Stop streaming audio and disable Bluetooth before testing.
  Startup waits up to 25 seconds for 96 KiB plus the 16 KiB radio reserve after
  Wi-Fi connects. Daily update checks resume after VPN shutdown.
  An unsuccessful initial login or reconnect times out after about five minutes.
  Loss of Wi-Fi stops the session. Connect again after Wi-Fi returns.

## Tests

Run the SDK authorization test without a device, identity or network.

```sh
mkdir -p build
cc -std=c17 -Wall -Wextra -Werror -Icomponents/system/include -Icomponents/vpn/include \
  -Isdk/include tools/vpn/test_sdk.c components/system/src/vpn.c -o build/test-vpn-sdk
build/test-vpn-sdk
```

For a separately authorized device test, use an isolated test account and a trusted
Wi-Fi network. Check that Connect fails while Portal is active, then close Portal.
Connect from the VPN app. Open the private https://login.tailscale.com/ link directly
on a trusted device, verify the displayed node and authorize it. Keep the link and
QR code out of recordings and logs. Verify that Portal remains unavailable.
Check the node's IPv4 address against the admin console. From an allowed peer,
send an ordinary ICMP ping to this address and verify replies. A connected state
checks registration and interface readiness only. A peer count includes cached peers.
Disconnect and check the replies stop. Reconnect and verify the same identity returns.
Repeat while observing free heap and largest block, including cancellation during login.
Finally forget the test identity and remove the test device in the admin console.
