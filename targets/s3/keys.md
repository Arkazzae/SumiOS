# Cardputer ADV input

GPIO8/9 use the board pull-ups for SDA/SCL. The output latch stays low and the driver
releases each pin for logic one. With a 40 MHz CPU the minimum half period is 5 µs.
Each clock rise waits up to 100 µs for SCL. Setup checks ACKs and reads back both matrix
masks and CFG from address 0x34, drains at most ten events and clears pending status.

Poll regularly. GPIO11 gates FIFO reads. Each call consumes at most one entry and an
empty read clears status. CFG enables reassertion for pending events. Shift and Fn apply to presses.
In text mode the four arrows type punctuation unless Fn is held. The driver returns zero on bus failure,
release or no input. G0 is a separate active-low input. The caller handles debounce.
See [hardware §4](../../docs/hardware.md) for matrix wiring.

Run the host checks with `make test`, or just the keyboard checks with
`make build/host/test_s3_keys && build/host/test_s3_keys`.
