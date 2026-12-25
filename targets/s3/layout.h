/* Which of its two layouts the keyboard has in the place that takes text. Only
 * Russian has a second one, which Alt and Shift switch (system/keymap.h). An
 * app and the search of the shell find it as they left it, until a restart. A
 * field of the system, often a password or an address, starts in Latin, and so
 * does the app with the passwords. */
#pragma once

#include "system/keymap.h"

/* The places, each with a number: nowhere, search, 63 for the apps and the
 * rest for the fields. Fields that follow each other need different numbers. */
enum {
    S3_PLACE_NONE,
    S3_PLACE_SEARCH,
    S3_PLACE_APPS,
    S3_PLACE_FIELDS = 65,
    S3_PLACE_ACCOUNT = S3_PLACE_FIELDS + 32,
    S3_PLACE_VAULT = 255,
};

bool s3_layout_second(const char *language);
/* Apps with the same place share a choice. Those of this repository that take
 * text have one each. */
unsigned s3_layout_app(const char *id);
/* Before the keys are read: where they go now. */
void s3_layout_place(keymap_t *keys, unsigned place);
/* The keys have switched it. */
void s3_layout_keep(const keymap_t *keys);
