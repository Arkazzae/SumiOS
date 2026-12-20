/* Empty Layer III side information and main data. All samples are zero.
 * MPEG-1, mono, 32 kbit/s, no padding, 44100 or 48000 samples/s. */
#pragma once
#include "../card/files.h"

static bool silent_file(const char *path, bool high_rate, unsigned frames, unsigned tag)
{
    os_file_t *f = os_open(path, OS_WRITE);
    if (!f)
        return false;
    bool ok = true;
    if (tag) {
        uint8_t id3[10] = {'I','D','3',3,0,0,0,0,(uint8_t)(tag >> 7),(uint8_t)(tag & 127)};
        ok = os_write(f, id3, sizeof id3) && os_seek(f, 10 + tag);
    }
    uint8_t data[104] = {0xff, 0xfb, high_rate ? 0x14 : 0x10, 0xc0};
    for (unsigned i = 0; i < frames && ok; ++i)
        ok = os_write(f, data, high_rate ? 96 : sizeof data);
    return os_close(f) && ok;
}
