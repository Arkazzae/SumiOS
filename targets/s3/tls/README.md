# TLS 1.3 client for the native ESP32-S3 build

This folder holds a small TLS 1.3 client for outbound HTTPS from the
freestanding build. It needs no ESP-IDF, FreeRTOS, mbed TLS or heap.
**It is not linked into the firmware yet.** No app and no part of the
[network stack](../net/README.md) uses it. The USB link has no gateway
or DNS server, so the device cannot reach a server through it today.

## What it supports

* [TLS 1.3](https://www.rfc-editor.org/rfc/rfc8446.html) only, with one
  cipher suite, `TLS_CHACHA20_POLY1305_SHA256`, and one group, X25519.
  The [client](client.c) sends SNI and a single key share.
* [ChaCha20-Poly1305](aead.c) from RFC 8439, HMAC-SHA256 and HKDF-Expand-Label.
  SHA-256 is the one the boot loader already uses.
* [X25519](curve.c) from RFC 7748, as a constant-time ladder. It runs in
  steps of 12 operations, so each of the two X25519 calls in a handshake
  spans 43 calls to `tls_poll` and the cooperative scheduler keeps running.
* [RSA-2048](rsa.c) public keys with e = 65537. The server signs the
  handshake with RSA-PSS SHA-256 and a 32-byte salt. The issuer signs
  the leaf certificate with PKCS#1 v1.5 SHA-256 (RFC 8017).
* One connection per `tls_client_t`. The caller owns TCP, timeouts and
  buffers. `tls_poll` makes output, `tls_read` takes input, `tls_write`
  seals up to 490 bytes per record and `tls_close` sends close_notify.

## Trust

The caller passes the host name, the current time and a list of SHA-256
hashes. Each hash pins the exact DER of an issuing certificate. The
server must send its leaf first and that issuer second. Extra
certificates are ignored. There is no system trust store and no path
building.

The [certificate check](cert.c) accepts a narrow X.509 profile. Both
certificates must be valid at the given time. The leaf needs a DNS name
in subjectAltName that matches the host, `digitalSignature`, the
`serverAuth` purpose and `CA:FALSE`. The common name is never used. A
wildcard covers exactly one left-most label. The issuer needs `CA:TRUE`,
`keyCertSign` and `serverAuth`. Unknown critical extensions are refused.

## Limits

* No session resumption, early data, HelloRetryRequest, client
  certificates or ALPN. Tickets are read and dropped.
* A KeyUpdate from the server ends the connection. Long downloads from
  servers that rotate keys fail.
* RSA-2048 only. ECDSA certificates and other key sizes are refused.
* When a service changes its issuing certificate, the pin list must
  change too. Keep the next issuer pinned ahead of time.
* Dates must use UTCTime, so nothing valid after 2049. subjectAltName
  may hold DNS names only. There is no revocation check.
* A handshake message cut across records must fit in one 16,640-byte
  buffer together with the next record.
* On failure the client clears its state and sends no alert. The caller
  closes the TCP connection.

## Size

Built with the native flags (`-Os`, Xtensa GCC 15.2):

| File | .text | .rodata | .data | .bss |
|---|---:|---:|---:|---:|
| `aead.c` | 1,856 | 0 | 0 | 0 |
| `cert.c` | 2,446 | 111 | 0 | 0 |
| `client.c` | 3,738 | 294 | 0 | 0 |
| `curve.c` | 1,487 | 34 | 0 | 0 |
| `rsa.c` | 1,141 | 20 | 0 | 0 |

`tls_client_t` takes 17,296 bytes, mostly the record buffer. Peak stack
from `-fstack-usage`: `tls_read` 2,848 bytes plus the data callback,
`tls_poll` 992, `tls_write` and `tls_close` 528, `tls_begin` 128.

## Tests

`make test` runs three host programs with AddressSanitizer and UBSan.
They need the OpenSSL library and never leave 127.0.0.1.

* [Primitives](../tests/test_tls_interop.c) compare X25519,
  ChaCha20-Poly1305, HMAC, HKDF-Expand-Label and RSA verification with
  OpenSSL, using fresh keys. Changed signatures, other PSS salt lengths
  and short keys are refused.
* [Certificates](../tests/test_tls_cert.c) come from a test CA made for
  each run. They cover names, wildcards, validity, pins, purposes,
  constraints, key sizes and every changed bit of the leaf.
* [Handshakes](../tests/test_tls.c) run against OpenSSL in memory. The
  test cuts, changes, reorders and seals again the server's flight and
  forges whole flights with valid keys. Then it talks to a local
  `openssl s_server` on a free port, sends a request and closes both
  ways. Without the `openssl` command, that last part is skipped.
* [TLS over the native TCP](../tests/test_ip_tls.c) runs the client on
  [ip_tcp](../ip/README.md) against OpenSSL on a second stack, over a
  wire that loses segments. The [QEMU test](../../../tests/device/ip_qemu/run.py)
  does the same against `openssl s_server` through slirp.

The client has not been tried on a Cardputer or against a public server
from the device.
