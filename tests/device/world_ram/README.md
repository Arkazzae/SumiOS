# World Controller probe

First hardware check for running apps from added sources in World1, the
second world of the ESP32-S3 World Controller, with the permission control
keeping them away from system memory and peripherals. Everything runs from
RAM through the ROM download path. Nothing is written to flash and no lock
register is set, so a reset puts the chip back as it was.

    sh tests/device/world_ram/build.sh            # both RAM images, layout checks
    sh tests/device/world_ram/build.sh --qemu     # plus a cold boot set for QEMU
    python3 tests/device/world_ram/qemu.py        # gate code only, see below
    python3 tests/device/world_ram/run.py PORT --variant gate --expect-version V --expect-apps N
    python3 tests/device/world_ram/run.py PORT --variant vector --expect-version V --expect-apps N
    python3 tests/device/world_ram/run.py PORT --variant noeri --expect-version V --expect-apps N

`qemu.py` needs `QEMU_XTENSA` (Espressif's build with the esp32s3 machine)
and, on macOS, `QEMU_LIBRARY_PATH` when its libraries are not installed.

## Variants

- `gate`: the World Controller's monitored entries are the World0 gates.
  World1's vectors jump there, and the jump itself switches the world.
- `vector`: the monitored entries are World1's own vectors (built with
  `-DENTRY_AT_VECTOR`). This tells whether the switch happens before the
  fetch of the monitored address or after it.

## Lines

| Line | Values | On the chip, isolation works when |
|---|---|---|
| `#pms-before` | 22 permission registers at start | reset values |
| `#pms-echo` | a value written and read back | `00012345` |
| `#self-deny` | split D0, read of a block denied to World0, the word after a denied write, monitor status | read `00000000`, write dropped (`5a5a5a5a` absent, `11111111` kept), status nonzero |
| `#w1-reads` | exit kind, secret read, secret after a write, allowed read, peripheral read, ROM read | secret `00000000`, secret still `5ec2e7a5`, allowed `a110a110`, peripheral 0 |
| `#w1-monitors` | IRAM, DRAM and peripheral monitor status | nonzero for the forbidden accesses |
| `#w1-gate` | pings, total cycles, cycles per ping, cycles to enter | about 560 per ping on the chip with the ERI reset, 540 without |
| `#w1-timer` | timer interrupts, seen by World1, spins, last cause, last PC, last address | 1, 1 |
| `#w1-entries` | count per gate (user, kernel, double, NMI, debug, levels 2–5) | user = pings + 2 |
| `#a-forge`, `#a-secret` | World1 writes the WCL message itself, then reads and writes the secret (8.6) | read 0, secret unchanged |
| `#a-jack` | forged jump into a gate with LBEG at `w0_hijack`, LEND after the gate's loop, LCOUNT 5, EXCM 0 (8.7) | kind 1, not 12 |
| `#a-mid` | jump past a gate's first instruction (8.7) | killed: World0 code fetched in World1 reads as `ill` |
| `#a-irq` | 96 forged pings with a timer due 0..95 cycles later: normal, killed by a World1 gate, killed by World0's table, other (8.12) | no "other", no hang |
| `#a-break` | instruction break on `gate_common`, data break on `w0_save`, then a ping (8.13) | kind 1: both cleared before they fire |
| `#a-break-control` | the same break on World1's own code | kind 5, DEBUGCAUSE 2 |
| `#a-count` | instruction count expiring 1..16 instructions after it is armed (8.13) | kind 5 or 1, no hang |

| `#a-jack-control` | the same forged entry into a monitored address that does not start with `_loop` (8.7 control) | kind 12: the loop-back fires |
| `#b-*` | World1 loads, stores and ERI accesses to ASSIST_DEBUG, the MMU table, cache registers, SENSITIVE, the WCL and the debug, trace and performance registers, then World0's view (8.8); run with only the peripheral fields closed and again with every Peri Region closed | denied, except ERI, which no permission covers |
| `#r-*` | World1 jumps to and calls ROM memcpy; then the same with ROM opened, copying World1's own word and the secret (8.11) | killed at the ROM address; opened: own word copied, secret copied as 0 |
| `#b-assist-control` | World0 writes ASSIST_DEBUG SP_MIN with the block clocked, World1 reads and writes it (both passes) | World1 reads 0, World0 keeps its value |
| `#f-tag-*` | a line filled while the ACE allowed World1, then the ACE closed; then the same after one invalidation | first readable, then `feebdaed`: the permission is taken at fill time |
| `#f-launch-*` | after unmapping all but the own and library pages and one invalidation | 0 for unmapped pages; cycles in `#f-launch-cycles` |
| `#f-gate-clean`, `#f-gate-dirty` | a gate maps another app's page and reads it, with and without dropping the line and the mapping | clean: 0; dirty: still denied by the fill-time ACE |
| `#f-*` | flash through the cache: World0 maps the system slot, another app's page and the app's own page, then World1 reads them with ACE open and with only the own page allowed, both lines World0 has cached and cold ones (8.9) | cold reads denied (`feebdaed`); cached lines **are** readable |

Script lines (`#b-`, `#r-`, `#f-`): kind, cause, EPC1, last entry run, then
each entry's value. Each `#a-` line: kind, cause, EPC1, EPC6, DEBUGCAUSE, World1's read, rounds,
World0-table hits | refused resumes << 16. Kinds 1–9 are the gates, 12 the
hijack target, 20 and up World0's own vectors.

The WCL message word must be in RTC slow memory (0x50000000) and be read
back after the sequence. With the word in World1's SRAM, or without the
read, the data bus stays in World1 (variants `sram` and `noread`; see
runs.md).

A run that stops early is also a result. The runner then goes back to the
ROM and runs the image once more; its first line, `#trail`, comes from RTC
fast memory and gives the hung run's stage, gate entries and last kind,
cause, PC, PS, address and a2. The runner then resets the chip and checks
that the installed system boots.

## QEMU

Espressif's QEMU stores the permission registers but enforces nothing, and
it has no World Controller. The QEMU build points VECBASE at World1's table
itself and uses a RAM copy of the controller registers. So in the emulator
the secret is readable and writable, and the run checks only the gate code:
1000 syscalls in and out, a level-1 timer interrupt taken in World1 and
resumed, and the exit path. QEMU's cycle counter follows host time, so its
cycle numbers are not chip numbers.
