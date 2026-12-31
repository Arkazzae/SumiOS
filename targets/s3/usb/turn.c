/* Share the scheduler's BMI270 lease. Start the gyro only on demand.
 * Never sleep in a draw callback. */
#include "hid.h"
#include "../app.h"
#include "sumios/devices.h"
#include <string.h>

static struct {
    bool requested, started, valid;
    uint8_t fast;
    uint32_t since;
    int16_t xyz[3];
} gyro;

void s3_turn_reset(void)
{
    memset(&gyro, 0, sizeof gyro);
}

bool os_turn(int16_t xyz[3])
{
    os_tilt_t sample;
    bool sky = !strcmp(s3_app_id(), "nightsky");
    if (!xyz || (!sky && strcmp(s3_app_id(), "keyboard")) || !os_tilt(&sample))
        return false;
    gyro.requested = true;
    gyro.fast = sky ? 12 : 0; /* Fall back to the regular poll rate in manual mode. */
    if (!gyro.valid)
        return false;
    memcpy(xyz, gyro.xyz, sizeof gyro.xyz);
    return true;
}

bool s3_turn_fast(void)
{
    return gyro.fast;
}

void s3_hid_motion(uint32_t now, const bmi270_bus_t *bus)
{
    if (!gyro.requested)
        return;
    if (gyro.fast)
        --gyro.fast;
    if (!gyro.started) {
        /* 100 Hz, 2000 degrees/s, accelerometer and gyro powered. */
        const uint8_t cfg[] = {0xe8, 0}, power = 6;
        if (bus->write(BMI270_ADDRESS, 0x42, cfg, 2) &&
            bus->write(BMI270_ADDRESS, 0x7d, &power, 1)) {
            gyro.started = true;
            gyro.since = now;
        }
        return;
    }
    if (now - gyro.since < 85)
        return;
    uint8_t raw[6];
    gyro.valid = bus->read(BMI270_ADDRESS, 0x12, raw, sizeof raw);
    if (gyro.valid)
        for (int i = 0; i < 3; ++i)
            gyro.xyz[i] = (int16_t)(raw[2 * i] | raw[2 * i + 1] << 8);
}
