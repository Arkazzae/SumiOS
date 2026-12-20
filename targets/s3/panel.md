# Cardputer ADV display

The driver uses the CPU clock detected at startup for cycle delays and a
40 MHz crystal for SPI2. It owns GPIO33–38 on this board only. Other S3 modules can use these
pins for external memory. GPIO38 switches both the backlight and RGB LED
supply. It stays low until a complete frame has been sent.

Intermediate brightness uses channel 0 of [LEDC](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf#page=1321).
The timer divides the crystal clock down to 256 Hz with nine bits of
resolution. The [duty curve](../../components/board/include/board/backlight.h)
keeps the minimum nonzero pulse wide enough for the load switch. Zero,
full brightness and failure to read back the timer use direct GPIO.
QEMU cannot verify pulse width, the visible levels or the shared LED supply.
Check these on an ADV before relying on dimming.

SPI2 uses mode 0 at 20 MHz. GPIO matrix outputs 101 and 103 feed SCK and
SDA. Software controls CS and D/C. Each full frame takes 1,012 transfers
of 64 bytes and one of 32 bytes after RAMWR. The wire time alone is
25.92 ms. There is no DMA, scan synchronization or protection against
tearing. A stalled SPI command deselects the display after one millisecond.
Call init again after a timeout.

After init, check RDDID (0x8181B3 on the tested ADV) and RDDMADCTL (expected
0x6C). These reads temporarily switch SCK and SDA to GPIO. The driver
releases SDA before the last falling command edge and skips the single
turnaround bit of RDDID. RDDMADCTL checks an actual configuration write.
The optional RAMRD diagnostic reads three bytes after one dummy byte and
restores the full window. In the enlarged SUMIOS code, pixels (0,0),
(68,15) and (73,20) returned FCFCFC, 000000 and FCFCFC on the tested ADV.
These samples check light and dark modules. Check colour order separately.

Hardware references are [board wiring and rotation](../../docs/hardware.md),
the [ESP32-S3 technical reference manual](https://www.espressif.com/sites/default/files/documentation/esp32-s3_technical_reference_manual_en.pdf)
(GPIO matrix, IO MUX, SYSTEM and general purpose SPI), and the
[ST7789V2 datasheet](https://dfimg.dfrobot.com/wiki/21137/DFR0664_st7789-240-320-ips-lcd-display-module_datasheet_v1.pdf)
sections 8.4.3 and 8.4.5.
