/* Where everything is connected. Sources in docs/hardware.md, section 1. */
#pragma once

enum {
    PIN_BUTTON = 0, /* G0, low while pressed. */
    PIN_I2C_DATA = 8,
    PIN_I2C_CLOCK = 9,
    PIN_BATTERY = 10,        /* Half the battery's voltage. */
    PIN_KEYBOARD_EVENT = 11, /* Low while the keyboard has something to say. */
    PIN_CARD_SELECT = 12,
    PIN_CARD_OUT = 14, /* This, PIN_CARD_IN and PIN_CARD_CLOCK also reach the back header. */
    PIN_PANEL_RESET = 33,
    PIN_PANEL_DATA_COMMAND = 34, /* Low for a command. */
    PIN_PANEL_DATA = 35,         /* Both directions. */
    PIN_PANEL_CLOCK = 36,
    PIN_PANEL_SELECT = 37,
    PIN_BACKLIGHT = 38, /* Also the power of the RGB LED. */
    PIN_CARD_IN = 39,
    PIN_CARD_CLOCK = 40,
    PIN_SOUND_CLOCK = 41, /* The codec also takes its main clock from here. */
    PIN_SOUND_OUT = 42,
    PIN_SOUND_FRAME = 43,
    PIN_IR = 44,
    PIN_SOUND_IN = 46,
};
