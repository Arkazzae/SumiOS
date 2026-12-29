/* The words around a game that the emulators with common/cartridge.h share. */
#pragma once

#include "words.h"

static inline void cartridge_fits(void)
{
    static const text_place_t places[] = {
        /* The two rows below the built-in game. */
        {TEXT_NO_CARD, OS_FONT_15_BOLD, 98, 0},
        {TEXT_EMPTY, OS_FONT_15_BOLD, 98, 0},
        {TEXT_CARD_ERROR, OS_FONT_15_BOLD, 98, 0},
        {TEXT_INSERT, OS_FONT_14, 186, 0},
        {TEXT_PUT_GAMES, OS_FONT_14, 186, 0},
        {TEXT_REINSERT, OS_FONT_14, 186, 0},
        {TEXT_BUILTIN, OS_FONT_12_BOLD, 80, 0},
        /* Beside the cartridge. */
        {TEXT_NO_CARD, OS_FONT_17_BOLD, 140, 2},
        {TEXT_READ_FAILED, OS_FONT_17_BOLD, 140, 2},
        {TEXT_BAD_ROM, OS_FONT_17_BOLD, 140, 2},
        {TEXT_UNSUPPORTED, OS_FONT_17_BOLD, 140, 2},
        {TEXT_BAD_SAVE, OS_FONT_17_BOLD, 140, 2},
        {TEXT_SAVE_FAILED, OS_FONT_17_BOLD, 140, 2},
        {TEXT_BACK, OS_FONT_14, 140, 0},
        /* The menu. */
        {TEXT_PAUSED, OS_FONT_12_BOLD, 60, 0},
        {TEXT_RESUME, OS_FONT_15_BOLD, 204, 0},
        {TEXT_LEAVE, OS_FONT_15_BOLD, 204, 0},
        {TEXT_SAVE_LEAVE, OS_FONT_15_BOLD, 204, 0},
        {TEXT_RETRY, OS_FONT_15_BOLD, 204, 0},
        {TEXT_DISCARD, OS_FONT_15_BOLD, 204, 0},
    };
    WORDS_FIT(places);
    both_fit(TEXT_NO_CARD, OS_FONT_15_BOLD, TEXT_REFRESH, OS_FONT_12_BOLD, 182);
    both_fit(TEXT_EMPTY, OS_FONT_15_BOLD, TEXT_REFRESH, OS_FONT_12_BOLD, 182);
    both_fit(TEXT_CARD_ERROR, OS_FONT_15_BOLD, TEXT_REFRESH, OS_FONT_12_BOLD, 182);
}
