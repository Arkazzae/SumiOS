/* Between the app loader and the parts of the system that work for an app. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* A stuck app is stopped by taking its task away. Between these two calls that would leave
 * something half done, such as a file or a lock, so it is stopped at the end of the call. They may
 * be nested, and are called only in the task of the app. */
bool app_is_vpn(void);
bool app_is_chat(void);
const char *app_caller(void);
void connect_end_app(void);
void devices_end_app(void);
void vault_end_app(void);
void app_hold(void);
void app_release(void);

/* Read the last forecast from settings once, before an app can request another. */
void weather_start(void);
/* The screen task checks this before copying the shared forecast into home. */
bool weather_changed(void);

/* The app has ended, however it did. Each closes what the app left open. Called from the screen
 * task, also when the app has used nothing. */
void chat_end_app(void);
void files_end(void);
void tone_end(void);

/* The sound of a card that has ended, from the screen task. */
void tone_alert(void);
void tilt_end(void);

/* The card an app left with os_card, copied for the screen task. Texts are cut by bytes: the shell
 * cuts them again at a whole character. */
enum { CARD_TEXT = 64 };

typedef struct {
    char id[16]; /* Of the app. */
    bool gone;   /* The app took its card away. */
    char title[CARD_TEXT], line[CARD_TEXT], alert[CARD_TEXT];
    const uint16_t *picture; /* In the view of the package, or NULL. */
    uint16_t colour;
    int64_t start, end;
} card_post_t;

/* The card posted since the last call, if any. Called from the screen task. */
bool card_take(card_post_t *out);
