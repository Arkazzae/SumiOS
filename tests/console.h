/* The words around a game that the emulators with common/console.h share. */
#pragma once

#include "words.h"

static inline void console_fits(void)
{
    static const text_place_t places[] = {
        /* The list with nothing but the built-in game. */
        {TEXT_NO_CARD, OS_FONT_14_BOLD, 216, 0},
        {TEXT_EMPTY, OS_FONT_14_BOLD, 216, 0},
        {TEXT_READ_FAILED, OS_FONT_14_BOLD, 216, 0},
        {TEXT_PUT_GAMES, OS_FONT_12, 216, 0},
        {TEXT_REFRESH, OS_FONT_12_BOLD, 118, 0},
        {TEXT_BUILTIN, OS_FONT_12_BOLD, 80, 0},
        /* A screen of its own. */
        {TEXT_LOADING, OS_FONT_17_BOLD, 216, 0},
        {TEXT_SAVING, OS_FONT_17_BOLD, 216, 0},
        {TEXT_NO_RAM, OS_FONT_17_BOLD, 216, 0},
        {TEXT_CACHE, OS_FONT_17_BOLD, 216, 0},
        {TEXT_TOO_LARGE, OS_FONT_17_BOLD, 216, 0},
        {TEXT_BAD_SAVE, OS_FONT_17_BOLD, 216, 0},
        {TEXT_BACK, OS_FONT_14, 216, 0},
        /* The menu, and the one after a save that failed. */
        {TEXT_SAVE_FAILED, OS_FONT_15_BOLD, 216, 0},
        {TEXT_CACHE, OS_FONT_15_BOLD, 216, 0},
        {TEXT_PAUSED, OS_FONT_12_BOLD, 60, 0},
        {TEXT_RESUME, OS_FONT_15_BOLD, 204, 0},
        {TEXT_LEAVE, OS_FONT_15_BOLD, 204, 0},
        {TEXT_SAVE_LEAVE, OS_FONT_15_BOLD, 204, 0},
        {TEXT_RETRY, OS_FONT_15_BOLD, 204, 0},
        {TEXT_DISCARD, OS_FONT_15_BOLD, 204, 0},
    };
    static const text_place_t refused[] = {{TEXT_BAD_ROM, OS_FONT_17_BOLD, 216, 0}};
    WORDS_FIT(places);
    WORDS_FIT_BUT("ru", refused);
    both_fit(TEXT_SKIP, OS_FONT_15_BOLD, TEXT_AUTO, OS_FONT_14, 204);
    both_fit(TEXT_SKIP, OS_FONT_15_BOLD, TEXT_OFF, OS_FONT_14, 204);
}
