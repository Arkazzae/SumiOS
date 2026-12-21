/* Register values measured on a Cardputer ADV after the PHY was brought
 * up. Every value here was the same in all five complete runs, two
 * from one analog start state and three from the other. Run folders are
 * named in measured.c and in ../notes/phy.md, "Classification". */
#pragma once
#include <stdint.h>

/* A digital register field: bits in `mask` get `value`, others stay. */
typedef struct {
    uint32_t address, mask, value;
} phy_field_t;

/* One analog register. */
typedef struct {
    uint8_t block, reg, value;
} phy_analog_t;

/* Per-channel words measured on channels 1, 6 and 11. */
typedef struct {
    uint8_t channel;
    uint32_t spur;      /* NRX+0x048 */
    uint8_t hop_byte;   /* I2C_ANA+0x14c bits 31:24 and +0x168 bits 15:8 */
} phy_channel_word_t;

extern const phy_analog_t PHY_ANALOG_INIT[];
extern const unsigned PHY_ANALOG_INIT_COUNT;
extern const phy_analog_t PHY_ANALOG_RXFE[];
extern const unsigned PHY_ANALOG_RXFE_COUNT;
extern const phy_field_t PHY_DIGITAL_INIT[];
extern const unsigned PHY_DIGITAL_INIT_COUNT;
extern const phy_field_t PHY_DIGITAL_CLOSE[];
extern const unsigned PHY_DIGITAL_CLOSE_COUNT;
extern const phy_analog_t PHY_ANALOG_CLOSE[];
extern const unsigned PHY_ANALOG_CLOSE_COUNT;
extern const phy_channel_word_t PHY_CHANNEL_WORDS[];
extern const unsigned PHY_CHANNEL_WORD_COUNT;
