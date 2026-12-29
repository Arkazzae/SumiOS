/* Backlight policy while Torch is visible. The preference is never written.
 * With a PIN the ordinary inactivity timer must still be able to lock. */
#pragma once
#include "../../apps/torch/light.h"
#include "system/awake.h"

static inline uint8_t s3_torch_light(int level, bool foreground, bool locked, bool pin,
                                     uint8_t preference, int64_t now, awake_facts_t *facts)
{
    if (!foreground || locked || level < 0 || level > TORCH_MAX)
        return preference;
    if (level && !pin && facts->held < now + 1000000)
        facts->held = now + 1000000;
    return (uint8_t)((level * 255 + TORCH_MAX / 2) / TORCH_MAX);
}
