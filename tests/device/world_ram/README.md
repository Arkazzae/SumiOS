# World Controller probe

First hardware check for running apps from added sources in World1, the
second world of the ESP32-S3 World Controller, with the permission control
keeping them away from system memory and peripherals. Everything runs from
RAM through the ROM download path. Nothing is written to flash and no lock
register is set, so a reset puts the chip back as it was.

    sh tests/device/world_ram/build.sh            # both RAM images, layout checks
    sh tests/device/world_ram/build.sh --qemu     # plus a cold boot set for QEMU
    python3 tests/device/world_ram/qemu.py        # gate code only, see below
    python3 tests/device/world_ram/run.py PORT --variant gate --expect-native
    python3 tests/device/world_ram/run.py PORT --variant vector --expect-native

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
| `#w1-gate` | pings, total cycles, cycles per ping, cycles to enter | about 250–400 per ping |
| `#w1-timer` | timer interrupts, seen by World1, spins, last cause, last PC, last address | 1, 1 |
| `#w1-entries` | count per gate (user, kernel, double, NMI, debug, levels 2–5) | user = pings + 2 |

A run that stops early is also a result. The last line shows the step at
which the chip hung or lost USB. The runner then resets the chip and checks
that the installed system boots.

## QEMU

Espressif's QEMU stores the permission registers but enforces nothing, and
it has no World Controller. The QEMU build points VECBASE at World1's table
itself and uses a RAM copy of the controller registers. So in the emulator
the secret is readable and writable, and the run checks only the gate code:
1000 syscalls in and out, a level-1 timer interrupt taken in World1 and
resumed, and the exit path. QEMU's cycle counter follows host time, so its
cycle numbers are not chip numbers.
