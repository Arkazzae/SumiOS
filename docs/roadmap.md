# Development plan

SumiOS 0.1.0-alpha.6 uses ESP-IDF. Regular releases continue on ESP-IDF independently of the [native ESP32-S3 work](#native-esp32-s3). See [releasing](releasing.md) for the path to 0.1.0.

## Device checks for alpha.6 and later builds

| Area | In the development tree | Check before shipping |
| --- | --- | --- |
| Display | Seven faces, Weather, Agenda and optional Always On | Check wake from an app and home, an alert during sleep and power draw on battery |
| Weather | Six hourly values shared between the app and home | Fetch on Wi-Fi, restart offline, change city, lose the connection during a refresh |
| Calendar | Next reminder on Agenda | Check a change at midnight and a reminder that fires during playback |
| Playback | Separate buffers and a smaller ring under memory pressure | Repeat local file and live stream tests with the network active, including pause, retry and stop. Record the free heap and largest block |
| Terminal | Read-only commands, command history and text filters | Check a card with long names, UTF-8 and removal during a read |
| Rendering | ESP32-S3 dimming loop and portable reference | Keep device pixel comparisons and timings alongside the host screen tests |
| Radio | Optional album covers during playback | Measure free heap and the largest free block before, during and after a cover download on the device while streaming over HTTPS. Change stations mid-download and check for audio gaps |
| Packages | Interface 4 adds the two weather calls and `os_play_album` | Check an upgrade with interface 3 apps, then publish the new packages and check the store image before tagging |

## After the device checks

1. Measure the effect of simultaneous playback, portal access and downloads on the largest free block. Use the measurements to set memory budgets.
2. Expand Agenda to cover more events once Calendar has a compact way to share them without holding files open.
3. Review city selection, the battery cost of the dim clock and the terminal commands people use most before extending their settings.

## Native ESP32-S3

The [native build](../targets/s3/README.md) runs without ESP-IDF, FreeRTOS or esptool. The goal is to bring the rest of SumiOS to that build. These milestones have no release dates.

The native desktop has a temporary RAM build and a cold boot build. On a Cardputer ADV the [RAM tests](../targets/s3/README.md#cardputer-adv-ram-checks) verified 12 frames, interrupt-driven scheduler wakeups, sensor reads, FAT32 geometry and silent I2S DMA. A scheduled save to simulated NOR recovered the previous commit after a torn header. The USB hardware also transferred a test file in both directions against a RAM-backed FAT32 card. The internal RMT timer completed two frames with all outputs disconnected. The ROM readback check matched the release partition table. Cold boot and native flash writes still need a separate hardware run.

In [QEMU](../targets/s3/boot/README.md), the cooperative scheduler runs timers, input, sensor transactions, battery sampling, saves and redraws. Notes, a timer preset, QR records, Level calibration, language, brightness, volume, city and screen timeout survive cold boots. Tests recover the previous snapshot after an interrupted write. The [application tour](../targets/s3/app.md) runs 28 pinned packages, compares 120 frames with the host and switches between QR and Level 100 times with a stack guard. The [Passwords test](../targets/s3/app.md#passwords-and-2fa) checks SV01 files against the simulator and unlocks the saved account. Hardware entropy and key derivation still need device tests. The [wired keyboard and mouse](../targets/s3/usb/README.md) pass enumeration, press, release and exit checks against a simulated USB host. Physical USB HID and the return to serial mode still need testing on an ADV. Weather, News, Nami, Chat, Mail, FTP, GitHub, Docker and SSH run on the native [service layer](../targets/s3/svc/README.md) and show their offline screens until the Wi-Fi link exists. Bluetooth, the Wi-Fi link and the other 2 packages remain open. Set the time manually after boot. Register models exercise ADC calibration, speaker startup, DMA and shutdown. QEMU records silent [voice notes](../targets/s3/README.md#voice-notes) on a writable FAT32 fixture and checks playback, pause, resume and stop. A silent 48 kHz MP3 on a FAT16 fixture exercises decoding, resampling and continued playback through a package launch and close. A [virtual microSD card](../targets/s3/card/README.md) tests FAT16 and FAT32, directory and file writes, removal mid-copy, rejection of a changed package and a launch after reboot without the card. The [native USB transfer](../targets/s3/transfer.md) uses local confirmation per request. A simulated host installs Level after a refusal and verifies the entire flash on reboot. The [native USB Portal](../targets/s3/net/README.md) has its own CDC-NCM and IPv4 stack. A simulated USB host pairs through the desktop in QEMU. Host tests transfer files in both directions. Physical USB networking, the browser Store and app windows remain open. The loader selects a RAM-only rescue desktop on a bad image or a reset before confirmation.

Press H on the carousel to open the [shared shell](../targets/s3/home.c). QEMU verifies first setup, search, game covers, offline Settings, launch and recovery of the chosen home on reboot. The [offline converter](../targets/s3/README.md#convert-a-settings-backup) imports a release settings backup into a separate native volume. The [standalone installer](../targets/s3/install.md) saves and restores a full backup tied to one chip. Tests run a ROM model, boot the factory image and imported settings in QEMU and compare all flash bytes after recovery. Physical installation, drivers, power loss, recovery and online services still need work.

The package build can also install a [signed native system update](../targets/s3/update/README.md) from a virtual card into the inactive slot. QEMU checks startup, confirmation and fallback after a failed trial. The native format requires an existing native loader with the same apps partition. Physical A/B updates and migration from the current release remain untested.

### M1 Native Core

- Cold boot from flash to the full launcher and Settings on a test Cardputer ADV. Change a setting and verify it survives a power cycle.
- Verify scheduled input, drawing and flash writes on the board. Record heap and stack use over 100 app launches and check for leaks and stack overflows.
- Launch packaged apps from flash and microSD. Remove the card during a copy and verify that the previous app still opens.
- Boot a known good fallback after a corrupt image, a crash before confirmation or a missed startup deadline.

### M2 Native Offline

- Exercise the display, keyboard, battery monitor, sensors, speaker and microphone with networking off. Record and play back audio, then check pause, resume and stop during card access.
- Pair with the USB Portal, transfer a file and install an app offline over USB and from microSD. Interrupt each installation and reopen the previous version.

### M3 Native Full

- Recover from lost Wi-Fi and Bluetooth connections. Test DNS, reject invalid TLS certificates and reconnect the VPN after a network change.
- Stream audio while using the Portal and downloading apps. Compare memory use and audio gaps with the ESP-IDF build on the same board.
- Verify signed OTA updates to the inactive slot. Reject a bad signature and a mismatched image. Test power loss during writes, rollback after a failed trial and a successful update that preserves apps and settings.

Keep native images out of regular updates until all three milestones pass on hardware. Before switching existing devices, rehearse migration and recovery on a backed-up test unit. Verify that an interrupted migration leaves a bootable system and that restoring the ESP-IDF build preserves user data.
