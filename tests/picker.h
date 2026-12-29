/* The words of common/picker.h, the list of the files an app can open. */
#pragma once

#include "words.h"

static inline void picker_fits(void)
{
    static const text_place_t places[] = {
        {TEXT_TITLE, OS_FONT_17_BOLD, 150, 0},
        {TEXT_READING, OS_FONT_14, 216, 0},
        {TEXT_REFRESH, OS_FONT_12_BOLD, 160, 0},
        {TEXT_MORE, OS_FONT_12_BOLD, 140, 0},
        /* Beside a scene, and beside a card, which is smaller. */
        {TEXT_ERROR, OS_FONT_17_BOLD, 132, 2},
        {TEXT_REPAIR, OS_FONT_14, 132, 2},
        {TEXT_EMPTY, OS_FONT_17_BOLD, 132, 2},
        {TEXT_PUT, OS_FONT_14, 132, 2},
        {TEXT_NOCARD, OS_FONT_17_BOLD, 148, 2},
        {TEXT_INSERT, OS_FONT_14, 148, 2},
    };
    WORDS_FIT(places);
}
