/* Host only: the radio stage's reference. Decodes an MP3 file repeated
 * end to end, as the runner streams it, with the release's rule for a
 * stream that starts with an Info frame, and prints the FNV-1a of the
 * first `samples` samples, as the guest hashes what reaches the speaker.
 * Usage: reference file.mp3 samples */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio/mp3.h"

enum { FILE_MAX = 65536, COPIES = 64 };

int main(int argc, char **argv)
{
    static uint8_t file[FILE_MAX], all[FILE_MAX * COPIES];
    static int16_t pcm[MP3_MAX_SAMPLES];
    static mp3_t m;
    FILE *f = argc == 3 ? fopen(argv[1], "rb") : NULL;
    if (!f)
        return 2;
    size_t size = fread(file, 1, sizeof file, f);
    bool whole = feof(f);
    fclose(f);
    unsigned long samples = strtoul(argv[2], NULL, 10);
    if (!size || !whole)
        return 2;
    size_t total = 0;
    for (int i = 0; i < COPIES; ++i, total += size)
        memcpy(all + total, file, size);
    mp3_init(&m);
    bool decoded = false;
    unsigned long done = 0;
    uint32_t h = 2166136261u;
    for (size_t at = 0; done < samples && at < total;) {
        size_t used;
        int n = mp3_decode(&m, all + at, total - at, false, pcm, &used);
        if (!used)
            return 1;
        at += used;
        for (int i = 0; i < n && done < samples; ++i, ++done)
            h = (h ^ (uint16_t)pcm[i]) * 16777619u;
        if (n > 0)
            decoded = true;
        else if (decoded && m.info.frames)
            mp3_init(&m);
    }
    if (done != samples)
        return 1;
    printf("%08x\n", h);
    return 0;
}
