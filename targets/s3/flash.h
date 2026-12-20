#pragma once

#include <stdbool.h>
#include <stdint.h>

/* All offsets relative to the native settings window. Transfers are
 * word-aligned. Programming may never cross a page boundary. */
enum { S3_VOLUME = 65536, S3_SECTOR = 4096, S3_PAGE = 256 };
bool s3_flash_read(unsigned offset, void *data, unsigned size);
bool s3_flash_program(unsigned offset, const void *data, unsigned size);
bool s3_flash_erase(unsigned offset);
