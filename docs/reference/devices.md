# Notes, microphone, infrared, keyboard and gyroscope

[`sumios/devices.h`](../../sdk/include/sumios/devices.h). [`os_notes`](#os_notes) is for every app. Each of the others is **reserved for certain official apps**. Any other app gets `false`, in the simulator too.

| Calls | Apps |
| --- | --- |
| [`os_voice`](#os_voice), [`os_record`](#os_record), [`os_replay`](#os_replay) | `recorder`, `tuner` and `spectrum` for the microphone only, `gameboy`, `nes`, `p8`, `sms`, `pce` and `video` for the speaker only |
| [`os_ir`](#os_ir) | `remote` |
| [`os_hid`](#os_hid), [`os_hid_state`](#os_hid_state), [`os_hid_send`](#os_hid_send) | `keyboard`, and `sushi` for the keyboard report only |
| [`os_turn`](#os_turn) | `keyboard`, `nightsky` |
| [`os_steps`](#os_steps) | `pedometer` |

For `sushi` the id is not enough: the package itself has to be on the signed list of official apps. An app from another source with this id gets `false`.

Foreground devices are released on close. The system can keep counting steps independently of an app.

## os_steps

```c
bool os_steps(int action, os_steps_t *out);
```

Reads the daily count into `out` and reports whether the sensor is responding, background counting is enabled, counting is paused, or the last save failed. Returns false for other callers, an invalid action or a null output pointer.

```c type
enum { OS_STEPS_READ, OS_STEPS_BACKGROUND, OS_STEPS_PAUSE, OS_STEPS_RESET };
typedef struct {
    uint32_t count;
    bool background, paused, sensor, unsaved;
} os_steps_t;
```

Use `OS_STEPS_READ` to read, `OS_STEPS_BACKGROUND` to toggle background counting, `OS_STEPS_PAUSE` to toggle pause in both modes and `OS_STEPS_RESET` to clear the count. The system saves changes to the switches immediately and checkpoints steps once a minute and when the app closes. With a local date, the first reading of a new day starts at zero.

<!-- frame
typedef struct { int count; bool refused; int16_t samples[512]; os_file_t *file; } state_t;
-->

## os_notes

```c
bool os_notes(const uint8_t *notes, int count, os_wave_t wave);
```

Says which notes are down now. The system plays them until a later call leaves them out: notes that were there already sound on, new ones start, missing ones fade in 120 ms. Call it again whenever a key goes down or up.

- `notes`: MIDI numbers from 0 to 127, each once, in any order. 60 is middle C, 69 is 440 Hz.
- `count`: at most `OS_NOTES_MAX` (8). 0 lets all fade.
- `wave`: `OS_SINE`, `OS_TRIANGLE`, `OS_SQUARE` or `OS_SAW`. The four are about equally loud.

```c
static const uint8_t chord[] = {60, 64, 67};
if (key->code == ' ' && key->kind != OS_REPEAT)
    a->refused = !os_notes(chord, key->kind == OS_PRESS ? 3 : 0, OS_TRIANGLE);
```

**Returns** `false` for wrong arguments, while music plays or starts, and while the recorder or an app's [`os_voice`](#os_voice) has the sound. Show a message then.

A note starts within 15 ms. When the sound chip sleeps, the first one takes about 50 ms more. So call `os_notes(NULL, 0, OS_SINE)` in `open`: it wakes the chip, which then stays awake until a minute has passed without a note. When a tone of [`os_tone`](system.md#os_tone) was on its way, the next note waits for its end in the queue, up to 60 ms.

- Tones mix with the notes, which get quieter under them.
- [`os_play`](play.md#os_play) and `os_voice(OS_SPEAKER)` work as if there were no notes. The notes end, and the calls after that return `false`.
- `os_voice(OS_MICROPHONE)` returns `false` while the chip is awake, so for up to a minute after the last note.
- With the volume at 0 nothing sounds. Notes that were down then stay silent until the next call.
- The notes end when the app closes.

## os_voice

```c
bool os_voice(int mode);
```

Takes the microphone or the speaker for the app's own samples: `OS_MICROPHONE` (1), `OS_SPEAKER` (2), or `OS_VOICE_OFF` (0) to let go. Both use 16-bit mono at `OS_VOICE_RATE` (11025) samples per second.

**Returns** `true` when that mode is now on. The device refuses while music plays, and refuses the microphone while the sound chip is awake for something else.

## os_record

```c
size_t os_record(int16_t *samples, size_t count);
```

Takes what the microphone has heard, up to 512 samples (46 ms) a call. Returns how many it copied. It gives 0 for a larger `count` or when the microphone is not on.

Sound goes on while a file call waits for the memory card. Up to 371 ms of it wait for Recorder, so call `os_record` until it gives fewer samples than you asked for. If more is missed, the recording ends. Tuner and Analyser get the newest 93 ms and lose what is older. Open files before you turn the microphone on.

```c
size_t n = os_record(a->samples, 512);
if (n)
    os_write(a->file, a->samples, n * sizeof *a->samples);
return now;
```

## os_replay

```c
bool os_replay(const int16_t *samples, size_t count);
```

Plays up to 512 samples. **Returns** `false` for more, or when the speaker is off. Recorder waits for the previous samples to play. Game Boy, NES, PICO-8 and Video can queue up to 1,024 samples in total so the display can keep updating. A call that would overflow the queue returns `false` and adds nothing.

With the volume at 0, a game or a film runs on without sound. Its samples are taken and dropped, so keep time by the clock and not by the queue. The sound comes back when the volume goes up. Recorder closes with a message instead.

## os_ir

```c
bool os_ir(uint8_t address, uint8_t command, bool samsung);
```

Sends one infrared command at 38 kHz in the NEC format, or in Samsung's with `samsung`. The lowest bit goes first.

**Returns** `true` when it was sent. The device returns at once, and `false` while the last command is on its way. Nothing tells whether a device received it.

## os_hid

```c
bool os_hid(int transport);
```

Makes the Cardputer a keyboard and mouse for a computer, over `OS_HID_BLE` (1) or `OS_HID_USB` (2). `OS_HID_OFF` (0) lets all keys go and disconnects.

**Returns** `true` when that way is now in use. `OS_HID_BLE` gives `false` when Bluetooth is off in Settings. `OS_HID_USB` gives `false` in two cases:

- The [USB Portal](../portal.md) has the port. The system then shows "USB Portal" and what to do over the app, until a key. The app cannot tell the reason.
- The port was let go a moment ago. It takes up to about 60 ms to go back to the serial connection, so ask again after that before you show an error.

Asking for one way lets go of the other, also when the answer is `false`.

## os_hid_t

```c type
typedef struct {
    bool online, failed, pairing;
    int32_t code;
    char peer[33];
} os_hid_t;
```

`online`: a computer is connected. `failed`: nothing is on, or Bluetooth failed. `pairing` and `code`: the computer wants the user to compare this code, -1 for none. `peer`: the name of the computer, or an empty text.

## os_hid_state

```c
void os_hid_state(os_hid_t *out);
```

Says how the connection is.

## os_hid_send

```c
bool os_hid_send(unsigned report, const uint8_t *bytes, size_t size);
```

Sends one report. Any other combination returns `false`, and so does a connection that is not there or a queue that is full.

- `report` 1, `size` 8: the keyboard. Modifiers, a zero, then up to six key codes of the USB HID tables.
- `report` 2, `size` 4: the mouse. Buttons, x, y and wheel, the last three signed. Only for `keyboard`.

A key stays down until a report without it, so send eight zeros after each press.

`true` means that the report waits its turn, not that the computer has it. Over USB up to 12 reports wait, and the computer asks for one about every 5 ms. When that queue is full:

- `keyboard` loses what waits, and the system lets all keys and buttons go. That suits somebody who types.
- `sushi` keeps what waits. Send the same report again later and nothing is lost or doubled.

`os_hid(OS_HID_OFF)`, a change of the way and the end of the app let all keys go. Over USB they also drop the reports that still wait, so give the last ones about 100 ms.

When the screen [locks](../owner/lock.md), the system releases all keys, drops pending keystrokes and closes the app's HID session. The Bluetooth controller can still send up to eight reports it already holds. Sushi uses a press and a release per character, so at most four of its key presses can still go out. The app draws nothing until the PIN is typed. Then `failed` is true: call `os_hid` again, and wait for the user to start typing again.

## os_turn

```c
bool os_turn(int16_t xyz[3]);
```

Reads how fast the device turns around its x, y and z axes, in 1/16.4 of a degree per second. The axes are those of the sensor. `false` when it does not answer. On the device that includes the first 85 ms or so after the first call.
