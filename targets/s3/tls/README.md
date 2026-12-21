# TLS for the native ESP32-S3 build

This folder holds a small TLS 1.3 and TLS 1.2 client for outbound
connections from the freestanding build, and a TLS 1.3 [server](#server)
for the Portal over Wi-Fi. Neither needs ESP-IDF, FreeRTOS, mbed TLS or
a heap. The client is meant to replace mbed TLS and the ESP-IDF
certificate bundle for the services the release firmware talks to, the
server to replace `esp_https_server`.
**Neither is linked into the firmware yet.** The [service
layer](../svc/README.md) uses the client on host fibers. QEMU tests run
a request over the [IPv4 stack](../ip/README.md) through slirp and serve
a page from the native image to `openssl s_client`. No device image
reaches a server or a browser with them today.

## What the client supports

* [TLS 1.3](https://www.rfc-editor.org/rfc/rfc8446.html) with
  `TLS_AES_128_GCM_SHA256`, `TLS_AES_256_GCM_SHA384` and
  `TLS_CHACHA20_POLY1305_SHA256`. The first key share is X25519. A
  HelloRetryRequest may ask for P-256 or P-384 and may carry a cookie.
  A KeyUpdate from the server is followed, and answered when it asks.
* [TLS 1.2](https://www.rfc-editor.org/rfc/rfc5246.html) with ECDHE only:
  ECDHE-ECDSA and ECDHE-RSA with AES-128-GCM, AES-256-GCM and
  ChaCha20-Poly1305 (RFC 5289, RFC 7905). The client sends the extended
  master secret (RFC 7627) and an empty renegotiation_info (RFC 5746).
  It refuses a HelloRequest, so a connection never renegotiates. A 1.2
  answer carrying the RFC 8446 downgrade marker is refused. No CBC, no
  RSA key exchange and no static DH.
* Groups X25519, P-256 and P-384 in both versions.
* Server signatures: ECDSA P-256 with SHA-256, P-384 with SHA-384,
  RSA-PSS with SHA-256, SHA-384 and SHA-512, and in TLS 1.2 also
  PKCS#1 v1.5 with the same hashes. RSA keys of 2048 to 4096 bits.
* SNI for DNS names. ALPN `http/1.1` when the caller asks for it.
* Mutual TLS in both versions with an RSA or P-256 key. [PEM](cert.c)
  is decoded in place. Keys may be PKCS#1, SEC1 or unencrypted PKCS#8.
  Encrypted keys return `TLS_PEM_ENCRYPTED`, so an app can say so.
  Every RSA signature is checked against the public key before it
  leaves, against faults in the CRT step.
* Crypto from the [shared folder](../crypto): SHA-384 and SHA-512, AES
  with GCM, and P-256 and P-384 for ECDH, ECDSA signing and checking.
  The same P-256 code can serve BLE Secure Connections and WPA3-SAE.
  The `_soft.c` files are the places where the S3's SHA, AES and RSA
  blocks can take over. They hold no register code yet.
* Long work runs in budgeted steps: X25519, P-256 and P-384, RSA
  signing and checking, and every signature on the path. Each
  `tls_poll` does at most `TLS_BUDGET` units of work, so the cooperative
  scheduler keeps running. Secret scalars and keys go through
  constant-time code.
* One connection per `tls_client_t`. The caller owns TCP, timeouts and
  buffers. `tls_poll` makes output, `tls_read` takes input, `tls_write`
  seals up to 483 bytes per record and `tls_close` sends close_notify.

## Trust

The caller passes a `tls_peer_t` with the host name, the current time
and what to trust: the built-in roots, one extra CA certificate, SHA-256
pins of CA certificates, or any mix of these. The extra CA may come as
PEM through `tls_pem`.

The built-in roots are the 38 names of the ESP-IDF common bundle that
the release uses (`CONFIG_MBEDTLS_CERTIFICATE_BUNDLE_DEFAULT_CMN`),
minus 5 that Mozilla has since dropped: 33 roots, listed in
[names.txt](roots/names.txt). [roots.py](roots.py) turns
[mozilla.crt](roots/mozilla.crt) into a table of subject names and
public keys, 12,840 bytes of flash. The input is checked in with its
source, date and the MPL-2.0 notice
([licence](../../../LICENSES/Mozilla-CA-MPL-2.0.txt)). The build never
fetches it. Run `roots.py` on a newer curl `cacert.pem` to refresh it.

The [certificate check](cert.c) builds a path from the leaf to a trust
anchor over the certificates the server sent, in any order, up to six
server certificates long. Each link checks the signature (RSA PKCS#1
v1.5 and PSS with SHA-256, SHA-384 or SHA-512, ECDSA P-256 and P-384),
the validity dates in UTCTime or GeneralizedTime, `CA:TRUE` and
pathLenConstraint, `keyCertSign` and the `serverAuth` purpose. The
leaf needs a DNS name or IP address in subjectAltName that matches the
host, `digitalSignature` and `CA:FALSE`. The common name is never used.
A wildcard covers exactly one left-most label. Unknown critical
extensions and name constraints are refused. Built-in roots are trusted
as they are, without their own dates.

## The release Portal's certificate

The release Portal serves HTTPS over Wi-Fi with `esp_https_server` on
mbed TLS ([server.c](../../../components/portal/device/server.c),
`http_start`). Its identity is never made on the device:

* [portal-tls.sh](../../../tools/portal/portal-tls.sh) makes it on the
  user's computer with OpenSSL: a P-256 key (`openssl genpkey`, written
  as unencrypted PKCS#8 PEM) and a self-signed certificate signed with
  ECDSA-SHA256, valid 365 days, `CN=sumi.local`, `CA:FALSE`,
  `digitalSignature`, `serverAuth` and the names `sumi.local`,
  `sumi-2.local`, `sumi-3.local` plus an optional fixed IPv4 address.
  The script prints the SHA-256 fingerprint and never replaces an
  existing pair.
* The user copies both files to `/accounts/portal.crt` and
  `/accounts/portal.key` on the microSD. The device reads them with
  `profile_load` into a 6 KB work area, at most 3,071 bytes each, hands
  the PEM to mbed TLS and wipes the area. The key stays on the card.
* HTTPS is on when `portal.crt` exists, else the Portal serves plain
  HTTP and refuses the service API. Over USB it is always HTTP.
* Browsers do not trust the certificate. The user accepts the warning
  after comparing the fingerprint with the one the script printed
  ([docs/portal.md](../../../docs/portal.md)), and replaces the pair
  before it expires.
* mbed TLS runs with the ESP-IDF defaults, which leave TLS 1.3 off. The
  release Portal therefore speaks TLS 1.2 only, ECDHE-ECDSA with
  AES-GCM for current browsers. ChaCha20 is only built into the VPN
  variant.

## Server

[server.c](server.c) answers one TLS 1.3 connection per `tls_server_t`
with the identity the release Portal already has, so a device keeps the
certificate its user checked:

* `tls_identity_pem` decodes `portal.crt` and `portal.key` in place, as
  the card holds them. The key may be PKCS#8 or SEC1, as OpenSSL writes
  either. An encrypted key, a key that is not P-256, a certificate
  without a P-256 key and a pair that does not belong together each
  return their own code. The check computes d · G every time, so a key
  file carrying someone else's public half fails too. The certificate
  and key DER must stay in memory while the server runs, about 800
  bytes for a portal-tls.sh pair. Nothing is generated on the device,
  as in the release.
* [TLS 1.3](https://www.rfc-editor.org/rfc/rfc8446.html) with
  `TLS_AES_128_GCM_SHA256` and `TLS_CHACHA20_POLY1305_SHA256`, in the
  client's order of preference. X25519 or P-256: the server takes an
  X25519 share, else a P-256 share, else sends a HelloRetryRequest for
  the better group the client lists, once.
* The certificate's signature is `ecdsa_secp256r1_sha256`, made with
  the constant-time P-256 sign job of [ec.c](../crypto/ec.c). Its nonce
  is hedged: HMAC-SHA256 over a secret seed drawn for the connection,
  the private key and the hash to sign, as the client does for its own
  P-256 key. A weak seed alone still gives a nonce no one without the
  key can predict, and a repeated seed still gives a new nonce for each
  new hash.
* ALPN `http/1.1` when the client offers it, as browsers do next to
  `h2`. A client that offers only other protocols gets
  no_application_protocol. SNI is read past: the device has one name.
* The middlebox compatibility mode of appendix D.4: the session ID is
  echoed and one ChangeCipherSpec follows the ServerHello or the
  HelloRetryRequest. The client's ChangeCipherSpec records are dropped
  until its Finished.
* After the handshake: application data in both directions, the
  client's KeyUpdate (answered when asked), close_notify. A ClientHello,
  a NewSessionTicket or any other handshake message there ends the
  connection with unexpected_message, so there is no renegotiation.
* Records up to 2^14 bytes of plaintext. Over that, or a sealed record
  over 2^14 + 256 bytes, ends with record_overflow.
* Each failure leaves one alert record: in the clear before the client
  can read sealed records, sealed after. `tls_server_poll` returns it
  once, then -1.
* Work runs in budgeted steps as in the client: the key share, the
  shared secret and the signature. `tls_server_read` takes nothing while
  work or output waits.

What it leaves out, and why:

* **TLS 1.2.** The release accepts only TLS 1.2 (ECDHE-ECDSA with
  AES-GCM, ESP-IDF's defaults), but Chrome, Safari and Firefox all offer
  TLS 1.3 and take it whenever a server does. A 1.2 server would add a
  second key schedule, the PRF, the extended master secret and the
  renegotiation rules for no browser. The `sumi` command line talks
  plain HTTP over USB only. A TLS 1.2-only client gets protocol_version.
* **`TLS_AES_256_GCM_SHA384`.** Every browser offers AES-128-GCM, which
  RFC 8446 makes mandatory. Leaving it out keeps one SHA-256 transcript
  per connection.
* **P-384, X448, ML-KEM hybrids.** Every browser offers X25519 and
  P-256. The hybrid shares Chrome and Firefox send are over 1 KB; they
  are skipped and X25519 is taken from the same ClientHello.
* **RSA or P-384 certificates.** portal-tls.sh makes P-256 only.
* **Resumption, tickets, PSK and 0-RTT.** No ticket is ever issued, so
  a ClientHello with early_data or a cookie we never sent is refused.
  Each connection pays a full handshake: two X25519 or P-256
  multiplications for the key exchange and one P-256 signature.
* **Client certificates**, **record_size_limit** and
  **max_fragment_length.** Chrome sends neither size limit and may send
  full records, so the input buffer stays one full record, 16,640 bytes.

```c
static uint8_t crt[3072], key[3072]; /* read from /accounts, kept */
static tls_identity_t id;
tls_identity_pem(&id, crt, crt_size, key, key_size);

tls_server_begin(&s, &id, random64);
/* per step, as for the client: */
n = tls_server_poll(&s, out);         /* bytes to send, 0, or -1 */
used = tls_server_read(&s, in, size, on_data, context);
n = tls_server_write(&s, data, size, out); /* at most TLS_DATA bytes */
n = tls_server_close(&s, out);        /* close_notify */
```

### The Portal on HTTPS

The USB Portal stays on plain HTTP over the cable. [https.c](https.c)
is how its HTTP layer would sit on the server once Wi-Fi exists:
`https_step` runs one connection between an `ip_tcp_t` and a handler
with the shape of [net/http.c](../net/http.c), request bytes in like
`http_input`, answer bytes out like `http_output`, and a call that says
the answer is complete. [link.c](../net/link.c) would call it in place
of its plain `serve` for each client, with one `https_t` beside each
`http_t` and `vault_random` as the source of randomness. A record is
only made when TCP has room for a whole one, because a sealed record
cannot be made again. Deadlines stay with the caller. The [QEMU
probe](../../../tests/device/https_qemu/probe.c) serves its page this way.

## Limits

* No session resumption, early data, post-handshake client
  authentication or revocation checks. Tickets are read and dropped.
* The client needs the time. The release's mbed TLS is built without
  `MBEDTLS_HAVE_TIME_DATE` and ignores certificate dates, so a device
  without a set clock connects there but fails here.
* When a TLS 1.2 server leaves out the extended master secret, the
  client goes on with the RFC 5246 master secret, as mbed TLS does by
  default.
* Client keys are RSA with two primes of half the modulus, or P-256.
  P-384 client keys are refused.
* A handshake message cut across records must fit in one 16,640-byte
  buffer together with the next record.
* On failure the client clears its state and sends no alert. The caller
  closes the TCP connection.
* The server needs no clock and does not check its own certificate's
  dates. The user renews the pair before it expires, as
  with the release.

## Size

Built with the native flags (`-Os`, Xtensa GCC 15.2):

| File | .text | .rodata | .data | .bss |
|---|---:|---:|---:|---:|
| `aead.c` | 2,696 | 7 | 0 | 0 |
| `cert.c` | 8,883 | 283 | 0 | 0 |
| `client.c` | 9,761 | 621 | 0 | 0 |
| `server.c` | 6,352 | 280 | 0 | 0 |
| `https.c` | 704 | 0 | 0 | 0 |
| `curve.c` | 1,487 | 34 | 0 | 0 |
| `hash.c` | 1,294 | 71 | 0 | 0 |
| `rsa.c` | 3,004 | 577 | 0 | 0 |
| roots table | 0 | 12,840 | 0 | 0 |
| `crypto/` (AES, GCM, bn, EC, SHA-512) | 9,615 | 2,072 | 0 | 0 |

SHA-384 costs 1,407 bytes of code, 768 bytes of constants and a second
running transcript of 208 bytes in each connection.

`tls_client_t` takes 19,352 bytes: one 16,640-byte record buffer and
2,712 bytes of state. Two connections at once take 38.7 KB. Peak stack
from `-fstack-usage` and the call graph: `tls_poll` 2,544 bytes,
`tls_read` 2,416 plus the data callback, `tls_write` and `tls_close`
1,616, `tls_begin` 1,488.

`tls_server_t` takes 18,088 bytes: the same 16,640-byte record buffer
and 1,448 bytes of state, one SHA-256 transcript and no certificate
path. `https_t` is 18,096. Two connections at once take 36.2 KB, plus the
TCP buffers the caller gives each one and the identity, 12 bytes and its
DER. The server has no static data. Peak stack from `-fstack-usage` and
`-fcallgraph-info`: `tls_server_poll` 2,016 bytes (HKDF in the key
schedule), `tls_server_read` 1,808 plus the data callback,
`tls_server_write` 1,520, `tls_server_close` 1,424, `tls_identity_pem`
2,208 once at start (the d · G check), `https_step` 2,624 plus the
handler.

## Tests

`make test` runs these host programs with AddressSanitizer and UBSan.
They need the OpenSSL library and never leave 127.0.0.1.

* [Primitives](../tests/test_tls_interop.c) compare X25519,
  ChaCha20-Poly1305, HMAC, HKDF-Expand-Label and RSA with OpenSSL.
  [Curves](../tests/test_tls_ec.c) do the same for P-256 and P-384, and
  [vectors](../tests/test_tls_vectors.c) run the NIST CAVP and
  Wycheproof files in [vectors](../tests/vectors).
* [Certificates](../tests/test_tls_cert.c) come from CAs made for each
  run. They cover names, wildcards, IP addresses, both date forms, pins,
  purposes, path lengths, depth, unordered chains, each signature
  algorithm and key size, and every changed bit of the leaf. Saved
  chains of eight services the apps use, with their dates, must reach the
  built-in roots. PEM keys and certificates are read in each form
  OpenSSL writes, and encrypted ones are refused.
* [Handshakes](../tests/test_tls.c) run against OpenSSL in memory:
  every suite, group and signature scheme of both versions, the
  HelloRetryRequest with and without a cookie, KeyUpdate, ALPN and
  mutual TLS with RSA and P-256 keys, 153 connections in all. The test
  cuts, flips, removes, repeats, reorders and seals again the server's
  flights and forges whole flights with valid keys. Then it talks to a
  local `openssl s_server` in four set-ups, including mutual TLS in both
  versions. Without the `openssl` command, that last part is skipped.
* [TLS over the native TCP](../tests/test_ip_tls.c) runs the client on
  [ip_tcp](../ip/README.md) against OpenSSL on a second stack, over a
  wire that loses segments. The [QEMU test](../../../tests/device/ip_qemu/run.py)
  does the same against `openssl s_server` through slirp.
* [The server](../tests/test_tls_server.c) uses an identity that
  portal-tls.sh makes in the build directory for each run, and every
  key form OpenSSL writes. libssl clients in memory run each suite and
  group, the HelloRetryRequest to X25519 and to P-256, with and without
  the compatibility mode and ALPN, data both ways, a KeyUpdate and
  close_notify from each side: 62 connections, two of them at once
  with interleaved steps. It refuses hellos with only AES-256, only
  TLS 1.2, only P-384, only other signature schemes or only `h2`, and
  plain HTTP, each with its alert. Every bit flip and cut of the
  client's Finished flight, a wrong verify_data, data before Finished,
  renegotiation, tickets, bad KeyUpdates, late and wrong
  ChangeCipherSpecs and oversized records are sealed again with the
  client's keys from its key log; the alerts are read with the server's.
  A fuzz run cuts the ClientHello at every byte, flips every byte both
  ways and makes 20,000 random variants with a fixed seed. Then
  `openssl s_client` fetches a page over 127.0.0.1 for each suite and
  group and both retries, checking the certificate and `sumi.local`.
* The [HTTPS QEMU test](../../../tests/device/https_qemu/run.py) loads a
  fresh portal-tls.sh identity in the native image, listens on port 443
  and serves a 3,000-byte page through [https.c](https.c). slirp's
  hostfwd on 127.0.0.1 brings `openssl s_client` from the runner, with
  restrict=on: each suite and group, both retries and two connections
  at once. Python's `ssl` joins when its library has TLS 1.3.

Neither the client nor the server has been tried on a Cardputer, against
a public server or with a browser.
