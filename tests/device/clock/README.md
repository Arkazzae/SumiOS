# Clock probe

Does `s3_clock_start` bring the chip from the crystal to 240 MHz, at the
supply its own eFuse record asks for, and does the CPU compute there without
a mistake? Everything runs from RAM through the ROM download path. Nothing is
written to flash or eFuse, no sound, no radio, and a reset puts the chip back
as it was. The background is in `targets/s3/clock.md`.

    sh tests/device/clock/build.sh        # three images and their register lists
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
- No wrong digest in 60 seconds, the PLL locked at each line, all rounds
  within 1 % of the same cycles, and together they fill the time at 240 MHz.
- 40 MHz again at the end, with the PLL still running for the USB port.

- The band gap (block 0x61, registers 5 and 6) as it was found. It is printed
  next to the eFuse value: they may differ by a few, as the release's radio
  code moves it with the temperature.

## With the band gap

    python3 tests/device/clock/run.py PORT --trim --expect-version V --expect-apps N

The second image is the system's whole clock start: it also writes the trim
from the eFuse, before the regulator codes. If another trim is in force it
says so and stops before it changes anything. So on a board that ran the
release it only writes the value that already stands there. The rule is the
same, with register 6 equal to the eFuse value from then on.

## The blocks around the CPU

    python3 tests/device/clock/run.py PORT --parts --expect-version V --expect-apps N

The third image reads the same things at 40 MHz and after the clock start and
compares them: the IDs of the codec and the motion sensor on the keyboard's
bus, 200 times, with the keyboard's settings written and read back; 512
sectors of the card; 256 KB of the installed system, by the ROM and through
the cache, at the flash divider it finds and then at 2, which gives the 40 MHz
of the product's image header; and two random numbers. Flash and card are
only read, and only digests are printed. `parts.py` holds the rule:

- the same answers at both speeds, no failed read,
- a bus bit never shorter than 10 us, a card bit never shorter than 100 ns,
- the flash faster at divider 2 than at its own,
- entropy at both speeds.

A run without a card passes and says so. The chip stays at 240 MHz at the
end, so the reset and the start of the installed system begin from the PLL.
The display has [its own probe](../display/README.md), with `--fast`.

## After a power-on

    python3 tests/device/clock/run.py PORT --fresh --expect-version V --expect-apps N

Take the power away (USB and battery switch), hold G0 and connect USB. No
system has run then, so step 1 shows what the hardware itself starts with.
`--fresh` prints those values and does not judge them, and lets step 3 be
skipped. The regulator codes are only right with the band-gap trim. When none
is in force, or bit 7 of a regulator register is clear, the clock start may
only go to 80 MHz and must leave the supply as it was. The rule then expects
just that, and there is no loop. `--fresh --trim` is a second, separate step:
it is the first to write a trim where there was none.

The runner resets the chip over USB once more as it connects. That reset keeps
the analog blocks, as the release's codes show in an ordinary run. The 20 MHz
of a start from flash can't be seen this way, because the ROM's download mode
sets the divider first.
