/* Foreground devices. The system releases every resource on app exit.
 *
 * Only some official apps may use them. For any other id the calls return false:
 *   os_voice, os_record, os_replay   recorder, and tuner and spectrum without the speaker
 *   os_ir                            remote
 *   os_hid, os_hid_send, os_turn     keyboard */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { OS_VOICE_OFF, OS_MICROPHONE, OS_SPEAKER, OS_VOICE_RATE = 11025 };
/* Exclusive mono PCM, signed 16-bit. Up to 512 samples at a time. */
bool os_voice(int mode);
size_t os_record(int16_t *samples, size_t count);
/* The release build waits until there is room for the samples. The native build returns false until
 * the last ones have played. */
bool os_replay(const int16_t *samples, size_t count);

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
bool os_hid_send(unsigned report, const uint8_t *bytes, size_t size);
/* Raw gyro X,Y,Z at 16.4 units per degree per second. */
bool os_turn(int16_t xyz[3]);
