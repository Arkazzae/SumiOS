# Night Sky

Explore the sky on a Cardputer ADV without a network connection. The map follows the **top edge** of the device. Imagine a line running up the middle of the keyboard, along the screen and out over that edge.

<img src="pictures/align-en.png" width="240" alt="Matching the measured elevation to the Moon"> <img src="pictures/moon-en.png" width="240" alt="Following the Moon"> <img src="pictures/orion-en.png" width="240" alt="The stars of Orion with their connections highlighted">

## First sighting

1. Set the system date, time and time zone. Check the place at the top of the map. With no saved choice the app uses the last available Weather location or asks for a city.
2. Press `P` to change it. Type a city name or choose **Coordinates**. For Warsaw enter `52.230 21.012`. Use a minus sign for south and west. The two numbers are latitude and longitude in degrees.
3. Press `C` and leave the device still for two seconds to measure the gyro's resting offset. Moving it restarts the count.
4. Pick a reference you can identify with the arrows. The Moon comes first when available. Hold the screen facing up, raise its far edge and sight along the middle towards the object. Turquoise shows your tilt, amber the expected altitude. Hold still and press `Enter` when they match.
5. Turn slowly. A turquoise dot at the top means tracking is on. Press `F`, type an object name and press `Enter`. The arrow points towards it. The angle at the bottom is the remaining distance across the sky.

The device measures tilt and rotation. You identify the reference and establish the compass direction. The app can check elevation within 3° but cannot verify that you aimed at the right object. A small heading error can build up as you move. Press `C` during tracking for a quick sighting, or `C` again to repeat the two-second measurement. A gap over 150 ms stops tracking.

The manual map works without motion data. Tracking needs a SumiOS build that gives `nightsky` access to [os_turn](../../docs/reference/devices.md#os_turn).

## Keys

| Key | Action |
| --- | --- |
| `Tab` or `Enter` on the map | Show commands |
| Arrows or `M` | Switch to manual mode. Arrows also pan the view |
| `F` | Find a body, bright star or constellation. Above-horizon objects come first. In manual mode the map centres on the selection |
| `Z`, `+`, `-` | Cycle through three magnifications |
| `L` | Toggle constellation lines and names |
| `N` | Toggle red light |
| Space | Hide or show labels and controls |
| `T` | Preview up to a week either way. Left and right move 15 minutes, up and down an hour. Enter keeps the offset and Esc cancels the change |
| `0` | Return to the current time. Calibration also returns to now |
| `Esc` | Dismiss a panel, clear a selection, leave tracking or close the app |

The clock in the top bar uses the system time zone. The left side shows azimuth clockwise from true north and altitude above the horizon. The Moon's percentage is the illuminated fraction. Moon and planet symbols are enlarged for readability.

## How it works

The catalogue holds 5,044 stars through magnitude 6, including 78 searchable names, and the figures of all 88 constellations. Serpens has two parts. [D3-Celestial data](https://github.com/ofrohn/d3-celestial/tree/7e720a3de062059d4c5400a379146a601d9010e0/data) © 2015 Olaf Frohn, [BSD 3-Clause](../../LICENSES/D3-Celestial-BSD-3-Clause.txt). The generated header is checked in. To rebuild it, run `python3 apps/nightsky/catalogue.py` or pass a folder containing the four source JSON files.

[sky.c](sky.c) uses [Paul Schlyter's orbital elements and corrections](https://stjarnhimlen.se/comp/ppcomp.html) for the Moon and seven other planets, with lunar parallax and precession of the star frame. The map uses a geometric horizon. Refraction, local obstructions and sky brightness are omitted. The calibration list excludes targets near the Sun, the horizon and the zenith.

[motion.c](motion.c) integrates all three gyro axes. The accelerometer corrects pitch and roll, and a stationary interval updates the gyro offset. A sighting supplies yaw. The sighting expires when the app closes or the location changes.

## Checks

From the repository root run `make build/host/app_nightsky && build/host/app_nightsky`. The tests use reference positions from PyEphem 4.2.1 at sea level with pressure zero, known rotations and screen comparisons.

Run `make sim APP=nightsky` to try the controls. Click the screen, press `C`, wait for the reference and move the elevation slider to the amber angle. Press `Enter` and hold a turn button.

A separate [RAM probe](../../tests/device/nightsky) measures stationary drift. Running `python3 -B tests/device/nightsky/measure.py PORT` restarts a connected board, streams about 64 seconds of readings over USB, then boots the installed firmware. Leave the board flat throughout. The probe shares the firmware build directory, so run it separately from a firmware build. Use `python3 -B tests/device/nightsky/measure.py --replay` to analyse an existing capture in `build/nightsky/still.txt` on the host. This measures drift at rest only.
