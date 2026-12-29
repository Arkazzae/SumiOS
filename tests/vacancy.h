/* The words that common/vacant.h draws beside the scene of a network app. */
#pragma once

#include "words.h"

static inline void vacancy_fits(void)
{
    static const text_place_t places[] = {
        {TEXT_LOADING, OS_FONT_17_BOLD, 216, 0},
        {TEXT_CANCELLED, OS_FONT_17_BOLD, 216, 0},
        {TEXT_NEEDS_SETUP, OS_FONT_17_BOLD, 216, 0},
        {TEXT_OFFLINE, OS_FONT_17_BOLD, 216, 0},
        {TEXT_DENIED, OS_FONT_17_BOLD, 216, 0},
        {TEXT_BUSY, OS_FONT_17_BOLD, 216, 0},
        {TEXT_LIMIT, OS_FONT_17_BOLD, 216, 0},
        {TEXT_CHANGED, OS_FONT_17_BOLD, 216, 0},
        {TEXT_LINK_FAIL, OS_FONT_17_BOLD, 216, 0},
        {TEXT_SETUP_HINT, OS_FONT_14, 134, 2},
        {TEXT_OFFLINE_HINT, OS_FONT_14, 134, 2},
        {TEXT_DENIED_HINT, OS_FONT_14, 134, 2},
        {TEXT_BUSY_HINT, OS_FONT_14, 134, 2},
        {TEXT_FAIL_HINT, OS_FONT_14, 134, 2},
        {TEXT_ABORT, OS_FONT_12_BOLD, 134, 0},
        {TEXT_AGAIN, OS_FONT_12_BOLD, 134, 0},
    };
    WORDS_FIT(places);
}
