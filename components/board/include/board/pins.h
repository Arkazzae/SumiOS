/* Where everything is connected. Sources in docs/hardware.md, section 1. */
#pragma once

enum {
    PIN_BUTTON = 0, /* G0, low while pressed. */
    PIN_I2C_DATA = 8,
    PIN_I2C_CLOCK = 9,
    PIN_BATTERY = 10,        /* Half the battery's voltage. */
    PIN_KEYBOARD_EVENT = 11, /* Low while the keyboard has something to say. */
    PIN_PANEL_RESET = 33,
    PIN_PANEL_DATA_COMMAND = 34, /* Low for a command. */
    PIN_PANEL_DATA = 35,         /* Both directions. */
    PIN_PANEL_CLOCK = 36,
    PIN_PANEL_SELECT = 37,
    PIN_BACKLIGHT = 38, /* Also the power of the RGB LED. */
};
