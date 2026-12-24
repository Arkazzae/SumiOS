/* Included before every file of vendor_network_bridge: the switch, and the
 * registers of the chip in vendor_path.c. */
#pragma once
#include <stdint.h>
#define S3_VENDOR_ON 1
uint32_t *path_register(uint32_t address);
#define REG(address) (*path_register(address))
