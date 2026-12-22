# M5Stack Cardputer ADV: hardware reference

Scope: Cardputer ADV (K132-Adv) with the Stamp-S3A module (ESP32-S3FN8). This document covers what is needed for bare ESP-IDF drivers in C, without M5Unified, M5GFX or Arduino.

Rules used here:
- Every fact has a source: a repository file with line numbers, or a PDF page.
- "Inferred" marks a conclusion derived from sources but not stated in any of them.
- Section 9 lists everything that still needs checking on a real device.

## 0. Sources

| Tag | Source | Revision |
|---|---|---|
| GFX | github.com/m5stack/M5GFX | commit 504242a (tag 0.3.1) |
| GFX026 | M5GFX `src/M5GFX.cpp` | tag 0.2.6 (older release, compared only) |
| UNI | github.com/m5stack/M5Unified | commit fb20bf9 (tag 0.3.1) |
| CPT | github.com/m5stack/M5Cardputer | commit 3723771 |
| DEMO | github.com/m5stack/M5Cardputer-UserDemo, branch `CardputerADV` | commit 9d71903 |
| SCH | Sch_M5CardputerAdv_v1.0_2025_06_20_17_19_58.pdf (linked from docs.m5stack.com/en/core/Cardputer-Adv) | v1.0, 4 pages |
| STAMP | Sch_StampS3_v0.3.3.pdf (linked from the same page as the Stamp-S3A schematic) | v0.3.3, 1 page |
| DOCS | docs.m5stack.com/en/core/Cardputer-Adv | read 2026-12-17 |
| ST | Sitronix ST7789V2 datasheet | v1.0, 2016/11 |
| TI | TI TCA8418 datasheet SCPS215G | rev. June 2018 |
| ES-DS | Everest ES8311 datasheet | rev. 10.0, January 2021 |
| ES-UG | Everest ES8311 user guide | rev. 1.11, September 2018 |
| S3DS | Espressif ESP32-S3 Series Datasheet | v2.2 |
| IDF | ESP-IDF docs (esp32s3, "stable" = v6.1.1) and ESP-IDF source at tag v5.5 | as noted |
| NX | NuttX board page esp32s3-m5-cardputer | covers only the original Cardputer |

Paths in GFX are relative to `src/`. `BD` = `board_detect/m5/generated/esp32s3_board_data.hpp`.

## 1. Pin map summary

| GPIO | Function | Source |
|---|---|---|
| 0 | BOOT / user button (BTN2), active low, 10 kΩ pull-up | SCH p1; STAMP; UNI M5Unified.inl:3076-3079 |
| 1 | Grove port SCL (J2 pin 1, net GI, 10 kΩ pull-up) | SCH p1; UNI M5Unified.inl:112 |
| 2 | Grove port SDA (J2 pin 2, net GO, 10 kΩ pull-up) | SCH p1; UNI M5Unified.inl:112 |
| 3 | EXT header RESET | SCH p4 |
| 4 | EXT header INT | SCH p4 |
| 5 | EXT header CS | SCH p4 |
| 6 | EXT header BUSY | SCH p4 |
| 7 | FPC1 pin 5 (IO1), function not documented | SCH p1 |
| 8 | Internal I2C SDA (TCA8418, ES8311, BMI270, EXT pin 11, FPC1 IO2) | SCH p1-p4; GFX BD:284 |
| 9 | Internal I2C SCL (same devices, EXT pin 10, FPC1 IO3) | SCH p1-p4; GFX BD:285 |
| 10 | Battery voltage ADC (ADC1_CH9), 1:2 divider | SCH p1; UNI Power_Class.inl:1020-1027 |
| 11 | TCA8418 INT (active low, 3.3 kΩ pull-up) | SCH p2; CPT TCA8418.cpp:13 |
| 12 | microSD CS | SCH p1; UNI M5Unified.inl:227 |
| 13 | EXT header UART, ESP TX (schematic label GPS-RX) | SCH p4; DEMO hal_config.h:14, uart_helper.c:31-32 |
| 14 | microSD MOSI, also EXT MOSI | SCH p1, p4 |
| 15 | EXT header UART, ESP RX (schematic label GPS-TX) | SCH p4; DEMO hal_config.h:15 |
| 19 / 20 | USB D- / D+ (native USB on the Stamp) | STAMP (nets USB_DU_N/P to U1 pins 25/26) |
| 21 | WS2812 RGB LED data (SK_DIN) | STAMP; UNI M5Unified.inl:265 |
| 33 | LCD RST | STAMP (DISP_RST); GFX BD:282 |
| 34 | LCD D/C (DISP_RS) | STAMP; GFX BD:280 |
| 35 | LCD MOSI / SDA | STAMP; GFX BD:278 |
| 36 | LCD SCLK | STAMP; GFX BD:277 |
| 37 | LCD CS | STAMP; GFX BD:281 |
| 38 | LCD backlight enable (DISP_BL). Also gates power to the RGB LED. | STAMP; GFX BD:288 |
| 39 | microSD MISO, also EXT MISO | SCH p1, p4 |
| 40 | microSD CLK, also EXT SCK | SCH p1, p4 |
| 41 | I2S BCLK (ES8311 SCLK) | SCH p3; UNI M5Unified.inl:2605 |
| 42 | I2S DOUT to codec (ES8311 DSDIN) | SCH p3; UNI M5Unified.inl:2607 |
| 43 | I2S LRCK / WS (ES8311 LRCK). Also U0TXD. | SCH p3; S3DS Table 2-4 |
| 44 | IR LED anode. Also U0RXD. | SCH p1; DEMO hal_config.h:9 |
| 46 | I2S DIN from codec (ES8311 ASDOUT) | SCH p3; UNI M5Unified.inl:2258 |

Free Stamp pins not used on the ADV board: none of G1-G15 is spare except G7 (FPC1 only). G16, G17 and G18 go to a 12-pin connector inside the Stamp, not to the Cardputer (STAMP, J1).

Console: GPIO43 and GPIO44 are the default UART0 TX/RX pins, and here they carry I2S LRCK and the IR LED. Use the USB-Serial-JTAG console. M5Stack's own ADV firmware sets `CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y` (DEMO sdkconfig.defaults).

## 2. Display (ST7789V2, 1.14", 240×135)

### 2.1 Wiring and bus

| Item | Value | Source |
|---|---|---|
| MOSI (SDA) | GPIO35 | GFX BD:278; STAMP |
| SCLK | GPIO36 | GFX BD:277; STAMP |
| CS | GPIO37 | GFX BD:281; STAMP |
| D/C | GPIO34 | GFX BD:280; STAMP |
| RST | GPIO33 | GFX BD:282; STAMP |
| MISO | none | GFX BD:279 |
| Backlight | GPIO38 drives EN of an AW35122FDR load switch. It is not a direct LED drive. | STAMP (U2, net DISP_BL) |
| SPI host in M5GFX | SPI3_HOST | GFX BD:960 |
| SPI mode | 0 (Bus_SPI default, not overridden) | GFX lgfx/v1/platforms/esp32/Bus_SPI.hpp:134 |
| Write clock | 40 MHz | GFX BD:961 |
| Read clock | 16 MHz | GFX BD:962 |
| `bus_three_wire` | true | GFX BD:963 |
| DMA | SPI_DMA_CH_AUTO | GFX board_detect/m5/esp32s3_construct.inl:286 |

What "three wire" means here: in LovyanGFX/M5GFX, `spi_3wire = true` means there is no MISO line. Reads come back over the bidirectional MOSI/SDA line in half-duplex. It does not mean the ST7789 "3-line serial" mode with a 9-bit D/C bit. D/C is a separate GPIO (34), so the panel runs in **4-line serial** mode (8-bit, D/C pin).

The LCD connector on the Stamp is 8-pin: CS, 3V3, SCK, MOSI, RS, RST, GND, BL_3V3 (STAMP, J3).

NuttX drives the same panel pins on the original Cardputer from SPI2 (NX). Pins are identical on the ADV (GFX BD:256-291).

### 2.2 Panel geometry

| Item | Value | Source |
|---|---|---|
| Panel (native, portrait) | 135 × 240 | GFX BD:966-967 |
| Controller memory | 240 × 320 (Panel_ST7789 default) | GFX lgfx/v1/panel/Panel_ST7789.hpp:32; Panel_Device.hpp:53 |
| Offset (portrait) | x = 52, y = 40 | GFX BD:970-971 |
| Inversion | on (INVON, 0x21) | GFX BD:973; Panel_LCD.inl:95-102 |
| Colour order | BGR (MADCTL bit 3 set, because `rgb_order` defaults to false) | GFX Panel_Device.hpp:100; Panel_LCD.inl:169 |
| Pixel format | RGB565, COLMOD = 0x55 | GFX Panel_LCD.hpp:79-83, 137 |
| Readable | yes | GFX BD:974 |

Window offsets and MADCTL by **panel-internal rotation**. Values are derived from `Panel_LCD::setRotation` and `getMadCtl` (GFX Panel_LCD.inl:128-173, Panel_LCD.hpp:85-99), using pw=135, ph=240, mw=240, mh=320, ox=52, oy=40.

| Internal rotation | Visible size | CASET offset (x) | RASET offset (y) | MADCTL (incl. BGR) |
|---|---|---|---|---|
| 0 (portrait) | 135 × 240 | 52 | 40 | 0x08 |
| 1 (landscape) | 240 × 135 | 40 | 53 | 0x6C (MV, MX, MH, BGR) |
| 2 (portrait, 180°) | 135 × 240 | 53 | 40 | 0xDC (MY, MX, ML, MH, BGR) |
| 3 (landscape, 180°) | 240 × 135 | 40 | 52 | 0xB8 (MV, MY, ML, BGR) |

M5GFX power-on orientation is internal rotation 1: landscape 240×135, the normal orientation for the device. Both library versions give this:
- GFX 0.3.1: `offset_rotation = 1`, initial rotation 0 (BD:972; esp32s3_construct.inl:294).
- GFX026: `offset_rotation = 0`, `setRotation(1)` (M5GFX.cpp at tag 0.2.6, lines ~1750-1772).

Library rotation numbers changed meaning between these releases (see 9.2). Drivers should use the internal-rotation table above.

### 2.3 Init sequence as sent by M5GFX

1. Hardware reset. On ESP32-S3 hardware, M5GFX resets the panel during board detection and then calls the panel init with `use_reset = false` (GFX M5GFX.cpp:1048-1052).
   - The detection reset is `gpio_reset(33, 2, 10, reset_hold_when_skipped)` (GFX board_detect/m5/esp32s3.inl:182).
   - `pin_reset` (GFX board_detect/prepare.inl:165-175) drives RST high for 1 ms, low for 2 ms, then high, and waits 10 ms.
   - The panel-level path in Panel_Device.inl:72-87 (RST low 8 ms, high, wait 64 ms) runs only when `use_reset` is true, which is not the case on this board.
   - When detection is allowed to skip the reset pulse, the line is only released (prepare.inl:461-490).
2. No software reset (0x01) is sent anywhere in the sequence.
3. Command list (GFX Panel_ST7789.hpp:52-84):

| Cmd | Name | Params |
|---|---|---|
| 0xB7 | GCTRL | 0x35 |
| 0xBB | VCOMS | 0x28 |
| 0xC0 | LCMCTRL | 0x0C |
| 0xC2 | VDVVRHEN | 0x01, 0xFF |
| 0xC3 | VRHS | 0x10 |
| 0xC4 | VDVSET | 0x20 |
| 0xD0 | PWCTRL1 | 0xA4, 0xA1 |
| 0xB0 | RAMCTRL | 0x00, 0xC0 |
| 0xE0 | PVGAMCTRL | D0 00 02 07 0A 28 32 44 42 06 0E 12 14 17 |
| 0xE1 | NVGAMCTRL | D0 00 02 07 0A 28 31 54 47 0E 1C 17 1B 1E |
| 0x11 | SLPOUT | then wait 130 ms |
| 0x38 | IDMOFF | none |
| 0x29 | DISPON | none |

4. After the list, `LGFX_Device::init_impl` (GFX lgfx/v1/LGFXBase.cpp:3624-3648) sends:
   - INVON (0x21)
   - COLMOD 0x3A = 0x55, then MADCTL 0x36 for the current rotation (written twice: from `setColorDepth`, then `setRotation`)
   - a full-screen clear
   - the backlight brightness

Notes:
- PORCTRL (0xB2) and FRCTRL2 (0xC6) are commented out in M5GFX (Panel_ST7789.hpp:57-58, 66-67). They stay at reset defaults: FRCTRL2 = 0x0F, which is 60 Hz with the default porches (ST p.287-288).
- The list is generic for all M5Stack ST7789 boards. The VCOMS comment refers to a "JLX240" panel (Panel_ST7789.hpp:61). It is not a Cardputer-specific vendor sequence.
- When CS is a real pin (it is here), M5GFX does not send a trailing NOP at the end of each transaction (Panel_LCD.inl:45).

### 2.4 Backlight PWM

| Item | Value | Source |
|---|---|---|
| Pin | GPIO38 | GFX BD:288 |
| Frequency | 256 Hz | GFX BD:984 |
| LEDC channel | 7 (timer 3 = `(ch >> 1) & 3`) | GFX BD:985; Light_PWM.inl:95-96 |
| Resolution | 9 bit | GFX lgfx/v1/platforms/esp32/Light_PWM.inl:68 |
| Invert | no (active high) | GFX BD:986 |
| Offset | 16 | GFX BD:987 |

The brightness to duty mapping is in Light_PWM.inl:123-134. For b = 1..255:

`duty = (b*(257-16) + 16*255 + 64) >> 7`

This gives duty 34/512 (≈6.6 %) at b=1 and 512/512 at b=255. b=0 gives duty 0.

The PWM switches a load switch (AW35122), whose output BL_3V3 powers both the LCD backlight and the WS2812 RGB LED (STAMP, LCD and RGB LED blocks). The docs list G38 as "PWR_EN" in the RGB LED table (DOCS). Inferred consequences:
- The RGB LED has no power when the backlight is off.
- At duty below 100 %, the LED supply is chopped at 256 Hz.

### 2.5 How M5GFX tells the ADV from the original Cardputer

Source: GFX board_detect/m5/esp32s3.inl:727-800, `cardputer_family_detector_t`.

1. Probe the ST7789 on the Cardputer pins with RDDID (0x04): mask 0xFB, expected 0x81 (BD:977-981).
2. Sample pulls on GPIO 5, 6, 8, 9 (BD:269).
3. If GPIO8 and GPIO9 read high (I2C pull-ups present), try an I2C ACK at address **0x34** (TCA8418) on SDA=8 / SCL=9 (esp32s3.inl:793-797). An ACK selects `board_M5CardputerADV`.
4. If GPIO5/6 are high and an INA226 answers at 0x40/0x41 (ID 0x5449), the board is the VAMeter.
5. If all four sense pins float, the board is the original Cardputer.

For a bare driver: ACK from 0x34 on GPIO8/9 means ADV.

### 2.6 Tearing effect (TE)

TE is **not routed**. The LCD FPC on the Stamp has 8 pins and no TE net (STAMP, J3: CS, 3V3, SCK, MOSI, RS, RST, GND, BL_3V3). The ADV main board does not carry the LCD at all.

The only frame-sync option is software:
- GSCAN (0x45) returns the current scanline. Response: 1 dummy byte, then N[15:8], N[7:0]. Line 0 is the first VSYNC line. Total lines = VSYNC+VBP+VACT+VFP (ST p.233).
- The read must go over the shared SDA line (3-wire read). M5GFX implements this as `Panel_LCD::getScanLine` (GFX Panel_LCD.hpp:56).

Read clock note: ST gives a serial read cycle TSCYCR ≥ 150 ns (≈6.6 MHz), p.43-44. M5GFX reads at 16 MHz (BD:962), which is outside the datasheet value.

## 3. SPI clock: IO MUX vs GPIO matrix

| Fact | Source |
|---|---|
| SPI2 default IO MUX pins: CS0=10, SCLK=12, MISO=13, MOSI=11, WP=14, HD=9 | IDF spi_master docs "GPIO Matrix and IO_MUX"; IDF v5.5 `soc/esp32s3/include/soc/spi_pins.h` |
| SPI2 second ("octal") IO MUX set, function 2: HD=33, CS=34, MOSI=35, CLK=36, MISO=37, WP=38 | spi_pins.h (`SPI2_*_OCT`); S3DS Table 2-4 p.22 (GPIO35 F2 = FSPID, GPIO36 F2 = FSPICLK, GPIO37 F2 = FSPIQ, GPIO34 F2 = FSPICS0) |
| SPI3 has no IO MUX pins | spi_pins.h ("SPI3 have no iomux pins") |
| ESP-IDF uses the octal IO MUX set only when `SPICOMMON_BUSFLAG_OCTAL` is set. Otherwise it compares against the default set (9-14). | IDF v5.5 `esp_driver_spi/src/gpspi/spi_common.c` `bus_uses_iomux_pins`, `check_iomux_pins_quad/_oct` (lines 391-446) |
| "If at least one signal is routed through the GPIO matrix, then all signals will be routed through it. When an SPI Host is set to 40 MHz or lower frequencies, routing SPI pins via the GPIO matrix will behave the same compared to routing them via IOMUX." | IDF spi_master docs, "GPIO Matrix and IO_MUX" |
| `spi_get_freq_limit()`: above the limit "full duplex mode and DMA will not work, and dummy bits will be applied in the half duplex mode". This concerns MISO input delay, so it applies to reads. | IDF spi_master API reference |
| Panel write clock limit: TSCYCW ≥ 16 ns (62.5 MHz), TSHW/TSLW ≥ 7 ns. Read: TSCYCR ≥ 150 ns. | ST 7.4.3 "Serial Interface Characteristics (4-line serial)", p.44 (same values in 7.4.2, 3-line, p.43) |

What this means for the display pins:
- MOSI (35) and SCLK (36) are on the SPI2 octal IO MUX pins. CS (37) and D/C (34) are not in matching roles: 37 is FSPIQ and 34 is FSPICS0.
- With stock ESP-IDF in 1-bit mode, the display bus **always goes through the GPIO matrix**, on SPI2 or SPI3. M5GFX uses SPI3, which has no IO MUX at all.
- Espressif documents only ≤ 40 MHz as equivalent to IO MUX. 80 MHz is above the panel's datasheet limit (62.5 MHz) and outside Espressif's guarantee for GPIO-matrix routing.
- Inferred, not checked against IDF clock sources: with an 80 MHz SPI source clock and integer dividers, the only standard step above 40 MHz is 80 MHz.
- Inferred: routing 35/36 to SPI2 through IO MUX function 2 needs direct register setup, because the driver will not select it in 1-bit mode. CS could stay on the GPIO matrix or be software-driven.

**Safe documented clock: 40 MHz.** 80 MHz is experimental and must be tested on the device (section 9).

At 40 MHz a full 240×135 RGB565 frame (64,800 bytes) takes ≈13 ms on the wire. That allows ≈77 fps of raw bus time, before any overhead (inferred).

## 4. Keyboard (TCA8418)

### 4.1 Bus and setup

| Item | Value | Source |
|---|---|---|
| Device | TCA8418RTWR, U9 | SCH p2 |
| I2C address | 0x34 (7-bit). SCH labels "7-bit Address 34H". TI: `0110100`. | SCH p2; TI §8.6.1 Table 8, p.25; CPT Adafruit_TCA8418.h:28 |
| Bus | internal I2C: SDA GPIO8 (R35), SCL GPIO9 (R36), 3.3 kΩ pull-ups | SCH p2 netlist |
| I2C port (M5Unified) | I2C_NUM_1 | UNI M5Unified.inl:1613, 1631 |
| Clock used by library | 400 kHz. The chip supports 1 MHz (TI electrical characteristics). | CPT Adafruit_TCA8418.h:74; TI p.5 |
| INT | GPIO11, active low, open drain, 3.3 kΩ pull-up (R37) | SCH p2; CPT TCA8418.cpp:13 |
| RESET | tied to 3.3 V through 10 kΩ (R38). Not on a GPIO. | SCH p2 |
| Matrix | ROW0-6 and COL0-7 used (7 × 8 = 56 keys). ROW7, COL8 and COL9 are not connected. | SCH p2; CPT TCA8418.cpp:39 |

Register setup used by M5Cardputer (CPT utility/Adafruit_TCA8418/Adafruit_TCA8418.cpp:60-87, 99-131, 174-186, 313-318). Register addresses are from Adafruit_TCA8418_registers.h.

| Step | Register | Value |
|---|---|---|
| begin | GPIO_DIR_1..3 (0x23-0x25) | 0x00 (inputs) |
| begin | GPI_EM_1..3 (0x20-0x22) | 0xFF |
| begin | GPIO_INT_LVL_1..3 (0x26-0x28) | 0x00 |
| begin | GPIO_INT_EN_1..3 (0x1A-0x1C) | 0xFF |
| matrix(7,8) | KP_GPIO_1 (0x1D) | 0x7F (ROW0-6) |
| matrix(7,8) | KP_GPIO_2 (0x1E) | 0xFF (COL0-7) |
| flush | read KEY_EVENT_A (0x04) until 0; read GPIO_INT_STAT_1..3 (0x11-0x13); write INT_STAT (0x02) = 0x03 | |
| enableInterrupts | CFG (0x01) \|= GPI_IEN (0x02) \| KE_IEN (0x01) | read-modify-write |

Event loop (CPT utility/Keyboard/KeyboardReader/TCA8418.cpp:52-75):
1. On INT, read KEY_EVENT_A (0x04).
2. Write INT_STAT = 0x01.
3. Re-read INT_STAT. Bit 0 stays set while events remain.

TI recommends a slightly different flow: read INT_STAT, then KEY_LCK_EC[3:0] for the FIFO count, then KEY_EVENT_A until empty, then clear INT_STAT (TI §8.3.1.3, p.16-17). The FIFO holds 10 events.

Event decoding:
- KEY_EVENT_A bit 7 = 1 for press, 0 for release (TI p.16).
- Bits 6:0 = `ROW*10 + COL + 1`, using the TCA8418's own ROW and COL (TI Table 1, p.15).
- Debounce is left at its default (not disabled).

### 4.2 Logical layout and mapping

M5Cardputer remaps TCA (ROW, COL) to the same 4 × 14 logical grid as the original Cardputer (CPT TCA8418.cpp:89-103):

```
logical_row = tca_col % 4
logical_col = tca_row * 2 + (tca_col > 3 ? 1 : 0)
```

Inverse: `tca_row = col / 2`, `tca_col = row + 4 * (col % 2)`, `event = tca_row*10 + tca_col + 1`.

This agrees with the schematic: each ROWn line serves one pair of physical key columns (S1/S2 ... S13/S14 per row), and COL0-7 reach the key rows through 22 Ω resistors (SCH p2).

Legend columns come from CPT utility/Keyboard/Keyboard.h:19-74:
- **Base** = `value_first`.
- **Shift/Ctrl/Caps** = `value_second`. `getKey()` returns this when Ctrl or Shift is held or Caps Lock is on (CPT Keyboard.cpp:39-52).
- **Fn** = `value_third`, used only while Fn is held (Keyboard.cpp:150-219).

| Row | Col | TCA ROW | TCA COL | Event code (dec) | Base | Shift/Ctrl/Caps | Fn |
|---|---|---|---|---|---|---|---|
| 0 | 0 | 0 | 0 | 1 | `` ` `` | `~` | `Esc` |
| 0 | 1 | 0 | 4 | 5 | `1` | `!` | `F1` |
| 0 | 2 | 1 | 0 | 11 | `2` | `@` | `F2` |
| 0 | 3 | 1 | 4 | 15 | `3` | `#` | `F3` |
| 0 | 4 | 2 | 0 | 21 | `4` | `$` | `F4` |
| 0 | 5 | 2 | 4 | 25 | `5` | `%` | `F5` |
| 0 | 6 | 3 | 0 | 31 | `6` | `^` | `F6` |
| 0 | 7 | 3 | 4 | 35 | `7` | `&` | `F7` |
| 0 | 8 | 4 | 0 | 41 | `8` | `*` | `F8` |
| 0 | 9 | 4 | 4 | 45 | `9` | `(` | `F9` |
| 0 | 10 | 5 | 0 | 51 | `0` | `)` | `F10` |
| 0 | 11 | 5 | 4 | 55 | `-` | `_` | `F11` |
| 0 | 12 | 6 | 0 | 61 | `=` | `+` | `F12` |
| 0 | 13 | 6 | 4 | 65 | `Backspace` | `Backspace` | `Delete` |
| 1 | 0 | 0 | 1 | 2 | `Tab` | `Tab` | - |
| 1 | 1 | 0 | 5 | 6 | `q` | `Q` | - |
| 1 | 2 | 1 | 1 | 12 | `w` | `W` | - |
| 1 | 3 | 1 | 5 | 16 | `e` | `E` | - |
| 1 | 4 | 2 | 1 | 22 | `r` | `R` | - |
| 1 | 5 | 2 | 5 | 26 | `t` | `T` | - |
| 1 | 6 | 3 | 1 | 32 | `y` | `Y` | - |
| 1 | 7 | 3 | 5 | 36 | `u` | `U` | - |
| 1 | 8 | 4 | 1 | 42 | `i` | `I` | - |
| 1 | 9 | 4 | 5 | 46 | `o` | `O` | - |
| 1 | 10 | 5 | 1 | 52 | `p` | `P` | - |
| 1 | 11 | 5 | 5 | 56 | `[` | `{` | - |
| 1 | 12 | 6 | 1 | 62 | `]` | `}` | - |
| 1 | 13 | 6 | 5 | 66 | `\` | `\|` | - |
| 2 | 0 | 0 | 2 | 3 | `Fn` | `Fn` | `Fn` |
| 2 | 1 | 0 | 6 | 7 | `Shift` | `Shift` | - |
| 2 | 2 | 1 | 2 | 13 | `a` | `A` | - |
| 2 | 3 | 1 | 6 | 17 | `s` | `S` | - |
| 2 | 4 | 2 | 2 | 23 | `d` | `D` | - |
| 2 | 5 | 2 | 6 | 27 | `f` | `F` | - |
| 2 | 6 | 3 | 2 | 33 | `g` | `G` | - |
| 2 | 7 | 3 | 6 | 37 | `h` | `H` | - |
| 2 | 8 | 4 | 2 | 43 | `j` | `J` | - |
| 2 | 9 | 4 | 6 | 47 | `k` | `K` | - |
| 2 | 10 | 5 | 2 | 53 | `l` | `L` | - |
| 2 | 11 | 5 | 6 | 57 | `;` | `:` | `Up` |
| 2 | 12 | 6 | 2 | 63 | `'` | `"` | - |
| 2 | 13 | 6 | 6 | 67 | `Enter` | `Enter` | - |
| 3 | 0 | 0 | 3 | 4 | `Ctrl` | `Ctrl` | - |
| 3 | 1 | 0 | 7 | 8 | `Opt` | `Opt` | - |
| 3 | 2 | 1 | 3 | 14 | `Alt` | `Alt` | - |
| 3 | 3 | 1 | 7 | 18 | `z` | `Z` | - |
| 3 | 4 | 2 | 3 | 24 | `x` | `X` | - |
| 3 | 5 | 2 | 7 | 28 | `c` | `C` | - |
| 3 | 6 | 3 | 3 | 34 | `v` | `V` | - |
| 3 | 7 | 3 | 7 | 38 | `b` | `B` | - |
| 3 | 8 | 4 | 3 | 44 | `n` | `N` | - |
| 3 | 9 | 4 | 7 | 48 | `m` | `M` | - |
| 3 | 10 | 5 | 3 | 54 | `,` | `<` | `Left` |
| 3 | 11 | 5 | 7 | 58 | `.` | `>` | `Down` |
| 3 | 12 | 6 | 3 | 64 | `/` | `?` | `Right` |
| 3 | 13 | 6 | 7 | 68 | `Space` | `Space` | - |

Modifier codes in M5Cardputer: Ctrl = 0x80, Shift = 0x81, Alt = 0x82, Fn = 0xFF, Opt = 0x00 (CPT Keyboard_def.h:13-18). HID usage codes for printable keys are in `_kb_asciimap` (Keyboard_def.h:45-175).

M5Stack's ADV demo firmware uses a different Fn layer (DEMO main/hal/keyboard/keyboard.cpp:164-224):
- Fn + letter gives the shifted letter.
- Fn + digits gives nothing (no F1-F12).
- Fn + `` ` `` gives Esc, Fn + Backspace gives Delete.
- Arrows are the same as M5Cardputer.
- Opt maps to HID Left GUI.

The physical matrix and remap are identical in both sources. The layers are firmware policy, not hardware.

## 5. Audio (ES8311 codec, NS4150B amplifier)

| Item | Value | Source |
|---|---|---|
| Codec | ES8311 (U6) | SCH p3 |
| I2C address | 0x18. CE pin tied to AGND; CE low gives 0x18. | SCH p3 netlist; ES-UG §6 I2C interface, p.10; UNI M5Unified.inl:554 |
| I2C bus | CCLK = GPIO9, CDATA = GPIO8 (internal bus) | SCH p3 |
| I2C clock used | 100 kHz (`in_i2c_bulk_write` default) | UNI M5Unified.inl:534 |
| MCLK pin | **not connected** (single-pin net). Codec clocks from BCLK (REG01 bit 7 = 1). | SCH p3 netlist; ES-DS p.14 (REG01 MCLK_SEL: 1 = from BCLK) |
| BCLK (SCLK) | GPIO41 | SCH p3; UNI M5Unified.inl:2605 |
| LRCK | GPIO43 | SCH p3; UNI M5Unified.inl:2606 |
| DOUT (ESP → DSDIN) | GPIO42 | SCH p3; UNI M5Unified.inl:2607 |
| DIN (ASDOUT → ESP) | GPIO46 | SCH p3; UNI M5Unified.inl:2258 |
| DAC output | OUTP only, through C30 (22 µF) to net DAC_P. OUTN is unconnected. Mono. | SCH p3 |
| Speaker amp | NS4150B (U5), 1 W into 8 Ω. INP fed from DAC_P. | SCH p3; DOCS |
| Amp enable (CTRL) | net AMP_EN: 10 kΩ pull-up to 3.3 V (R23), pulled low by Q4 (2N7002) when headphones are inserted. **No GPIO.** | SCH p3 netlist |
| Headphone jack | PJ-342 (J7), fed from DAC_P through 10 Ω (R25) | SCH p3 |
| Headphone detect | net HP_DET (jack switch, D3, R39 100 kΩ, R40 1 kΩ) drives Q4's gate only. **Not readable by software.** | SCH p3 netlist |
| Microphone | analog MEMS MSM381A3729H9BPC (U8), differential into MIC1P/MIC1N | SCH p3 |
| I2S ports in M5Unified | speaker I2S_NUM_1; mic default I2S_NUM_0 on the same pins | UNI M5Unified.inl:2609; Mic_Class.hpp:96 |
| Speaker default sample rate (M5Unified) | 48 kHz | UNI Speaker_Class.hpp:49 |

Register writes made by M5Unified (all values hex).

Speaker enable (UNI M5Unified.inl:1083-1104):

| Reg | Value | Meaning (ES-DS) |
|---|---|---|
| 0x00 | 0x80 | CSM power on |
| 0x01 | 0xB5 | MCLK from BCLK, MCLK_ON, BCLK_ON, CLKDAC_ON, ANACLKDAC_ON |
| 0x02 | 0x18 | DIV_PRE = 0, MULT_PRE = 3 (×8) |
| 0x0D | 0x01 | power up analog |
| 0x12 | 0x00 | power up DAC |
| 0x13 | 0x10 | enable HP drive output |
| 0x32 | 0xBF | DAC volume 0 dB |
| 0x37 | 0x08 | bypass DAC equaliser |

Speaker disable writes nothing.

Mic enable (UNI M5Unified.inl:1498-1524):

| Reg | Value | Meaning |
|---|---|---|
| 0x00 | 0x80 | CSM power on |
| 0x01 | 0xBA | MCLK from BCLK, MCLK_ON, BCLK_ON, CLKADC_ON, ANACLKADC_ON |
| 0x02 | 0x18 | ×8 |
| 0x0D | 0x01 | power up analog |
| 0x0E | 0x02 | enable PGA and ADC modulator |
| 0x14 | 0x10 | select MIC1P-MIC1N, minimum PGA gain |
| 0x17 | 0xBF | ADC volume 0 dB |
| 0x1C | 0x6A | ADC EQ bypass, digital DC-offset cancel |

Mic disable: 0x0D = 0xFC, 0x0E = 0x6A, 0x00 = 0x00.

Notes:
- Each enable path rewrites REG01 with DAC-only or ADC-only clocks. In M5Unified, speaker and mic are therefore not active at the same time. A full-duplex driver needs REG01 = 0xBF or similar (inferred).
- With MULT_PRE = ×8 and the codec clocked from BCLK, a 16-bit stereo frame (BCLK = 32·fs) gives an internal 256·fs clock (inferred from ES-DS REG02, p.15).
- ES8311 accepts standard clock ratios 64/128/256/384/512·fs (ES-DS p.8).
- Constraint: with MULT_PRE = 2 or 3, `mclk_prediv` must be > 1 MHz when DVDD is 3.3 V (ES-DS p.11, note 1). DVDD here comes from the 3.3 V rail (SCH p3).
- What moves the bias at the output, which the amplifier always hears:

| Register | What the documents say | What they leave open |
|---|---|---|
| 0x0D bits 1:0, VMIDSEL | 0 = VMID off, 1 = charge at normal speed, 2 = normal operation, 3 = charge fast (ES-DS p.18, ES-UG p.18). VMID has a capacitor of 1 µF (ES-UG p.6) | How long either charge takes, and how VMID falls at 0 |
| 0x0D bits 7:2 | Power of the analogue part, its bias and the references of ADC and DAC, 1 = off (ES-DS p.18). For standby ES-UG p.18 wants these bits at 1 | Whether the output is held or floats without them |
| 0x13 bit 4, HPSW | 0 = drive for a line output, 1 = drive for headphones (ES-DS p.20) | It is a choice of driver. No register is described that disconnects the output |
| 0x12 bit 1, PDN_DAC | 1 = DAC off (ES-DS p.19). Bit 0 turns on "reference circuits for DAC output" | What the output does without the DAC. On a Cardputer ADV a pop is heard when it goes off and on under a standing bias, and none when it stays on and only BCLK stops |
| 0x00 | Bits 4:0 reset digital blocks "except control port block", bit 7 is the power of the state machine (ES-DS p.14, ES-UG p.17-18) | Whether the state machine takes the analogue power with it. Inferred: it can, as it also runs the stages of the power-up (0x0B, 0x0C) |
| 0x37 bits 7:4 | Ramp of the digital volume (ES-UG p.29) | Nothing: it never touches the bias |
| BCLK stops | Not described. The stages of the power-up are counted in LRCK (ES-DS p.17-18), so they need it | Inferred: VMID and the output driver are analogue and stay |

- Current of the ES8311: 8 mA in normal operation at AVDD = 3.3 V, 0 µA in power-down (ES-DS p.12). None is given for the bias alone.
- Inferred: with MCLK = BCLK, DIV_PRE = 0 and MULT_PRE = 3, BCLK must exceed 1 MHz. A 16-bit stereo frame at 32·fs needs fs > 31.25 kHz. Low rates such as 8 or 16 kHz need a different REG02 setting or a wider I2S frame.

## 6. Other peripherals

| Item | Value | Source |
|---|---|---|
| IMU | BMI270 (U7), I2C address **0x69** (SDO pulled up by R43 3.3 kΩ; SCH label "7-bit Address 69H") | SCH p3; UNI imu/BMI270_Class.hpp:80 |
| IMU bus | SDX = GPIO8, SCX = GPIO9 (internal bus). M5Unified uses 400 kHz and also tries 0x68. | SCH p3; UNI BMI270_Class.hpp:83; IMU_Class.inl:80-82 |
| IMU interrupts | INT1 and INT2 not connected | SCH p3 |
| IR transmitter | GPIO44 → IR LED → 22 Ω (R14) → GND. Active high, direct drive, no transistor. | SCH p1 |
| Battery ADC | GPIO10 (ADC1). Divider R8/R12 = 100 kΩ/100 kΩ from VBAT_IN, 100 nF (C10). Ratio 2.0. | SCH p1; UNI Power_Class.inl:1020-1027 |
| Charger | TP4057. CHRG/STDBY are not routed to any GPIO. | SCH p1 |
| Battery | 1750 mAh, changed to 1500 mAh per the docs version history | DOCS |
| microSD | CS GPIO12, MOSI GPIO14, CLK GPIO40, MISO GPIO39 (SPI mode, 33 Ω series) | SCH p1; UNI M5Unified.inl:227; DEMO hal_config.h:10-13 |
| SD bus sharing | Shared with the EXT header SPI (SCK/MOSI/MISO = 40/14/39, EXT CS = GPIO5). **Not shared with the display.** | SCH p1, p4 |
| Grove (HY2.0-4P) | pin 1 SCL = GPIO1, pin 2 SDA = GPIO2, pin 3 VCC = 5 V (switch SW2 selects +5VOUT or +5VIN), pin 4 GND; 10 kΩ pull-ups | SCH p1; DOCS |
| RGB LED | WS2812 on the Stamp, data GPIO21, powered from BL_3V3 (see 2.4) | STAMP |
| Buttons | BTN2 = G0 (boot/user), BTN1 = EN (reset) | SCH p1 |
| USB | native USB on the Stamp USB-C: D- = GPIO19, D+ = GPIO20 | STAMP |
| FPC1 (8-pin, ADV board) | GND, 3V3, GND, 5VOUT, IO1 = G7, IO2 = G8, IO3 = G9, GND. Purpose not documented. | SCH p1 |

### 6.1 EXT 2.54 mm 14-pin header

The schematic numbers pins sequentially (SCH p4, P3 "HDR-SMD_14P-P2.54"). The docs table pairs odd and even pins differently (DOCS).

| SCH pin | Signal | GPIO | DOCS pin |
|---|---|---|---|
| 1 | RESET | G3 | 1 |
| 2 | INT | G4 | 3 |
| 3 | BUSY | G6 | 5 |
| 4 | SCK | G40 | 7 |
| 5 | MOSI | G14 | 9 |
| 6 | MISO | G39 | 11 |
| 7 | CS | G5 | 13 |
| 8 | GPS-TX (ESP RX) | G15 | 14 (UART_RX) |
| 9 | GPS-RX (ESP TX) | G13 | 12 (UART_TX) |
| 10 | SCL | G9 | 10 |
| 11 | SDA | G8 | 8 |
| 12 | 5VOUT | - | 6 |
| 13 | GND | - | 4 |
| 14 | 5VIN | - | 2 |

Each DOCS pin is matched to a SCH pin by signal name. Verify the physical numbering on the board before wiring. The internal I2C bus (TCA8418, ES8311, BMI270) is exposed on this header.

M5Stack's LoRa cap uses NSS = G5, RST = G3, BUSY = G6, DIO1 = G4, UART TX = G13, RX = G15 (DEMO hal_config.h:14-19).

## 7. Memory

| Item | Value | Source |
|---|---|---|
| SoC | ESP32-S3FN8: 8 MB in-package quad SPI flash, **no PSRAM** | S3DS p.13 (ordering table: "ESP32-S3FN8 8 MB (Quad SPI)", no PSRAM column entry); DOCS |
| ROM | 384 KB | S3DS p.4 |
| SRAM | 512 KB on-chip | S3DS p.4 |
| Free heap without Wi-Fi | Not documented by Espressif as a figure. Measure on device. | IDF api-guides/memory-types and performance/ram-usage (no figures given) |
| Free memory with Wi-Fi running (no PSRAM) | "Available memory (KB)": Iperf rank 133.9, Default rank 183.9, Minimum rank 273.6 | IDF api-guides/wifi-driver/wifi-performance-and-power-save, ESP32-S3 throughput table (stable docs) |

Notes:
- The Wi-Fi table figures come from Espressif's iperf test app. They are not a typical application.
- The "Default" rank uses 8/32/32 static RX/dynamic RX/dynamic TX buffers, 32 KB TCP windows and a 32 KB instruction cache (same IDF page).
- The instruction and data cache are carved from internal SRAM. Shrinking them increases available RAM (IDF ram-usage, "Change cache size").
- DMA buffers must be in internal DRAM and word aligned (IDF memory-types, "DMA-Capable Requirement"). With no PSRAM, a full 240×135×2 = 64,800-byte frame buffer comes out of internal SRAM.
- M5Stack's ADV firmware uses a 4 MB factory app partition at 0x10000 (DEMO partitions.csv).

## 8. Contradictions found between sources

| Topic | Conflict | Resolution |
|---|---|---|
| Rotation numbering | GFX026: offset_rotation 0 + setRotation(1). GFX 0.3.1: offset_rotation 1 + rotation 0. Both land on internal rotation 1 at start. CPT examples still call `setRotation(1)`. Inferred from `Panel_LCD::setRotation`: under 0.3.1 that call selects internal rotation 2 (portrait). No source states this; not tested. | Use the internal-rotation table in 2.2. Do not copy library rotation numbers. |
| Display SPI host | M5GFX uses SPI3 (BD:960). NuttX uses SPI2 for the LCD and SPI3 for SD (NX, original Cardputer). | Either works. Neither gets IO MUX in 1-bit mode with stock IDF (section 3). |
| Panel read clock | M5GFX reads at 16 MHz. ST TSCYCR min is 150 ns (≈6.6 MHz). | Use ≤ 6.6 MHz for reads (GSCAN, RDDID) unless tested otherwise. |
| EXT header numbering | DOCS table vs SCH sequential numbering | See 6.1. Check on the board. |
| UART naming | SCH labels G15 "GPS-TX" and G13 "GPS-RX" (module's view). DOCS calls G13 UART_TX and G15 UART_RX (ESP view). | DEMO configures ESP TX = G13, RX = G15. |
| RGB LED "PWR_EN G38" | DOCS lists G38 under the RGB LED. M5Unified/M5GFX treat G38 only as backlight. | STAMP shows one load switch powering both. |
| Fn layer | M5Cardputer: Fn + digits = F1-F12. ADV demo firmware: Fn + letters = uppercase, no F-keys. | Firmware choice only. |
| TCA8418 I2C clock | Library uses 400 kHz. Device supports 1 MHz. ES8311 writes in M5Unified use 100 kHz. | Shared bus runs at the slowest device's need. ES8311 is rated "up to 400 kbps" (ES-DS p.8), so 400 kHz is the common ceiling for the internal bus. |
| Stamp schematic revision | DOCS links "Sch_StampS3_v0.3.3" as the Stamp-S3A schematic | The Stamp-S3A may differ in details (antenna, LDO). Pin roles match all code sources. |

## 9. Unverified: check on the device

### 9.1 Display
1. 80 MHz write clock on GPIO matrix (SPI2 and SPI3). Check for corruption with a checker pattern over long runs and at temperature.
2. 80 MHz with SPI2 MOSI/CLK routed manually through IO MUX function 2 on GPIO35/36. Compare with the GPIO-matrix result.
3. Highest reliable write clock between 40 and 80 MHz, and which SPI source clocks and dividers ESP-IDF actually offers on ESP32-S3 (inferred above to be 40 or 80 only).
4. GSCAN (0x45) readback over 3-wire half-duplex: reliable read clock, and whether the scanline count is usable for tear-free updates. Total line count depends on porch settings.
5. Whether FRCTRL2/PORCTRL changes (for example a lower frame rate) are stable on this panel. M5GFX deliberately leaves them at defaults because of panel variation on other boards.
6. Panel ID: RDDID should give 0x81 under mask 0xFB (BD:977-981). Read the full ID to record the panel vendor.
7. MADCTL/offset table: confirm all four internal rotations visually, especially the off-by-one rows (53 vs 52).
7a. Whether `setRotation(1)` under M5GFX 0.3.1 really gives portrait (inferred in section 8). This only matters when comparing against M5Stack firmware.

### 9.2 Backlight and LED
8. Brightness response of the AW35122 load-switch backlight at 256 Hz. Look for flicker or audible noise at other PWM frequencies.
9. WS2812 behaviour while the backlight PWM duty is below 100 % (its supply is chopped).

### 9.3 Audio
10. Full-duplex ES8311 (speaker + mic at once, REG01 = 0xBF, both I2S directions on one port).
11. Usable sample rates with MCLK = BCLK (8, 16, 44.1, 48 kHz), within the documented mclk_prediv > 1 MHz limit (section 5). Check which BCLK/fs ratio and REG02 setting work per rate.
12. Internal bus at 400 kHz with all three devices (ES8311 is rated up to 400 kbps, ES-DS p.8; M5Unified writes it at 100 kHz).
13. Speaker cut-off on headphone insert (hardware-only). Confirm software cannot detect it.

### 9.4 Keyboard, bus and other peripherals
14. TCA8418 alone supports 1 MHz, but the ES8311 limit (400 kbps) caps the shared bus at 400 kHz.
15. Key ghosting / maximum simultaneous keys on the 7 × 8 matrix (no diodes are shown on SCH p2).
16. Battery ADC calibration: divider tolerance and ADC1_CH9 attenuation choice; full/empty voltages.
17. microSD maximum SPI clock on GPIO 40/14/39 through the GPIO matrix, and behaviour with an EXT-header SPI device on the same bus.
18. FPC1 (G7/G8/G9) purpose.
19. Stamp-S3A differences from the StampS3 v0.3.3 schematic.

### 9.5 Memory
20. Free heap with Wi-Fi connected and a secure download running. Without a connection: section 10.

## 10. Measured on a device

One Cardputer ADV, December 2026, ESP-IDF 6.1.1, SPI2 through the GPIO matrix, writing at 40 MHz and reading at 6 MHz over the shared data line.

| Question | Result |
|---|---|
| Panel ID (`04h`) | `81 81 B3`. The answer starts with one empty bit, as the datasheet draws it |
| Line counter (`45h`), format | Also one empty bit first, then 16 bits. Without skipping it the value is half the line |
| Line counter, delay | **The answer is the line from when the panel was last asked**, not the current one. Not in the datasheet. Deselecting the panel in between does not help, asking twice does |
| Line counter, range | Stands at 1 for 1.17 ms, which is the 24 lines of both porches, then runs from 14 to 333 through the 320 lines of the controller's memory. Memory line 40, the first visible one, is counter 54 |
| Refresh | 16.812 ms, 59.48 Hz, 48.9 µs per line. Six measurements of 2 s each agree within 7 µs |
| Low byte first (`B0h`, ENDIAN = 1) | Works, checked by reading the memory back (`2Eh`) |
| 5 to 6 bits (`B0h`, EPF) | `00` adds a zero: white is stored as F8 FC F8. `10` repeats the highest bit: FC FC FC, and greys have no tint. `11` copies the lowest bit of green into red and blue |
| Full frame of 240 × 136 pixels in 15 transfers | 13.40 ms, 13.06 ms of it data |
| Waking up | 146 ms from reset to the first picture |
| Start of the system (`tests/device/start`) | The first picture is sent 474 ms after a restart, with an image of 1.51 MB. The system's first code runs after 304 ms. Until then the bootloader reads and checks the image, 169 ms for each MB of it, measured with images of three sizes. Then 6 ms to `app_main`, 1 ms to start the slots, the apps and the screen, 147 ms until the panel is awake and 16 ms for the picture |
| Flash | GigaDevice, 8 MB, runs in QIO mode at 80 MHz |
| App code from its own flash region, mapped at `43000000h` | 1024 pixels take 14,356 cycles, the same code in the system 14,355. With an empty cache 20,222 and 19,861 |
| Erasing and writing flash while that app runs | It survives. Everything in flash stands still for 43 ms per erased 64 KB, 16 ms per 4 KB, 8 ms per 4 KB written |
| New app in the same place | 281 of 1368 bytes still read as the old one through the data view until its cache is invalidated, then none |
| Free heap after start, nothing running | 407 KB in 4 blocks, the largest 347 KB, in the window test's small firmware |
| Wi-Fi and Bluetooth LE in the firmware, both off | 351 KB free, the largest block 288 KB |
| The Bluetooth controller's code in flash instead of RAM | 16 KB more free RAM, 90 KB more flash |
| Wi-Fi on, not connected | 28 KB. 33 ms the first time, then 5 ms. A scan of all channels takes 2.5 s |
| Bluetooth LE on, waiting for a connection | 55 KB, 12 ms |
| Both on | 260 KB free, the largest block 220 KB |
| Both off again | All of it comes back, five times out of five |
| Country in the beacon of a Wi-Fi router | Sent by 2 of 2 networks in reach |
| Free heap with the launcher on screen | 340,320 bytes, the largest block 286,720. Running apps costs the system 1,664 bytes when none is open |
| Opening an installed app (`tests/device/apps` at the tag `last-esp-idf`) | 0.5 ms. From Enter to the app's first picture on the panel 13.2 to 13.7 ms, at most 15.2 to 15.8 ms in 100 openings |
| 100 openings and closings of each test app | Free heap and the largest block are the same before and after, to the byte |
| Full frames drawn by an app | 59.6 per second, every refresh |
| Calling the system from an app | 1000 calls of `gfx_grey` take 36,230 cycles from the system, 35,087 to 36,126 from an app straight through the table and 69,719 to 71,249 through the stub. The stub costs 34 to 36 cycles a call, depending on where the code lies |
| An app that computes forever | The dialog comes after 3.0 to 3.1 s. Closing it worked 5 times out of 5 and lost no memory |
| Launcher before and after apps could run | 59.25 and 59.50 frames per second both times. Sending a frame took 13.1 ms before and 13.5 ms after, with 12 apps in the launcher before and 6 after |

### 10.1 microSD card, sound and motion sensor

The same device, one 32 GB card (SDHC, FAT32), SPI3 through the GPIO matrix at 20 MHz, through the app interface (`tests/device/services`).

| Question | Result |
|---|---|
| Card, first call of an app | 68 to 80 ms, card start and mount. 5.6 KB taken until the app ends, 384 bytes of it only once per start of the device |
| Card, missing | A call that finds no card returns `OS_NO_CARD` after 23 ms. The next search waits 0.5 s, calls in between return at once |
| Card, gone while a file is read | The read fails after 1 ms, the card is found again 67 ms after it is back |
| Card, gone while a file is written | With 100 bytes in the file's buffer, the next write fails after 1 ms and `os_close` reports the file as not saved. Simulated by holding chip select high, so a card that answers but stalls was not produced: each command then waits up to 1 s |
| High speed (CMD6, then 26.7 MHz) | The switch was accepted, but the card's next answer (`SEND_CSD`) came back malformed. After that the card ignored every command, CMD0 included, across restarts of the ESP32, until it was taken out and put back. SumiOS stays at 20 MHz in default mode, the fastest clock the GPIO matrix gives below the 25 MHz limit of that mode |
| Reading 1 MB, raw sectors | 1.31 MB/s at 20 MHz, three times the same bytes |
| Raw reads by the size of a call (`tests/device/card`) | 735, 1378, 1566 and 1645 KB/s with 1, 8, 32 and 128 sectors a call: 0.48 ms a call and 0.30 ms a sector, of which 0.21 ms are the sector on the wire. In the driver the check sum of a sector takes 31 µs and the status command after every call 98 µs. Into a buffer that does not start at a multiple of 4 bytes, 32 sectors a call give 729 KB/s |
| Files, 1 MB in blocks of 512 B, 4 KB, 16 KB | Writing 308, 922, 1247 KB/s. Reading 716, 1350, 1559 KB/s. Every word checked |
| Open and close a file | 2.3 ms in a folder with one entry, 25 ms in one with 500, which FAT searches from the start |
| Folder of 500 entries | Listed in 54 ms. Creating them took 37 s, removing them 14 s |
| Look up a path | 1.55 ms |
| Free space | 0 ms, from the count FAT keeps |
| ES8311 registers while a tone plays | `00`=80 `01`=B5 `0D`=02 `12`=00. `0D` reads 02 although 01 was written: the chip moves on to normal VMID by itself |
| Tone heard | Recorded through the device's own microphone at volume 5: the power at the tone's frequency falls by 138 to 9175 times when it stops. The microphone gives only zeros for the first 0.4 s after it is switched on |
| BMI270 without its program | Acceleration stays 0 and `INTERNAL_STATUS` 00. The 8 KB program is needed |
| BMI270 program | 128 writes of 64 bytes, at most 1.6 ms each on the shared bus, 220 ms in all. The flag for new data (`STATUS` bit 7) stays 0 afterwards, the data registers do change |
| Tilt, first call and later ones | 280 ms, then 0.3 ms |

### 10.2 Wi-Fi and Bluetooth through `components/radio`

The same device, `tests/device/radio` at the tag `last-esp-idf`, with nothing joined. An app's memory is one block of 79,616 bytes taken first, as an open app takes it.

| Question | Result |
|---|---|
| Free heap after the start, without the radios in the firmware | 396,832 bytes, the largest block 327,680 |
| The same with both linked, both off | 338,008 bytes, the largest block 270,336. Linking them costs 58,824 bytes and 57,344 of the largest block |
| Of that, the radio part itself | 9,063 bytes of static RAM, 4,096 of it the stack of its task. 9,424 more are what the network stack, the event loop and the station's interface keep from the start |
| Wi-Fi on and off 50 times with an app's memory taken | 1,150 ms for all 50, nothing failed, the same free heap and largest block before and after |
| Bluetooth on and off 50 times with an app's memory taken | 875 ms for all 50, the same before and after. The first time keeps 24 bytes for good |
| The drivers' first start while an app is open | When the network stack and the driver's locks were made at the first start, they took about 700 bytes in small blocks behind the app's memory. After the app closed, the largest free block stayed 94 KB smaller. Made at the start of the device, it is the same before and after |
| A search | 2,444 ms. 2 networks, both with a password, and their beacons agree on the country |
| Both on, with an app's memory taken | 172,988 bytes free, the largest block 131,072 |
| Too little memory | With 33.8 KB free both refuse to start and say so |
| The radio task's stack | At most 1,716 of its 4,096 bytes used over the whole run. Writing both stored records takes 1,628 bytes from a fresh task |
