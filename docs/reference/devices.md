# Notes, microphone, infrared, keyboard and gyroscope

[`sumios/devices.h`](../../sdk/include/sumios/devices.h). [`os_notes`](#os_notes) is for every app. Each of the others is **reserved for certain official apps**. Any other app gets `false`, in the simulator too.

| Calls | Apps |
| --- | --- |
| [`os_voice`](#os_voice), [`os_record`](#os_record), [`os_replay`](#os_replay) | `recorder`, and `tuner` and `spectrum` for the microphone only |
| [`os_ir`](#os_ir) | `remote` |
| [`os_hid`](#os_hid), [`os_hid_state`](#os_hid_state), [`os_hid_send`](#os_hid_send), [`os_turn`](#os_turn) | `keyboard` |

The system releases the devices when the app closes.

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

**Returns** `false` for wrong arguments, while music plays or starts, and while the recorder or an app's [`os_voice`](#os_voice) has the sound. On the release build it is always `false`, so show a message.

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

**Returns** `true` when that mode is now on. The native build refuses while music plays, and refuses the microphone while the sound chip is awake for something else.

## os_record

```c
size_t os_record(int16_t *samples, size_t count);
```

Takes what the microphone has heard, up to 512 samples (46 ms) a call. Returns how many it copied. It gives 0 for a larger `count` or when the microphone is not on.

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

Plays up to 512 samples. **Returns** `false` for more, or when the speaker is not on. The release system waits in the call until there is room for the samples. The native build does not wait and returns `false` while the last ones play: send the same ones again.

## os_ir

```c
bool os_ir(uint8_t address, uint8_t command, bool samsung);
```

Sends one infrared command at 38 kHz in the NEC format, or in Samsung's with `samsung`. The lowest bit goes first.

**Returns** `true` when it was sent. The release system waits until then, up to 160 ms. The native build returns at once, and `false` while the last command is on its way. Nothing tells whether a device received it.

## os_hid

```c
bool os_hid(int transport);
```

Makes the Cardputer a keyboard and mouse for a computer, over `OS_HID_BLE` (1) or `OS_HID_USB` (2). `OS_HID_OFF` (0) lets all keys go and disconnects.

**Returns** `true` when that way is now in use. Bluetooth is only in the release system, USB in the native build and in a release system built with `SUMIOS_USB_HID`.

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

Sends one report. Any other combination returns `false`.

- `report` 1, `size` 8: the keyboard. Modifiers, a zero, then up to six key codes of the USB HID tables.
- `report` 2, `size` 4: the mouse. Buttons, x, y and wheel, the last three signed.

A key stays down until a report without it, so send eight zeros after each press.

## os_turn

```c
bool os_turn(int16_t xyz[3]);
```

Reads how fast the device turns around its x, y and z axes, in 1/16.4 of a degree per second. The axes are those of the sensor. `false` when it does not answer. On the native build that includes the first 85 ms or so after the first call.
