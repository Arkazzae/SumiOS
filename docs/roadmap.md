# Development plan

The goal is the whole of SumiOS on a Cardputer started from its own flash. The milestones have no release dates. [What works](owner/README.md#what-works) says what has run where.

## Where it stands

The native desktop has a temporary RAM build and a cold boot build. On a Cardputer ADV the [RAM tests](../targets/s3/README.md#cardputer-adv-ram-checks) verified 12 frames, interrupt-driven scheduler wakeups, sensor reads, FAT32 geometry and silent I2S DMA. A scheduled save to simulated NOR recovered the previous commit after a torn header. The USB hardware also transferred a test file in both directions against a RAM-backed FAT32 card. The internal RMT timer completed two frames with all outputs disconnected. The ROM readback check matched the partition table of the installed 0.1.0-alpha.6. Cold boot and flash writes still need a separate hardware run.

In [QEMU](../targets/s3/boot/README.md), the cooperative scheduler runs timers, input, sensor transactions, battery sampling, saves and redraws. Notes, a timer preset, QR records, Level calibration, language, brightness, volume, city and screen timeout survive cold boots. Tests recover the previous snapshot after an interrupted write. The [application tour](../targets/s3/app.md) runs 30 packages, compares 122 frames with the host and switches between QR and Level 100 times with a stack guard. The [Passwords test](../targets/s3/app.md#passwords-and-2fa) checks SV01 files against the simulator and unlocks the saved account. Hardware entropy and key derivation still need device tests. The [wired keyboard and mouse](../targets/s3/usb/README.md) pass enumeration, press, release and exit checks against a simulated USB host. Physical USB HID and the return to serial mode still need testing on an ADV. Weather, News, Nami, Chat, Mail, FTP, GitHub, Docker and SSH run on the native [service layer](../targets/s3/svc/README.md) and show their offline screens until the Wi-Fi link exists. Bluetooth, the Wi-Fi link and the other 2 packages remain open. Set the time manually after boot. Register models exercise ADC calibration, speaker startup, DMA and shutdown. QEMU records silent [voice notes](../targets/s3/README.md#voice-notes) on a writable FAT32 fixture and checks playback, pause, resume and stop. A silent 48 kHz MP3 on a FAT16 fixture exercises decoding, resampling and continued playback through a package launch and close. A [virtual microSD card](../targets/s3/card/README.md) tests FAT16 and FAT32, directory and file writes, removal mid-copy, rejection of a changed package and a launch after reboot without the card. The [native USB transfer](../targets/s3/transfer.md) uses local confirmation per request. A simulated host installs Level after a refusal and verifies the entire flash on reboot. The [native USB Portal](../targets/s3/net/README.md) has its own CDC-NCM and IPv4 stack. A simulated USB host pairs through the desktop in QEMU. Host tests transfer files in both directions. Physical USB networking, the browser Store and app windows remain open. The loader selects a RAM-only rescue desktop on a bad image or a reset before confirmation.

Press H on the carousel to open the [shared shell](../targets/s3/home.c). QEMU verifies first setup, search, game covers, offline Settings, launch and recovery of the chosen home on reboot. The [offline converter](../targets/s3/README.md#convert-a-settings-backup) imports a settings backup of 0.1.0-alpha.6 into a separate volume. The [standalone installer](../targets/s3/install.md) saves and restores a full backup tied to one chip. Tests run a ROM model, boot the factory image and imported settings in QEMU and compare all flash bytes after recovery. Physical installation, drivers, power loss, recovery and online services still need work.

The package build can also install a [signed native system update](../targets/s3/update/README.md) from a virtual card into the inactive slot. QEMU checks startup, confirmation and fallback after a failed trial. The native format requires an existing native loader with the same apps partition. Physical A/B updates and migration from 0.1.0-alpha.6 remain untested.

### M1 Core

- Cold boot from flash to the full launcher and Settings on a test Cardputer ADV. Change a setting and verify it survives a power cycle.
- Verify scheduled input, drawing and flash writes on the board. Record heap and stack use over 100 app launches and check for leaks and stack overflows.
- Launch packaged apps from flash and microSD. Remove the card during a copy and verify that the previous app still opens.
- Boot a known good fallback after a corrupt image, a crash before confirmation or a missed startup deadline.

### M2 Offline

- Exercise the display, keyboard, battery monitor, sensors, speaker and microphone with networking off. Record and play back audio, then check pause, resume and stop during card access.
- Pair with the USB Portal, transfer a file and install an app offline over USB and from microSD. Interrupt each installation and reopen the previous version.

### M3 Network

- Recover from lost Wi-Fi and Bluetooth connections. Test DNS, reject invalid TLS certificates and reconnect the VPN after a network change.
- Stream audio while using the Portal and downloading apps. Record memory use and audio gaps.
- Verify signed OTA updates to the inactive slot. Reject a bad signature and a mismatched image. Test power loss during writes, rollback after a failed trial and a successful update that preserves apps and settings.

Keep these images out of published updates until all three milestones pass on hardware. Before switching existing devices, rehearse migration and recovery on a backed-up test unit. Verify that an interrupted migration leaves a bootable system and that restoring 0.1.0-alpha.6 preserves user data.
