# Cardputer ADV input

GPIO8/9 use the board pull-ups for SDA/SCL. The output latch stays low and the driver
releases each pin for logic one. The minimum half period is 5 µs at each supported CPU frequency.
Each clock rise waits up to 100 µs for SCL. Setup checks ACKs and reads back both matrix
masks and CFG from address 0x34, drains at most ten events and clears pending status.
For the boot menu it remembers a final press of Esc or Enter only if the
queue had room for a release and the controller reported no overflow.

The [I²C driver](bus.c) also serves the BMI270 in the flash build. Each
register operation ends with a stop before another task runs. Reads
acknowledge every byte except the last. Writes carry up to 64 data bytes.
The scheduler can poll the keyboard between sensor configuration blocks.

Poll regularly. GPIO11 gates FIFO reads. Each call consumes at most one entry and an
empty read clears status. CFG enables reassertion for pending events. The [shared keymap](../../components/system/src/keymap.c)
delivers press, release and repeat events with modifiers. Releases retain
the meaning at press time. In text mode the four arrows type punctuation
unless Fn is held. The first repeat is due after 350 ms, then every 90 ms.
A failed bus read cancels repeat and clears the modifier state. G0 is a separate active-low input. The caller handles debounce.
See [hardware §4](../../docs/hardware.md) for matrix wiring.

Run the host checks with `make test`, or just the keyboard checks with
`make build/host/test_s3_keys && build/host/test_s3_keys`. The sensor test
is `make build/host/test_s3_motion && build/host/test_s3_motion`.
