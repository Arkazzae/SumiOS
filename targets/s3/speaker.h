#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { S3_SILENT = -1, S3_SPEAKER_ERROR = -2 };
bool s3_speaker_pending(void);
/* Return the number of milliseconds until the next turn or a status above. */
int s3_speaker_step(uint32_t now, unsigned volume);
