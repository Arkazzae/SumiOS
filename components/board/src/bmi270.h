/* Bosch's program for the BMI270, loaded at every start of the sensor. 8 KB in flash. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { BMI270_CONFIG_SIZE = 8192 };

extern const uint8_t bmi270_config[BMI270_CONFIG_SIZE];

enum { BMI270_ADDRESS = 0x69, BMI270_CHUNK = 64, BMI270_READY = -1, BMI270_ERROR = -2 };
typedef struct {
    bool (*read)(uint8_t address, uint8_t reg, uint8_t *data, size_t count);
    bool (*write)(uint8_t address, uint8_t reg, const uint8_t *data, size_t count);
} bmi270_bus_t;
typedef struct {
    unsigned phase, offset, remaining;
} bmi270_t;

/* Start from zero. Each step returns a delay in ms, READY with a first
 * sample, or ERROR after powering down. Stop also cancels a partial load. */
int bmi270_step(bmi270_t *sensor, const bmi270_bus_t *bus, int16_t out[3]);
bool bmi270_read(const bmi270_bus_t *bus, int16_t out[3]);
void bmi270_stop(bmi270_t *sensor, const bmi270_bus_t *bus);
