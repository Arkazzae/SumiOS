# Clock probe

Does `s3_clock_start` bring the chip from the crystal to 240 MHz, at the
supply its own eFuse record asks for, and does the CPU compute there without
a mistake? Everything runs from RAM through the ROM download path. Nothing is
written to flash or eFuse, no sound, no radio, and a reset puts the chip back
as it was. The background is in `targets/s3/clock.md`.

    sh tests/device/clock/build.sh        # the image and its layout check
    python3 tests/device/clock/run.py PORT --expect-version V --expect-apps N
    python3 tests/device/clock/results.py build/clock_probe/last.log
    make build/host/test_s3_clock_probe   # the pass rule

With a port the runner loads the image, prints the lines, keeps them in
`build/clock_probe/last.log`, judges them, then resets the chip and checks
the installed system. The run takes about 70 seconds. The panel stays as it
was.

## Steps

1. Before any change: the reset reason, the clock registers, the PLL, the
   regulators and the band gap (analog blocks 0x66, 0x6D and 0x61), and the
   fields of the eFuse record. The analog bus needs its gate opened to read,
   which is put back.
2. The CPU and APB clocks against SYSTIMER, then the CPU clock against 1000
   USB frames of the host. Two digests of 64 KB as the known answers.
3. Both regulator codes one lower and read back. An earlier system has left
   the right codes there, so without this step a write that never arrives
   would look like a good one. It is skipped if other codes are found.
4. The clock start as the system runs it, then the registers and rates again,
   and a second call, which must find nothing to do.
5. 60 seconds of pattern, memory and SHA-256 at full speed, a line every five.
6. Back to the crystal: rates and registers.

## Passing

- Every line there, in order. Both answers equal Python's.
- Download mode at the start: 40 MHz, and codes 31 (RTC) and 26 (digital)
  from the eFuse record, equal to what the release has left in the regulators.
- After the start: 240 MHz from the PLL and an 80 MHz APB clock, within 0.02 %
  by SYSTIMER and 0.2 % by the host's frames. The PLL settings as listed in
  clock.md, locked and its calibration held, both codes back, the analog gates
  as before. Less than 10 ms for all of it.
- No wrong digest in 60 seconds, the PLL locked at each line, and all rounds
  within 1 % of the same cycles.
- 40 MHz again at the end, with the PLL still running for the USB port.

The band gap is printed with the eFuse value and not judged.

## After a power-on

    python3 tests/device/clock/run.py PORT --fresh --expect-version V --expect-apps N

Take the power away (USB and battery switch), hold G0 and connect USB. No
system has run then, so step 1 shows what the hardware itself starts with.
`--fresh` prints those values and does not judge them, and lets step 3 be
skipped. Everything from step 4 on is judged as before. The runner resets the
chip over USB once more as it connects. That reset keeps the analog blocks,
as the release's codes show in an ordinary run. The 20 MHz of a start
from flash can't be seen this way, because the ROM's download mode sets the
divider first.
