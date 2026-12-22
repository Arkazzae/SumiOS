# Requests of the network apps

[`sumios/connect.h`](../../sdk/include/sumios/connect.h). One request at a time to a service whose address and password the user has set up. The system holds the connection and the password.

**Only for the official apps `docker`, `ftp`, `github`, `mail`, `nami`, `news` and `ssh`.** Any other app gets `OS_DENIED`, in the simulator too.

<!-- frame
typedef struct { int count; int status; char answer[4096]; } state_t;
-->

## os_request

```c
int os_request(const char *action, const void *input, size_t length, size_t limit);
```

Starts a request.

- `action`: 1 to 23 letters `a` to `z`. Each app has its own, in [`components/system/src/direct`](../../components/system/src/direct). `save`, `settings` and `play` are refused.
- `input`: text, copied. `length` is at most `OS_REQUEST_MAX` (9216), and there may be no zero byte in it. `NULL` when `length` is 0.
- `limit`: the longest answer you can take, 1 to `OS_RESPONSE_MAX` (20480).

**Returns** `OS_PENDING` when it has started, or an error from the table. It gives up after 60 s, for `ftp` after 300 s, and never tries again by itself.

| Value | Meaning |
| --- | --- |
| `OS_PENDING` (-1) | On its way |
| `OS_UNCONFIGURED` (-2) | The user has not set up the service. In the simulator, always |
| `OS_OFFLINE` (-3) | Wi-Fi is off or did not connect |
| `OS_DENIED` (-4) | This app or this action may not, or the service refused the password |
| `OS_FAILED_REQUEST` (-5) | Failed, or there is no request to read |
| `OS_TOO_LARGE` (-6) | An argument or the answer breaks a limit |
| `OS_IN_USE` (-7) | Another request is running, or its answer has not been read, also one of [`os_http`](http.md) |
| `OS_CHANGED` (-8) | What it asked about has changed meanwhile |

## os_response

```c
int os_response(void *out, size_t capacity);
```

Asks for the answer. Call it from `draw` until it is no longer `OS_PENDING`.

**Returns** the number of bytes copied, without a zero at the end, or an error. The answer can be read once. If it is longer than `capacity` the result is `OS_TOO_LARGE` and the answer is lost, so use the `limit` of the request.

```c
if (a->status == OS_PENDING) {
    a->status = os_response(a->answer, sizeof a->answer - 1);
    if (a->status == OS_PENDING)
        return now + 100000;
    a->answer[a->status > 0 ? a->status : 0] = 0;
}
```

## os_cancel

```c
void os_cancel(void);
```

Drops the request and its answer, also one of [`os_http`](http.md#os_http). This also happens when the app closes. What the service has already done is not undone.
