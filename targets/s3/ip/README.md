# IPv4 stack for the native ESP32-S3 build

This directory holds a small IPv4 stack in freestanding C. It has no
heap, no threads and no blocking calls. The caller owns every buffer
and connection, and a cooperative scheduler polls the stack. The
[Portal](../net/README.md) uses it, by cable and over Wi-Fi. The
[service layer](../svc/README.md) runs on it in the QEMU service test and,
behind `S3_SERVICES`, in the packaged Cardputer firmware. The
[Wi-Fi manager](../wifi/README.md#manager) attaches a second link, the
only one that may carry services: the cable is private and carries no
Internet by design. No firmware service
uses the stack yet. Tests cover the client features.

## Parts

* [The core](core.c) handles Ethernet II, ARP (RFC 826), IPv4 (RFC 791,
  RFC 1122), ICMP echo (RFC 792) and UDP (RFC 768). The ARP
  cache has 8 entries. Learned entries live 5 minutes. A request repeats
  every second and gives up 3 seconds after the last use. Static entries
  never expire. Private links accept only senders on their own subnet
  and never route past it. Other links use their gateway for
  destinations that are not on the link.
* [TCP](tcp.c) follows RFC 9293. It supports passive and active open
  and simultaneous open and close. It negotiates the MSS and sends 1460.
  RFC 6298 sets the retransmission timer: 1 s minimum, 60 s maximum,
  Karn's rule and the 3 s rule after a repeated SYN. Initial sequence
  numbers come from RFC 6528: a SHA-256 of a secret and the four-tuple,
  plus a 4 µs clock. Congestion control is RFC 5681 with fast
  retransmit on the third duplicate ACK. The sender uses Nagle unless
  `ip_tcp_nodelay` turns it off. RFC 5961 checks RST, SYN and ACK
  numbers. Zero windows get probes with backoff. TIME-WAIT lasts 60 s
  in a table of 8 entries and ignores RST (RFC 1337).
* [DHCP](dhcp.c) is an RFC 2131 client: discover, offer, request, ack,
  renew at T1, rebind at T2, NAK and expiry. It keeps the router, the
  mask and up to two DNS servers.
* [DNS](dns.c) is an RFC 1035 stub resolver for A records over UDP. It
  follows up to 8 CNAMEs, uses a random ID and source port for each
  attempt (RFC 5452) and tries each server with 1, 2 and 4 s timeouts.
  A 4-entry cache respects TTLs up to one day. Names are checked
  before they are sent.
* [SNTP](sntp.c) is an RFC 4330 client. It sends a random transmit
  timestamp and accepts only a server reply that echoes it. The reply
  must have a valid stratum and leap indicator, a nonzero transmit time
  and a date after 2024. A kiss-o'-death ends the request.
  `s3_wall_set_us` in [civil.c](../civil.c) takes the result.
* A link marked `tunnel` carries bare IPv4 packets with its own MTU,
  as [WireGuard](../svc/README.md#vpn) needs. It routes only its own
  network and is never the default route. It has no ARP, broadcast,
  group or directed traffic and is never polled: its owner hands
  packets in with `ip_deliver`. TCP announces and accepts an MSS that
  fits the link's MTU. `ip_udp_space` and `ip_udp_commit` let a caller
  build a datagram in place in the driver's frame. `ip_detach` removes
  a link and aborts what used it.
* [OpenCores Ethernet](opencores.c) is the MAC that Espressif QEMU
  emulates with `-nic model=open_eth`. Only the QEMU test uses it. The
  packager rejects it in board firmware.

## API

[ip.h](ip.h) is the interface. A program does this:

1. Fill an `ip_link_t` with the driver's three functions and MAC.
   `buffer` returns a transmit buffer or NULL while busy. `submit`
   sends it without blocking. `receive` returns the next frame.
2. Call `ip_init` with a 32-byte seed from a strong source, then
   `ip_attach` and `ip_configure`, or let `dhcp_start` configure the link.
3. On each scheduler turn, call `ip_input`, do its own work, then call
   `ip_output`. An answer written in between leaves in the same segment
   as its ACK. `ip_wait` says how long the stack can sleep.

UDP sockets and TCP connections are caller-owned structures.

* `ip_tcp_connect` opens a connection.
* `ip_tcp_listen` hands incoming SYNs to free connections from a pool. With
  `near` set it hears only hosts of the link's own subnet.
* `ip_tcp_read`, `ip_tcp_peek` and `ip_tcp_consume` take received bytes.
  The receive window follows the free space in the caller's buffer.
* `ip_tcp_write` and `ip_tcp_space` with `ip_tcp_commit` queue bytes.
* `ip_tcp_events` reports readable, writable, end of input and done.
* `ip_tcp_shutdown` sends FIN after the queued data. `ip_tcp_close`
  also discards further input and keeps the window at the buffer's size.
  `ip_tcp_abort` sends RST. `ip_tcp_leave` frees a closed connection whose
  FIN is acknowledged and lets TIME-WAIT answer the peer's.
* `ip_tcp_deadline` ends a connection at a given time with
  `IP_ETIMEDOUT`.
* After the connection is done, `ip_tcp_error` tells why and
  `ip_tcp_release` frees it for reuse.

Nothing blocks. A call that cannot finish returns `IP_AGAIN` or a short
count.

To run [TLS](../tls/README.md) on a connection, ask for `TLS_SEND` bytes
of room before `tls_poll` or `tls_write`. Pass the bytes from
`ip_tcp_peek` to `tls_read`, then call `ip_tcp_consume` with its result.
[test_ip_tls.c](../tests/test_ip_tls.c) and the
[QEMU probe](../../../tests/device/ip_qemu/probe.c) do exactly this.

## Memory

Sizes for the Xtensa build at `-Os`:

| Item | Bytes |
| --- | ---: |
| `ip_stack_t`, with 8 ARP and 8 TIME-WAIT entries | 504 |
| `ip_tcp_t`, without its buffers | 124 |
| `ip_udp_t`, `ip_listen_t` | 20 each |
| `ip_link_t` | 36 |
| `dhcp_t` | 104 |
| `dns_t`, with the cache / `dns_query_t` | 1,084 / 560 |
| `sntp_t` | 72 |

| Code and constants | Bytes |
| --- | ---: |
| core.c | 4,476 |
| tcp.c | 6,568 |
| dhcp.c | 2,559 |
| dns.c | 2,844 |
| sntp.c | 956 |
| opencores.c, QEMU only | 655 |

A connection also needs the receive and transmit buffers its owner
passes in. Any sizes work. The stack holds no static data. The Portal
puts its whole network state in the 64 KiB shared page: 59,208 bytes
with the USB function, [eight connections](../net/README.md#connections)
and their HTTP state. An app that runs while the stack is up owns that page,
so a client stack for apps needs memory of its own.

`IP_LINKS` (2), `IP_TCP_MAX` (10), `IP_TIME_WAIT` (8) and `IP_ARP` (8)
can be changed at build time. `IP_TCP_MAX` limits open connections. A
connect beyond it returns `IP_EFULL`.

## Not supported

* IPv6, IP options on output, fragmentation and reassembly. Every
  fragment is dropped and counted in `stats.fragments`. Packets are
  sent with DF set and are at most 1500 bytes.
* Forwarding between links. ICMP other than echo. No ICMP errors are
  sent or used.
* TCP window scaling, SACK, timestamps and urgent data. Out-of-order
  segments are dropped with a duplicate ACK, and the peer resends them.
  The receive window is at most 65,535 bytes.
* DHCP DECLINE, RELEASE and INIT-REBOOT, and address conflict checks.
* DNS over TCP, negative caching, AAAA and other record types. A
  truncated answer fails with `DNS_ETRUNCATED`.
* NTP authentication and clock slewing. SNTP sets the time in one step.

## Echo and neighbours

* `ip_echo_open` turns an `ip_udp_t` into an echo socket for one link and
  `ip_echo_send` sends an ICMP echo request (RFC 792). The socket has port
  0, which no datagram matches. It gets every echo reply of its link that
  has a right checksum. The caller compares the identifier, the sequence
  number, the sender and the data, and keeps the time. `ip_udp_close`
  closes it.
* `ip_neighbour` tells the MAC of a host on the link's subnet from the ARP
  cache. It asks nobody. `ip_way` tells the link for an address.
* `ip_udp_forget` closes every socket inside a piece of memory without
  touching it, for memory whose owner can no longer close them.

They add 569 bytes to `core.c`. [test_ip_core.c](../tests/test_ip_core.c)
covers them.

## Tests

`make test` builds the host tests with AddressSanitizer and UBSan:

* [test_ip_core.c](../tests/test_ip_core.c): the RFC 1071 checksum
  example, ARP answers, retries, expiry and static entries, routing
  limits, echo, input checks, UDP and multicast, and 200,000 random or
  damaged frames.
* [test_ip_tcp.c](../tests/test_ip_tcp.c): a scripted peer for
  handshakes, ISNs, RTO values, loss, fast retransmit, zero windows,
  the receive window, challenge ACKs, RST in every state, simultaneous
  open and close, TIME-WAIT, retry limits and deadlines. Then two stacks
  move data both ways over a wire that loses, duplicates, reorders and
  damages frames, followed by 60,000 random segments.
* [test_ip_tls.c](../tests/test_ip_tls.c): the TLS client on this TCP
  against OpenSSL on a second stack, with 0, 5 and 15 % loss.
* [test_ip_dhcp.c](../tests/test_ip_dhcp.c),
  [test_ip_dns.c](../tests/test_ip_dns.c) and
  [test_ip_sntp.c](../tests/test_ip_sntp.c): simulated servers, RFC
  examples, timers, wrong or forged replies, and random messages.
* [test_net.py](../tests/test_net.py) runs the Portal on the stack.

`make test-s3` and `make test-s3-apps` also run the
[QEMU test](../../../tests/device/ip_qemu/run.py). A small image boots on
the `esp32s3` machine with `-nic user,model=open_eth,restrict=on`. It
gets a lease from slirp's DHCP server and sends 256 KiB each way to a
local server through `guestfwd`, checking SHA-256. Then it completes a
TLS handshake and a request against `openssl s_server` on 127.0.0.1.
slirp is a separate TCP/IP implementation, so this test checks the
stack against a peer it was not written with. Without QEMU or
`openssl`, the test is skipped.

`restrict=on` keeps the guest away from the host's network and the
Internet. It also drops the guest's UDP to slirp's DNS and NTP
addresses. Without it, slirp would forward DNS to the host's real
resolvers.

The [QEMU service test](../../../tests/device/svc_qemu/run.py) runs DHCP,
DNS, SNTP and TLS together under the Weather service, still with
`restrict=on`. QEMU's network there is a hub: the guest's MAC, slirp and
a UDP socket on 127.0.0.1. The runner answers ARP for a test resolver at
10.0.2.53 and relays its DNS and SNTP datagrams to servers on 127.0.0.1,
so the client side sends real UDP and nothing reaches a real resolver
or time server. See the [service README](../svc/README.md#weather-on-the-native-image).
