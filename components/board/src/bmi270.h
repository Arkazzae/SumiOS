/* Bosch's program for the BMI270, loaded at every start of the sensor. 8 KB in flash. */
#pragma once

#include <stdint.h>

enum { BMI270_CONFIG_SIZE = 8192 };

extern const uint8_t bmi270_config[BMI270_CONFIG_SIZE];
