# Chat

[`sumios/chat.h`](../../sdk/include/sumios/chat.h).

**Only for the official app `chat`.** For any other app sending fails with `OS_CHAT_FAILED` and the rest does nothing. The simulator does the same, and never sends anything for `chat` either. How a user sets up a profile is in [Chat](../apps.md#chat).

<!-- frame
typedef struct { int count; char text[256], answer[OS_CHAT_REPLY]; } state_t;
-->

## os_chat_select

```c
bool os_chat_select(unsigned profile);
```

Chooses one of the `OS_CHAT_PROFILES` (5) profiles in the header until the app closes. It starts as `OS_CHAT_CUSTOM` (4). A running answer is dropped. `false` for a number that is not a profile.

## os_chat_settings_t

```c type
typedef struct {
    char url[256], model[96];
    bool key;
} os_chat_settings_t;
```

`key` says whether one is set. The app never sees the key.

## os_chat_settings

```c
bool os_chat_settings(os_chat_settings_t *out);
```

Reads the chosen profile from `/chat.txt` on the card. `false` when the file or the profile is missing or malformed.

## os_chat_message_t

```c type
typedef struct {
    bool assistant;
    const char *text;
} os_chat_message_t;
```

## os_chat_send

```c
os_chat_state_t os_chat_send(const os_chat_message_t *messages, unsigned count);
```

Sends a conversation, the oldest message first. The last one has to be the user's.

- `count`: 1 to `OS_CHAT_MESSAGES` (11).
- All texts together have at most `OS_CHAT_CONTEXT` (2048) bytes. They are copied.

**Returns** `OS_CHAT_LOADING` when it is on its way, or why not:

| State | Meaning |
| --- | --- |
| `OS_CHAT_IDLE` (0) | Nothing asked |
| `OS_CHAT_LOADING` (1) | The answer is arriving |
| `OS_CHAT_DONE` (2) | The answer is complete |
| `OS_CHAT_CONFIG` (3) | The profile is missing, or changed since `os_chat_settings` |
| `OS_CHAT_OFFLINE` (4) | Wi-Fi is off or did not connect |
| `OS_CHAT_FAILED` (5) | No answer within 90 s, or not one it understands |
| `OS_CHAT_BUSY` (6) | A cancelled request is still closing. Try again in a moment |
| `OS_CHAT_LIMIT` (7) | Too long, or the service says there were too many requests |
| `OS_CHAT_AUTH` (8) | The service refused the key |

## os_chat_read

```c
os_chat_state_t os_chat_read(char *out, unsigned capacity);
```

Copies the whole answer so far, with a zero at the end, and returns the state. An answer with its zero fits into `OS_CHAT_REPLY` (2048) bytes. A smaller buffer gets as many whole characters as fit.

```c
if (os_chat_read(a->answer, sizeof a->answer) == OS_CHAT_LOADING)
    return now + 200000;
```

## os_chat_cancel

```c
void os_chat_cancel(void);
```

Drops the answer. It also happens when the app closes. The service may still process what was sent.
