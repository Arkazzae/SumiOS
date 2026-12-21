# USB Portal on the native ESP32-S3 build

The experimental `make s3-apps` build can pair with a browser or the
[sumi command line](../../../tools/sumi/README.md) over one USB cable.
It has its own USB Ethernet, IPv4, TCP and HTTP implementation. Building
it requires no ESP-IDF, FreeRTOS, TinyUSB, lwIP, Node or external page assets.

**Only the simulated USB host has been tested.** The steps below describe
the intended behavior on a Cardputer ADV. Use a test card, a trusted
computer with a CDC-NCM driver and a USB data cable. This link uses
plaintext HTTP. Keep the computer's connection sharing turned off.

## Transfer a file

1. Close serial tools. On the native desktop, open System, press C
   for microSD and press P. The serial port gives way to USB Ethernet.
   The host has 30 seconds to activate the data interface.
2. Open `http://192.168.77.1` on the computer. Alternatively, use the
   local name once it appears on the screen. Enter the six digits on
   the Cardputer. A successful pairing changes the code.
3. Open a folder, select a file to download, or upload a file with a
   new name. The browser lists 20 entries at a time. An unfinished
   upload stays out of the directory. Existing files are preserved.
4. Sign out to end one session. Esc on the Cardputer ends every session,
   clears the working buffers and returns to microSD. G0 returns home.
   The host may assign a different name to the restored serial port.

For a terminal, run these commands from the repository root with the
Portal open and a disposable `example.txt` in the current folder.

```sh
python3 -BS tools/sumi/sumi.py pair 192.168.77.1
python3 -BS tools/sumi/sumi.py status
python3 -BS tools/sumi/sumi.py ls /
python3 -BS tools/sumi/sumi.py put example.txt /example.txt
python3 -BS tools/sumi/sumi.py get /example.txt copy.txt
python3 -BS tools/sumi/sumi.py logout
```

The device keeps sessions in RAM. Pair again on the next visit. The
CLI stores its token in the usual local configuration file. For pinned
app installation, leave the Portal and press U on the microSD screen
to use [serial transfer](../transfer.md).

## Scope

* [The NCM function](../usb/ncm.c) uses the [shared controller](../usb/otg.c),
  one control interface, two data alternates and 16-bit network transfer
  blocks. Its 2048-byte limit and format negotiation follow the
  [USB-IF NCM specification](https://www.usb.org/sites/default/files/NCM11.pdf).
  Interrupt endpoint 0x81 announces link speed and status. Bulk endpoints
  0x02 and 0x82 carry Ethernet. The experimental descriptor retains
  `303a:4000` from the USB Portal prototype. Verify IDs before distribution.
* [The link](link.c) puts the cable on the shared [IPv4 stack](../ip/README.md)
  as a private link. It offers one DHCP lease at `192.168.77.2/30`
  without a gateway or DNS server, and answers local mDNS for
  `sumi.local`. A private link accepts only its own /30 and never routes
  past it. There is no IP forwarding, Internet service or Wi-Fi.
* [TCP](../ip/tcp.c) listens on port 80 with three connections. Each has
  1460-byte receive and transmit buffers, so at most one segment is in
  flight. Each connection carries one HTTP request. The answer leaves
  with the ACK of the request. The [scheduler](../runtime.c) polls USB
  during the foreground session. The network state takes 59,116 of the
  65,536 bytes in the page it shares with apps, shell graphics and
  package staging.
* [HTTP](http.c) supports the embedded English and Polish page, hello,
  pairing, status, logout, directory listings and file GET and PUT.
  Uploads need a length. Renaming, overwriting, deleting, app windows,
  remote control, system updates and the browser Store are unavailable.
  The [full Portal](../../../docs/portal.md) still uses the release stack.
* The native code shares SumiOS [pairing](../../../components/portal/src/auth.c),
  [request checks](../../../components/portal/src/request.c) and
  [path rules](../../../components/portal/src/path.c). Three wrong codes
  trigger a delay. A failed random source or lost active link ends the
  session. The page carries one script with a build-time CSP digest.

## Tests

`make test-s3-host` exercises [USB negotiation and framing](../tests/test_ncm.c).
The [stack's own tests](../ip/README.md#tests) run there too.
A [local peer](../tests/test_net.py) sends Ethernet through the simulated
controller and verifies checksums, pairing, refusal of invalid requests,
retransmission, interrupted uploads and CLI transfers on a FAT32 fixture.
The tests never connect to the host's network or a physical card.

`make test-s3-apps` boots [a separate QEMU disk](../boot/portal_session.c),
opens the Portal through the keyboard, pairs over USB, checks code rotation
and exits before the last reply is acknowledged. The packager rejects the
test USB controller and deterministic random source in board images.
Physical enumeration, host compatibility, transfer rates and reconnecting
USB Serial/JTAG still require hardware testing.
