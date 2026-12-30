#pragma once
#include "pce/pce.h"
#include <string.h>
uint8_t pce_read(pce_t *, uint16_t);
void pce_write(pce_t *, uint16_t, uint8_t);
/* Accesses to hardware that cannot change what happens next in time. They give the byte read, or
 * nothing, with the cycles of waiting above bit 8, and -1 for everything that is not so simple. */
int pce_glance(pce_t *, unsigned);
int pce_place(pce_t *, unsigned, uint8_t);
void pce_map(pce_t *, unsigned window, uint8_t bank);
bool pce_ask(pce_t *, unsigned window);
void pce_run(pce_t *, unsigned to);
uint8_t pce_video_read(pce_t *, unsigned);
void pce_video_write(pce_t *, unsigned, uint8_t);
void pce_video_words(pce_t *, const uint8_t *, unsigned);
void pce_video_line(pce_t *, unsigned, unsigned, pce_line_t);
void pce_audio_write(pce_t *, unsigned, uint8_t);
void pce_audio_line(pce_t *, int16_t *);
static inline unsigned pending(const pce_t *p)
{
    return (p->fired ? 4 : 0) | (p->status & 63 ? 2 : 0);
}
void pce_finish_dma(pce_t *);
void pce_blank(pce_t *, unsigned);
