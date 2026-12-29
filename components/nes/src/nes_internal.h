#pragma once

#include "nes/nes.h"
#include <string.h>

enum { MIRROR_LOW, MIRROR_HIGH, MIRROR_VERTICAL, MIRROR_HORIZONTAL, MIRROR_FOUR };

void nes_banks(nes_t *n, unsigned addr, uint8_t data);
void nes_cpu(nes_t *n, int end);
uint8_t nes_port_read(nes_t *n, unsigned port);
void nes_port_write(nes_t *n, unsigned port, uint8_t value);
void nes_picture(nes_t *n, int y, nes_scanline_t line, void *user);
bool nes_covered(nes_t *n, int y);
void nes_scroll(nes_t *n);
void nes_sound_write(nes_t *n, unsigned addr, uint8_t value);
uint8_t nes_sound_status(nes_t *n);
void nes_sound_tick(nes_t *n, unsigned dots, int16_t *pcm, size_t *count);
