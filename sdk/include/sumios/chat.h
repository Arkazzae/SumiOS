/* Only Chat can use the service. No network activity until an explicit send. */
#pragma once

#include <stdbool.h>

enum { OS_CHAT_REPLY = 2048, OS_CHAT_CONTEXT = 2048, OS_CHAT_MESSAGES = 11 };

enum { OS_CHAT_OLLAMA, OS_CHAT_GOOGLE, OS_CHAT_OPENAI, OS_CHAT_ANTHROPIC, OS_CHAT_CUSTOM,
       OS_CHAT_PROFILES };

/* Select for this opening of Chat. The initial selection is custom. Cancels any request. */
bool os_chat_select(unsigned profile);

typedef struct {
    bool assistant;
    const char *text;
} os_chat_message_t;

typedef struct {
    char url[256], model[96];
    bool key; /* Only whether a bearer key is set. */
} os_chat_settings_t;

typedef enum {
    OS_CHAT_IDLE, OS_CHAT_LOADING, OS_CHAT_DONE, OS_CHAT_CONFIG, OS_CHAT_OFFLINE,
    OS_CHAT_FAILED, OS_CHAT_BUSY, OS_CHAT_LIMIT, OS_CHAT_AUTH
} os_chat_state_t;

/* Reads /chat.txt on the card. False when missing or malformed. */
bool os_chat_settings(os_chat_settings_t *out);
/* Copies up to OS_CHAT_CONTEXT bytes of UTF-8 excluding terminators, oldest first.
 * OS_CHAT_LOADING means accepted. A cancelled connection may briefly return OS_CHAT_BUSY. */
os_chat_state_t os_chat_send(const os_chat_message_t *messages, unsigned count);
/* The whole answer so far. OS_CHAT_REPLY bytes fit it including the terminator. */
os_chat_state_t os_chat_read(char *out, unsigned capacity);
/* Discard even a partial reply. Also happens when the app ends. */
void os_chat_cancel(void);
