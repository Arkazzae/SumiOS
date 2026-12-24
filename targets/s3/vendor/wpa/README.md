# WPA2 and WPA3 for the closed driver

The closed library scans, sends and encrypts. What it does not have is the
part that proves the password and makes the keys. For that it calls 28 hooks
and a table of 11 functions. Behind the hooks is Espressif's wpa_supplicant,
unchanged; behind the table and under the supplicant is this system's own
cryptography. It is built only with `S3_VENDOR_JOIN=1`.

| File | What it does |
|---|---|
| `sources.txt` | the supplicant's files that are compiled, of those `../libs.json` pins |
| `port/` | the ESP-IDF headers that they include, as far as they use them, and their switches (`supplicant_opt.h`) |
| `ec.c` | the numbers and points of SAE, on `crypto/bn.c` and `crypto/ec.c` |
| `crypto.c` | hashes, key derivation, key wrap, CMAC and CCMP, and the library's table |
| `port.c` | time and random numbers |
| `loop.c` | the supplicant's timers, with an end |
| `hooks.c` | registers the hooks, and looks at two of them first |
| `join.h`, `join.c` | joining, leaving, and what came of it |

## Joining

After `vs_start()`, from a task on CPU1:

    if (vs_join(name, size, password, VS_WPA2, 0) && vs_settled(20000) == VS_JOINED)
        ...

The fourth argument is the least that it takes: `VS_OPEN` with no password,
`VS_WPA2`, or `VS_WPA3` for a network that must not be joined as a WPA2 one.
The last one is a channel, or 0 for all. `vs_link` holds the result. `vs_link.why` is one of the reasons in `join.h`:
not found, password, security, sent away. `vs_link.reason` is the library's own
number. Nothing tries again by itself; `vs_rejoin()` does, and WPA3 then uses
the key it still has.

## What it joins

- WPA2-Personal with CCMP, with SHA-1 or SHA-256, with or without protected
  management frames.
- WPA3-Personal on P-256, with the hash to a point or the older loop.
- Networks that offer both. It takes WPA3 there, and stays with WPA3 once the
  access point says that all of the network has it.

- Open networks, only with `VS_OPEN`. A network that has a password is never
  joined as an open one of the same name, and none that takes WPA3 alone as a
  WPA2 one.

Not here: WEP, WPA, TKIP, enterprise login, WPS, DPP, fast
transition, an access point.

Some routers set to "WPA/WPA2 mixed" encrypt their broadcasts with TKIP for old
devices. They are refused with `VS_SECURITY`, and the user reads that this
security is not supported. It is one switch: `WPA_GROUP_TKIP` in `port.h` set
to 1 would take them, for the broadcasts alone. It costs no flash, because the
library has TKIP anyway. It costs trust in every broadcast of such a network,
ARP and DHCP among them.

## Time

Whatever handles a password, a key or a secret number takes the same steps for
any value, as in the original. Three places do not:

- `crypto_bignum_exptmod` shows its exponent. The callers derive that from p.
- `crypto_bignum_to_bin` without a length shows how long the number is. SAE
  always gives a length.
- AES looks up its S-box in memory, where ESP-IDF uses the chip's AES unit.
  The table is in internal RAM, which has no cache in front of it.

## What is worked around in the supplicant

Its files are compiled as they come. `supplicant_opt.h` and `build.sh` make up
for this:

- `wpa.c` moves unwrapped keys down by 8 octets with `memcpy`, over themselves.
- `pmksa_cache.c` adds 1 to the largest `int`, so it is built with `-fwrapv`.
- `eloop.c` keeps its mutex for ever, but the driver's heap is made anew at each
  start.
- A request for an anti-clogging token shorter than 5 octets is read past its
  end. `hooks.c` refuses those.

## Tests

`make test` fetches the supplicant's sources once and keeps them in
`.cache/vendor`, by hash. From then on it needs no network. CI keeps that folder
between runs.

`tests/test_vendor_wpa_crypto.c` holds published vectors and runs the
supplicant's own tests of SAE, with the vectors of 802.11-2020 J.10.
`tests/test_vendor_wpa.py` joins access points. Their side is written in Python
from the standard and shares no code with the supplicant or with this folder.
Between the two stands `tests/vendor_wpa_library.c`, a model of the closed
library made from its calls: it can be wrong where the library is not understood.
`make test-s3-vendor-wpa-mutants` breaks one rule at a time and expects these
tests to fail.

On a board it has joined a network, see [the driver's README](../README.md).

## Size

Of the driver linked by itself, with joining and without:

| | |
|---|---|
| flash | 50 KB more: 28 KB supplicant, 4 KB of this folder, 9 KB cryptography that the system has already, 8 KB more of the library |
| code in RAM | 72 bytes more |
| static data | 2.1 KB more, 1.2 KB of it the supplicant's state |
| heap during a WPA3 join | 5 KB at most, besides the library's own |
| stack of the driver's task | 4.6 KB of 6 KB at the most |

The heap comes from the host's list of blocks with the sizes of the chip, the
stack from the frames of the linked code. The deepest path is the answer to an
access point's SAE commit, or a new commit out of the receive path.
