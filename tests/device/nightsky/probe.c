/* Capture stationary accelerometer and gyro samples without installing anything. */
#include "app.h"
#include "axes.h"
#include "bmi270.h"
#include "bus.h"
#include "format.h"
#include "sumios/devices.h"
#include "usb.h"
#include "usb/hid.h"

static os_tilt_t acc;
const char *s3_app_id(void)
{
    return "nightsky";
}
bool os_tilt(os_tilt_t *v)
{
    *v = acc;
    return true;
}

static unsigned cycles(void)
{
    unsigned v;
    __asm__ volatile("rsr.ccount %0" : "=a"(v)::"memory");
    return v;
}

static void wait_us(unsigned start, unsigned us)
{
    while (cycles() - start < us * s3_ticks_us)
        ;
}

void probe(void)
{
    if (s3_clock_start() != 40) {
        usb_send("!clock\n");
        return;
    }
    const bmi270_bus_t bus = {s3_bus_read, s3_bus_write};
    bmi270_t sensor = {0};
    int16_t chip[3], g[3];
    s3_bus_init();
    usb_send("@sensor\n");
    int status;
    do {
        status = bmi270_step(&sensor, &bus, chip);
        if (status >= 0) {
            s3_ram_progress();
            wait_us(cycles(), (unsigned)status * 1000);
        }
    } while (status >= 0);
    unsigned start = cycles(), readings = 0;
    if (status == BMI270_READY) {
        os_turn(g);
        for (unsigned i = 0; i < 3800; i++) {
            unsigned at = cycles();
            if (!bmi270_read(&bus, chip))
                break;
            acc = tilt_from_chip(chip);
            unsigned us = (at - start) / s3_ticks_us;
            s3_hid_motion(us / 1000, &bus);
            if (os_turn(g)) {
                char line[80];
                s3_snprintf(line, sizeof line, "%u %d %d %d %d %d %d\n", us, acc.x, acc.y, acc.z,
                            g[0], g[1], g[2]);
                usb_send(line);
                readings++;
            } else if (us > 250000)
                break;
            wait_us(at, 16812);
        }
    }
    bmi270_stop(&sensor, &bus);
    usb_send(readings >= 3780 ? "@done\n" : "!data\n");
}
