/* Foreground devices. The system releases every resource on app exit. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { OS_VOICE_OFF, OS_MICROPHONE, OS_SPEAKER, OS_VOICE_RATE = 11025 };
/* Exclusive mono PCM, signed 16-bit. Up to 512 samples at a time. */
bool os_voice(int mode);
size_t os_record(int16_t *samples, size_t count);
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
