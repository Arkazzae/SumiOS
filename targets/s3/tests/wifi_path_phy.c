/* The register model of test_phy.c for wifi_path_chip.c. */
int phy_tests(void);
#define main phy_tests
#include "test_phy.c"
#undef main
#include "wifi_path.h"

void phy_model_reset(void)
{
    reset_model();
    *slot(0x60006000u) = 0x06828040u;      /* its reset value */
    m.tsens = 0x57;
}

uint32_t phy_model_read(uint32_t a)
{
    return reg_read(NULL, a);
}

void phy_model_write(uint32_t a, uint32_t v)
{
    reg_write(NULL, a, v);
}

uint32_t *phy_model_slot(uint32_t a)
{
    return slot(a);
}

void phy_model_turn(unsigned knob, unsigned value)
{
    if (knob == PATH_LINE)
        m.tx_line = value;
    if (knob == PATH_LINE_CLEARS)
        m.tx_clears = value;
    if (knob == PATH_WARM)
        m.tsens = (uint8_t)value;
    if (knob == PATH_NO_LOCK)
        m.pll_never = value;
}

unsigned phy_model_loud(void)
{
    return m.loud_starts;
}
