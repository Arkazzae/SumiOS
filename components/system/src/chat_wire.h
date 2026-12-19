#pragma once

#include "sumios/chat.h"
#include "update/json.h"

enum { CHAT_CONFIG = 4097, CHAT_BODY = 2 * OS_CHAT_CONTEXT + 768, CHAT_WIRE = 256 * 1024 };

typedef struct {
    os_chat_settings_t settings;
    char authorization[7 + 384];
} chat_profile_t;

/* Config is writable, NUL-terminated and contains no embedded zero. */
bool chat_profile(chat_profile_t *profile, unsigned selected, char *config);
bool chat_body(char out[CHAT_BODY], const char *model, const os_chat_message_t *messages,
               unsigned count);

typedef struct {
    json_t json;
    char value[OS_CHAT_REPLY];
    char prefix[7];
    unsigned at, total, used;
    bool started, plain, data, object, done, finished, limit;
    char reply[OS_CHAT_REPLY];
} chat_reader_t;

/* Begin with zeroed storage. Feed may return a terminal result before EOF. */
os_chat_state_t chat_feed(chat_reader_t *r, const char *bytes, size_t n);
os_chat_state_t chat_end(chat_reader_t *r);
