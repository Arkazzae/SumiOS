/* A screenshot on the card: /screenshots/2026-12-29-140533.png. It is taken in
 * turns of the scheduler, so that the sound goes on, and stays the picture of
 * one moment as nothing is drawn and no key is read until it is done. */
#pragma once

#include "desktop.h"

/* Begins with the prepared picture. False when none may be taken, which the
 * banner then says. The strips of show.h are its memory from here until
 * s3_shot_busy is false again: between, nothing may render or show a picture,
 * start an app or hand a key on. */
bool s3_shot_start(desktop_t *d);
bool s3_shot_busy(void);
/* One turn: composes the picture once, or writes a sector or two. Until busy
 * is false. Then the banner has the answer. When the app or the view went away
 * meanwhile, d->shoot asks for another picture instead. */
void s3_shot_step(desktop_t *d);
