# Development plan

[0.1.0-alpha.5](https://github.com/Arkazzae/SumiOS/releases/tag/v0.1.0-alpha.5) is the published test build. The work below is for the next build. See [releasing](releasing.md) for the path to 0.1.0.

## Next test build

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
