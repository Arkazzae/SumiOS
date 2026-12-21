#pragma once

/* Maps the apps partition for reading and finds the apps in it and on the
 * shelf, after the store has started. Tells how many there are. */
void s3_library_start(void (*send)(const char *));
