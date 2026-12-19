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

The goal is to run SumiOS without ESP-IDF. Work on this track is deferred. These milestones have no release dates.

The [RAM prototype](../targets/s3/README.md) runs until reset. An earlier three-tile build ran on a Cardputer ADV. The five-app build has only been tested offline. In [QEMU](../targets/s3/boot/README.md), a custom loader checks fixed image hashes and starts a RAM test if the primary image fails validation. The emulator can scan app packages. It cannot yet launch them or roll back after a crash.

### M1 Native Core

- Cold boot from flash to the full launcher and Settings on a test Cardputer ADV. Change a setting and verify it survives a power cycle.
- Run input and rendering under the native kernel with interrupts, timers and a scheduler. Record heap and stack use over 100 app launches and check for leaks and stack overflows.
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
