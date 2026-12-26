#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { S3_SILENT = -1, S3_SPEAKER_ERROR = -2 };
bool s3_speaker_pending(void);
#ifdef S3_CARD
/* Service the TX ring between emulated frames on the foreground task. */
void s3_speaker_feed(void);
#endif
/* Return the number of milliseconds until the next turn or a status above. */
int s3_speaker_step(uint32_t now, unsigned volume);
/* On every pass of the main loop. When the screen has been dark for a while without a sound, the
 * codec loses all power, and s3_speaker_pending says so until that is done. */
void s3_speaker_dark(bool dark, uint32_t now);
/* Where to start in es8311_charge followed by another sequence: behind the first, if the bias of
 * the codec stands. */
unsigned s3_codec_first(void);
