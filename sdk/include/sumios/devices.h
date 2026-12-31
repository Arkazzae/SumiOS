/* Foreground devices. The system releases every resource on app exit.
 *
 * Only some official apps may use them. For any other id the calls return false:
 *   os_voice, os_record, os_replay   recorder, tuner and spectrum (mic), gameboy, nes, p8, sms, pce and video (speaker)
 *   os_ir                            remote
 *   os_hid, os_hid_send              keyboard, and sushi for report 1 alone
 *   os_turn                          keyboard, nightsky
 * os_notes is for every app. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { OS_VOICE_OFF, OS_MICROPHONE, OS_SPEAKER, OS_VOICE_RATE = 11025 };
/* Exclusive mono PCM, signed 16-bit. Up to 512 samples at a time. */
bool os_voice(int mode);
size_t os_record(int16_t *samples, size_t count);
/* False until the previous samples have played. Emulators and Video may queue up to 1024 samples in total. */
bool os_replay(const int16_t *samples, size_t count);

enum { OS_NOTES_MAX = 8 };
typedef enum { OS_SINE, OS_TRIANGLE, OS_SQUARE, OS_SAW } os_wave_t;
/* The notes that are down now, as MIDI numbers: 60 is middle C, 69 is 440 Hz. The system keeps those
 * that were there already, starts new ones and lets the missing ones fade. Count 0 lets all fade.
 * The first call, with or without notes, wakes the sound chip, so make it in open().
 *
 * False when the arguments are wrong, while music plays or starts, while the microphone or the
 * recorder has the sound, and always on the release build. */
bool os_notes(const uint8_t *notes, int count, os_wave_t wave);

/* Single 38 kHz frame. Address and command are in wire (LSB-first) order. */
bool os_ir(uint8_t address, uint8_t command, bool samsung);

enum { OS_HID_OFF, OS_HID_BLE, OS_HID_USB };
typedef struct {
    bool online, failed, pairing;
    int32_t code;
    char peer[33];
} os_hid_t;
bool os_hid(int transport);
void os_hid_state(os_hid_t *out);
/* False when the report was not taken. With `keyboard` a full USB queue is then emptied and every key
 * goes up. With `sushi` what waits stays, so the same report can be sent again. */
bool os_hid_send(unsigned report, const uint8_t *bytes, size_t size);
/* Raw gyro X,Y,Z at 16.4 units per degree per second. */
bool os_turn(int16_t xyz[3]);

/* Pedometer only. With background enabled the system samples while other
 * apps run or the display is off. Pause suspends both modes. */
enum { OS_STEPS_READ, OS_STEPS_BACKGROUND, OS_STEPS_PAUSE, OS_STEPS_RESET };
typedef struct {
    uint32_t count;
    bool background, paused, sensor, unsaved;
} os_steps_t;
bool os_steps(int action, os_steps_t *out);
