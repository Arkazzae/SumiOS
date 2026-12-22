#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Between os_notes in an app's callbacks and the turns of the speaker, all on one thread. */

bool s3_notes_open(void);  /* An app plays notes, or may at any moment: keep the codec awake. */
bool s3_notes_sound(void); /* A note is down or still fades. */
/* The queue has just started, with silence in every block. */
void s3_notes_start(void);
/* The first thing in each turn of the speaker, before it takes a block: goes on with what os_notes
 * left to do, and ends the notes when something else needs the sound. */
void s3_notes_step(void);
/* The next block, with the slot it is in. Silence when there is no note. */
void s3_notes_output(int16_t *samples);
/* The app is closed. What sounds fades out. */
void s3_notes_close(void);
/* Silence at once, for a volume of 0, a failure and before the codec sleeps. */
void s3_notes_clear(void);
