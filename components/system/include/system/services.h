/* Between the app loader and the parts of the system that work for an app. */
#pragma once

#include <stdbool.h>

/* A stuck app is stopped by taking its task away. Between these two calls that would leave
 * something half done, such as a file or a lock, so it is stopped at the end of the call. They may
 * be nested, and are called only in the task of the app. */
void app_hold(void);
void app_release(void);

/* The app has ended, however it did. Each closes what the app left open. Called from the screen
 * task, also when the app has used nothing. */
void files_end(void);
void tone_end(void);
void tilt_end(void);
