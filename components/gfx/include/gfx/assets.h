/* Fonts and icons built into the system. tools/font and tools/icons make them from the sources. */
#pragma once

#include "gfx/path.h"
#include "gfx/text.h"

/* Inter at the sizes and weights of the type scale in docs/design.md. */
extern const gfx_font_t gfx_font_inter_12_500;
extern const gfx_font_t gfx_font_inter_12_600;
extern const gfx_font_t gfx_font_inter_14_500;
extern const gfx_font_t gfx_font_inter_14_600;
extern const gfx_font_t gfx_font_inter_15_500;
extern const gfx_font_t gfx_font_inter_15_600;
extern const gfx_font_t gfx_font_inter_17_600;
extern const gfx_font_t gfx_font_inter_19_700;

/* Inter 600 with digits, colon, space and percent only. The clock uses a track of -32 at 62 px and
 * -23 at 44 px. */
extern const gfx_font_t gfx_font_clock_44;
extern const gfx_font_t gfx_font_clock_62;

/* Atkinson Hyperlegible Mono 500 at 13 px for the terminal, 8 px per character, with the Cyrillic
 * of JetBrains Mono. */
extern const gfx_font_t gfx_font_mono_13;

/* Inter 600 at 29 px with the lower case letters of every language the fonts cover, for the time
 * in words. */
extern const gfx_font_t gfx_font_words_29;

extern const gfx_icon_t gfx_icon_battery;
extern const gfx_icon_t gfx_icon_bell;
extern const gfx_icon_t gfx_icon_bluetooth;
extern const gfx_icon_t gfx_icon_calculator;
extern const gfx_icon_t gfx_icon_camera;
extern const gfx_icon_t gfx_icon_card;
extern const gfx_icon_t gfx_icon_clock;
extern const gfx_icon_t gfx_icon_done;
extern const gfx_icon_t gfx_icon_emulators;
extern const gfx_icon_t gfx_icon_file;
extern const gfx_icon_t gfx_icon_files;
extern const gfx_icon_t gfx_icon_games;
extern const gfx_icon_t gfx_icon_install;
extern const gfx_icon_t gfx_icon_lock;
extern const gfx_icon_t gfx_icon_moon;
extern const gfx_icon_t gfx_icon_music;
extern const gfx_icon_t gfx_icon_mute;
extern const gfx_icon_t gfx_icon_next;
extern const gfx_icon_t gfx_icon_notes;
extern const gfx_icon_t gfx_icon_pause;
extern const gfx_icon_t gfx_icon_play;
extern const gfx_icon_t gfx_icon_previous;
extern const gfx_icon_t gfx_icon_radio;
extern const gfx_icon_t gfx_icon_recorder;
extern const gfx_icon_t gfx_icon_remote;
extern const gfx_icon_t gfx_icon_search;
extern const gfx_icon_t gfx_icon_send;
extern const gfx_icon_t gfx_icon_settings;
extern const gfx_icon_t gfx_icon_snake;
extern const gfx_icon_t gfx_icon_sound;
extern const gfx_icon_t gfx_icon_store;
extern const gfx_icon_t gfx_icon_terminal;
extern const gfx_icon_t gfx_icon_text;
extern const gfx_icon_t gfx_icon_timer;
extern const gfx_icon_t gfx_icon_track;
extern const gfx_icon_t gfx_icon_weather;
extern const gfx_icon_t gfx_icon_wifi_1;
extern const gfx_icon_t gfx_icon_wifi_2;
extern const gfx_icon_t gfx_icon_wifi;
