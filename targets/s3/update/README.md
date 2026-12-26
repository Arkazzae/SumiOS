# Offline SumiOS updates

## Native A/B updates

The package build accepts `/SUMIOS.S3U` on a FAT16 or FAT32 card.
On a Cardputer ADV it has installed 0.1.0-alpha.8 over alpha.7. The trial
that fails has only run on QEMU disks. This requires an existing native
loader, a newer native version and the apps partition in the same place.
It cannot replace the loader, update apps or repair the rescue image.

1. Open Settings, Update and press Enter. The
   [reader](../card/read.c) scans the whole file without writing flash.
2. Choose Install now to approve. The runtime flushes pending settings and requires
   at least 20% battery. It reopens the file and checks the same signed
   header before touching the inactive slot. The [writer](ota.c) verifies
   the written pages and hashes, then publishes the header last.
3. Settings restarts the device by itself to try the new version. If
   the settings cannot be saved it says so and does not restart, and the
   next reset tries it. The [loader](../boot/loader/slots.c)
   verifies the signed image again and records that the trial has started.
   The desktop must draw, receive timer interrupts and keep scheduling
   for 20 seconds to confirm the new slot. If the trial ends early,
   the next boot skips it even after a power cycle.

The signed [header](ota.h) occupies 256 bytes. Its first 192 bytes bind
the format, board, version, signing key index, layout, image length,
resident hash and length, full image hash and a hash of the apps partition's format and
place. The apps have their own updates, so a system update does not
depend on which ones are installed. A raw
64-byte P-256 signature follows, then the native primary image. Slot A
starts at 0x20000 and B at 0x2c0000. Each allows 0x260000 bytes. Rescue
occupies 128 KiB at 0x2a0000. Each slot has a 4 KiB metadata sector
(0x9000 or 0xa000) with the header and separate tried and accepted
markers at offsets 256 and 512. These records are specific to this loader.

[`sign.py`](../../../tools/release/sign.py) puts the [header](../../../tools/release/native.py)
in front of the system that [`pack.py`](../../../tools/release/pack.py)
took from the build. It needs a key that is in the source and signs a
version once. See [Making a release](../../../docs/releasing.md).

[`check_release`](../../../tools/release/check_release.c) runs the code
of the device over a finished file on a computer: the check from the
card, the write into the free slot of an empty flash and the loader's
choice. Given a list too, it also runs `svc/system_update.c` with that
file in place of the network. `sign.py` runs it before it writes
anything. `tests/test_release.py` gives it broken files and lists.

```sh
make build/host/check_release
build/host/check_release build/release/sumios-<version>.s3u updates/s3-test.json
```

`make test-s3-ota` checks both directions, invalid inputs and interrupted
writes on simulated flash. `make test-s3-apps` also exercises the
[QEMU boot sequence](../tests/test_ota.py). Both use the openssl command
to generate a disposable test key. The regular loader rejects that key.
Physical flash recovery and watchdog reset still need testing. Version
ordering relies on the loader and flash contents. There is no hardware
anti-rollback counter or verified root of trust.

### Over the network

[`svc/system_update.c`](../svc/system_update.c) writes the same file into
the inactive slot as it downloads, after a signed description, in the
format of the lists in `updates/`, names its size and SHA-256 and has not expired. The header
is checked before the slot is erased, and the slot is chosen only after the
whole file matched the description and `ota_finish` accepted it. See
[Store and system updates](../svc/README.md#store-and-system-updates). The
QEMU test signs with a key made for each build.

## Checking a .update file

In the package desktop, open System, press C and select `SUMIOS.UPD`.
Enter checks a copy of an existing signed Cardputer ADV `.update` file
saved under that exact short name in the root of a FAT16 or FAT32 card.
Success shows the authenticated version. Esc leaves the reader.

The [reader](../card/read.c) feeds one sector at a time to the
[stream verifier](verify.c). It uses the [existing format](../../../docs/versioning.md),
[public release keys](../../../components/update/include/update/keys.h)
and [device parser](../../../components/update/src/update.c). It checks
the signature over the exact description bytes before interpreting them.
Then it checks the board, slot limit, image header and version, file length,
SHA-256 of every image byte and the end of the FAT cluster chain. A
signature check runs synchronously during one card step. The working
state is fixed in size even for a multi-megabyte file.

This operation cannot select or write a boot slot. It verifies a
format that the native loader cannot run. A valid signature
alone gives no guarantee of freshness, downgrade protection, installation
success or bootability. Expiry is a separate check on online lists.

The [host tool](../../../tools/release/check_update.c) runs the same C
code. Two arguments check a signed list. One argument checks the whole
card update. The latter is also run before uploading an update to a draft.

```sh
make build/host/check_update
build/host/check_update tests/data/signed_list.json tests/data/signed_list.json.sig
build/host/check_update sumios-<version>.update
```

## Verification tests

`make test` exercises chunk boundaries, malformed points and scalars,
altered signatures, truncated and extended files. The [same test](../../../tests/device/update/native.c)
runs under Xtensa in `make test-s3`, including a signed public list and
a frozen, nonbootable test pattern. The extra verification key is supplied
only to test builds. The package desktop test uses a fragmented virtual card
and changes the last byte of a previously valid file. The ordinary checker
has to reject the test key in CI.

The [SHA-256](../boot/loader/sha256.c) implementation is shared with the
loader. [P-256](p256.c) verifies public data in variable time. It must
never be used with secrets. It has not had an independent security audit.
References include [FIPS 186-5, §6.4.2](https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.186-5.pdf#page=34),
[NIST SP 800-186, P-256](https://nvlpubs.nist.gov/nistpubs/SpecialPublications/NIST.SP.800-186.pdf#page=22)
and the [RFC 6979 A.2.5 test vector](https://www.rfc-editor.org/rfc/rfc6979#appendix-A.2.5).

## The list of official packages

[`official.c`](official.c) checks and keeps the signed list of official
packages in [docs/versioning.md](../../../docs/versioning.md#the-list-of-official-apps).
Release builds verify app lists with the system update keys. Dev builds
verify only dev app lists with [the dev public key](dev_apps_key.h).
The dev key cannot sign a firmware update. `s3_official` says
whether a package's SHA-256 and size are on the stored list, and gives
its id. `s3_official_named` says whether it names an id, and
`s3_official_each` goes through all of it.
`s3_official_offer` takes a newer list, and `s3_official_card` reads it
from the card. [Apps](../card/README.md#apps) open by this list or by the
build's own table.

`make test` checks the grammar, wrong signatures and numbers, and a cut
at every flash change on the NOR model. `make test-s3` writes lists to
the emulated flash and reads them again after a restart. Both sign with
a key made for each build.
