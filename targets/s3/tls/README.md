# TLS client for the native ESP32-S3 build

This folder holds a small TLS 1.3 and TLS 1.2 client for outbound
connections from the freestanding build. It needs no ESP-IDF, FreeRTOS,
mbed TLS or heap. It is meant to replace mbed TLS and the ESP-IDF
certificate bundle for the services the release firmware talks to.
**It is not linked into the firmware yet.** The [service
layer](../svc/README.md) uses it on host fibers, and a QEMU test runs a
request over the [IPv4 stack](../ip/README.md) through slirp. No device
image reaches a server with it today.

## What it supports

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

## Size

Built with the native flags (`-Os`, Xtensa GCC 15.2):

| File | .text | .rodata | .data | .bss |
|---|---:|---:|---:|---:|
| `aead.c` | 1,773 | 0 | 0 | 0 |
| `cert.c` | 8,513 | 277 | 0 | 0 |
| `client.c` | 10,740 | 634 | 0 | 0 |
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

The client has not been tried on a Cardputer or against a public server
from the device.
