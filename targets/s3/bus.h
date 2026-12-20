#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { S3_BUS_MAX = 64 };
void s3_bus_init(void);
bool s3_bus_key_pending(void);
bool s3_bus_button(void);
bool s3_bus_write(uint8_t address, uint8_t reg, const uint8_t *data, size_t count);
bool s3_bus_read(uint8_t address, uint8_t reg, uint8_t *data, size_t count);
