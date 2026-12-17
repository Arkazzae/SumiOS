/* The internal bus with the keyboard, the sound chip and the motion sensor. */
#pragma once

#include "driver/i2c_master.h"

/* 400 kHz is as fast as the slowest of them goes. */
i2c_master_dev_handle_t i2c_device(uint8_t address);
