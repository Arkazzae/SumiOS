/* Data channel selection, Core Vol 6 Part B 4.5.8. */
#include "ll.h"

enum { CHANNELS = 37 };

unsigned ble_channel_count(const uint8_t map[5])
{
    unsigned n = 0;
    for (unsigned i = 0; i < CHANNELS; ++i)
        n += map[i / 8] >> (i % 8) & 1;
    return n;
}

static bool used(const uint8_t map[5], unsigned channel)
{
    return map[channel / 8] >> (channel % 8) & 1;
}

/* The used channel with this place among the used ones. */
static uint8_t remap(const uint8_t map[5], unsigned place)
{
    unsigned i = 0;
    for (; i < CHANNELS - 1; ++i)
        if (used(map, i) && !place--)
            break;
    return (uint8_t)i;
}

uint8_t ble_channel_1(uint8_t unmapped, const uint8_t map[5])
{
    unsigned n = ble_channel_count(map);
    return used(map, unmapped) || !n ? unmapped : remap(map, unmapped % n);
}

/* Reverses the bits inside each octet. */
static uint16_t permute(uint16_t v)
{
    v = (uint16_t)((v & 0x5555) << 1 | (v >> 1 & 0x5555));
    v = (uint16_t)((v & 0x3333) << 2 | (v >> 2 & 0x3333));
    return (uint16_t)((v & 0x0F0F) << 4 | (v >> 4 & 0x0F0F));
}

uint8_t ble_channel_2(uint32_t access, uint16_t counter, const uint8_t map[5])
{
    uint16_t id = (uint16_t)(access >> 16 ^ access);
    uint16_t v = counter ^ id;
    for (unsigned round = 0; round < 3; ++round)
        v = (uint16_t)(17u * permute(v) + id);
    v ^= id;
    uint8_t unmapped = v % CHANNELS;
    return used(map, unmapped) ? unmapped : remap(map, ble_channel_count(map) * v >> 16);
}
