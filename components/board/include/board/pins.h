/* Where everything is connected. Sources in docs/hardware.md, section 1. */
#pragma once

enum {
    PIN_PANEL_RESET = 33,
    PIN_PANEL_DATA_COMMAND = 34, /* Low for a command. */
    PIN_PANEL_DATA = 35,         /* Both directions. */
    PIN_PANEL_CLOCK = 36,
    PIN_PANEL_SELECT = 37,
    PIN_BACKLIGHT = 38, /* Also the power of the RGB LED. */
};
