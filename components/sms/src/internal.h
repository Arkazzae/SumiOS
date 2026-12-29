#pragma once
#include "sms/sms.h"
#include <string.h>

/* A word and half of one, laid over bytes. */
typedef uint32_t __attribute__((may_alias)) word_t;
typedef uint16_t __attribute__((may_alias)) half_t;

uint8_t sms_read(sms_t *s, uint16_t addr);
void sms_write(sms_t *s, uint16_t addr, uint8_t v);
uint8_t sms_in(sms_t *s, uint8_t port);
void sms_out(sms_t *s, uint8_t port, uint8_t v);
unsigned sms_step(sms_t *s, bool irq);
void sms_run(sms_t *s, unsigned to);
void sms_render(sms_t *s, sms_line_t out);
static inline unsigned height(const sms_t *s)
{
    if (s->gg || (s->vr[0] & 6) != 6)
        return 192;
    unsigned mode = s->vr[1] & 24;
    return mode == 16 ? 224 : mode == 8 && s->pal ? 240 : 192;
}
