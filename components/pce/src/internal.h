#pragma once
#include "pce/pce.h"
#include <string.h>
uint8_t pce_read(pce_t *, uint16_t);
void pce_write(pce_t *, uint16_t, uint8_t);
unsigned pce_step(pce_t *);
uint8_t pce_video_read(pce_t *, unsigned);
void pce_video_write(pce_t *, unsigned, uint8_t);
void pce_video_line(pce_t *, unsigned, unsigned, pce_line_t);
void pce_audio_write(pce_t *, unsigned, uint8_t);
void pce_audio_line(pce_t *, int16_t *);
static inline unsigned pending(pce_t *p)
{
    return (p->fired ? 4 : 0) | (p->status & 63 ? 2 : 0);
}
void pce_finish_dma(pce_t *);
void pce_blank(pce_t *, unsigned);
