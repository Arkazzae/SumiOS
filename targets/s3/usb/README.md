# Wired keyboard and mouse

The native package build includes the [Keyboard and Mouse app](../../../apps/keyboard/app.c).
The driver has been tested with a simulated USB host. Enumeration on a
physical Cardputer ADV, key timing, gyro direction and reconnection to
USB Serial/JTAG still need a device check. Bluetooth is unavailable.

## Controls

Opening the app leaves the serial connection alone. Press Ctrl+U to let
the computer see a keyboard and mouse. The [internal USB PHY](https://docs.espressif.com/projects/esp-iot-solution/en/latest/usb/usb_overview/usb_phy.html)
is shared. The serial port disappears while HID owns the pins. Stop any
serial tools first. Press Ctrl+U again or exit with Esc or G0 to return
to serial mode. A computer may assign the port a different name.

Tab cycles through four modes.

| Mode | Controls |
| --- | --- |
| Keyboard | Physical US key positions. Fn+Tab sends Tab. The computer's keyboard layout determines the resulting characters. |
| Mouse | Tilt or use the arrows. Space and Enter control the two buttons. W and S scroll. G toggles gyro input. |
| Slides | Left and Right change slides. Up and Down adjust the time limit. Space runs or pauses the timer. R resets it. |
| Shortcuts | Choose Copy, Paste, Undo or Select All with the arrows. Enter sends the corresponding Ctrl combination. |

## Driver

The [controller](otg.c) uses CPU accesses to the full-speed device
registers and packet FIFOs described in the [ESP32-S3 Technical Reference Manual, chapter 32](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf#page=1227).
The board supplies [register access and delays](mmio.c). The driver saves
the pin routing, selects the internal PHY and waits 25 ms before attaching.
The [scheduler](../runtime.c) requests another poll after 1 ms while the
port is active. Drawing and other cooperative tasks can delay that poll.
The [USB Portal](../net/README.md) uses the same controller with a separate
[CDC-NCM function](ncm.c). Only one function can own the port at a time.

`otg_bulk_halt` stalls one of the two bulk endpoints or clears its stall
and starts again at DATA0. The other endpoint keeps its transfer, its stall
and its data toggle. A bus reset and a new configuration end both stalls.
Chapter 32 does not describe the stall bits. Their order follows the
[public TinyUSB driver](https://github.com/hathach/tinyusb/blob/master/src/portable/synopsys/dwc2/dcd_dwc2.c)
for the same controller. This has not run on a device yet.

The [HID implementation](hid.c) exposes one [HID 1.11](https://www.usb.org/sites/default/files/documents/hid1_11.pdf)
report interface. EP0 handles enumeration, configuration, idle periods,
report reads and the keyboard LED bits. Interrupt endpoint 0x81 carries
keyboard reports with ID 1 and relative mouse reports with ID 2. Idle
refresh retains the buttons and clears relative movement. The development
descriptor retains VID/PID `303a:4004` from the existing USB HID build.
Confirm product identifiers before distribution.

The app API accepts HID requests only from the foreground keyboard.
Packages run at system privilege. The caller check prevents accidental
use by another app and provides no isolation for untrusted code.
The [motion adapter](turn.c) shares the existing BMI270 session and
enables the gyro on demand. Tilt remains available during gyro startup.

On queue overflow the driver discards pending input and schedules two
release reports. On exit it allows the host up to 30 ms to collect
releases, disconnects, then waits 25 ms before restoring the saved
routing. [File transfer](../transfer.md) waits for that handoff.

## Tests

Run `make test-s3-host` for the [control, report and fault tests](../tests/test_hid.c).
The [USB model](../tests/usb_model.c) implements the register and FIFO
operations in memory. It never uses the computer's USB input stack.
The [bulk test](../tests/test_otg.c) adds the data toggles of the host. A
packet with the wrong one is acknowledged and dropped, as on the wire.

Run `make test-s3-apps` for the [interactive QEMU session](../boot/hid_session.c).
It opens the actual package, checks that the port stays in serial mode
until Ctrl+U, reads the device descriptor, configures the device and
checks a key press and release. It moves the mouse with the sensor
offline and exits with a button held. Both release reports and the
restored register values must match. The [bundle checks](../tests/test_bundle.py)
reject that test firmware. A separate [tour](../tour.c) compares the app
screens pixel for pixel with the host renderer via frame checksums.
