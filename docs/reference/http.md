# HTTPS requests

[`sumios/http.h`](../../sdk/include/sumios/http.h). One request at a time under the permission declared in [`app.json`](app-json.md#network). The system makes the request and adds the password or token. The app never sees it. The [guide](../guides/internet.md) has a whole app.

**Where it works.** The device makes these requests over [Wi-Fi](../owner/wifi.md), which it turns on for them. The simulator checks a request as the device does and then gives `OS_OFFLINE`, because it sends nothing. A [test](../guides/internet.md#test-it) can queue answers.

**The owner's consent.** An official app whose `network` has only fixed hosts, so no `{field}`, `account` or `auth`, may connect without a question. For every other app the owner has to agree to the declared hosts first. Until then every request gives `OS_DENIED`, and also after an update that changes anything under `network`. The device asks when the owner opens the app: Enter allows the hosts, Esc opens the app without them, and it asks again at the next open. The owner can take the permission back from any app, under **Internet access** in Settings or under **App accounts** in the [USB Portal](../../targets/s3/net/README.md), and give it again there.

**Web access.** With `"network": {"web": true}` even an official app needs consent. It may read any HTTPS domain with a dotted DNS name. IP literals and credentials in the URL are invalid. Use GET or HEAD, with no body, no application headers and no flag but `OS_HTTP_GZIP`. The system signs these requests `Mozilla/5.0 (compatible; SumiBrowser; SumiOS)`, other ones `SumiOS`. The URL can include a query, so grant this access only to apps you trust. An app that should also send forms and cookies needs [one word more](#sending).

An app stays within its declared permission as long as it uses these calls. The memory of apps is not isolated from the system, so this does not hold back a hostile app.

<!-- frame
typedef struct { int status; char answer[2048]; os_http_meta_t meta; char server[64], form[256]; } state_t;
-->

## os_http

```c
int os_http(const os_http_t *request);
```

Starts a request. Everything is copied, so the texts may change right after the call.

**Returns** `OS_PENDING`, or an error from the [table](#errors), and then nothing was sent. The app has one request at a time, which it shares with [`os_request`](connect.md#os_request). `os_cancel` drops it, and so does the end of the app. It gives up after 60 s in all and never tries again by itself.

```c
if (key->kind == OS_PRESS && key->code == OS_KEY_ENTER) {
    static const char body[] = "{\"on\":true}";
    a->status = os_http(&(os_http_t){
        .method = "POST",
        .url = "https://api.example.com/lamp",
        .headers = "Content-Type: application/json\r\n",
        .body = body,
        .length = sizeof body - 1,
        .limit = sizeof a->answer - 1,
        .flags = OS_HTTP_ACCOUNT,
    });
}
```

## os_http_stream

```c
int os_http_stream(const os_http_t *request, size_t max_bytes);
```

Starts one request with the same checks, consent, deadline and cancellation as `os_http`. Set `limit` to the size of one piece, at most 20480 bytes, and `max_bytes` to the total allowed response size (1 to 2147483647). Read repeatedly with `os_http_read` and a buffer at least `limit` bytes long. Each positive result is another piece. Check the HTTP status before using the data. A pending result means to try again later. Zero completes the stream. An error can follow successful pieces, so keep downloads in a temporary file until completion.

## os_http_t

```c type
typedef struct {
    const char *method;
    const char *url;
    const char *headers;
    const void *body;
    size_t length;
    size_t limit;
    uint32_t flags;
} os_http_t;
```

- `method`: `GET`, `HEAD`, `POST`, `PUT`, `PATCH` or `DELETE`.
- `url`: `https://host[:port]/path?query`, at most 512 bytes, with no spaces or letters beyond ASCII. Write those as `%20` and so on. For a host list, the host and port have to be declared. Host names are case insensitive.
- `headers`: more lines, each `Name: value\r\n`, or `NULL`. Not `Host`, `Authorization`, `Cookie`, `Connection`, `Keep-Alive`, `Content-Length`, `Transfer-Encoding`, `Accept-Encoding`, `TE`, `Trailer`, `Upgrade`, `Expect` or a name that starts with `Proxy-`: the system sets these or leaves them out. Web access has [lines of its own](#sending). Without a `User-Agent` it sends `SumiOS`.
- `body`, `length`: any bytes. `GET` and `HEAD` have none. The URL, the headers and the body together have at most `OS_REQUEST_MAX` (9216) bytes.
- `limit`: the longest body you can take, 1 to `OS_RESPONSE_MAX` (20480). A longer one gives `OS_TOO_LARGE` and none of it. With `os_http_stream`, this field limits the size of one piece.
- `flags`: `OS_HTTP_ACCOUNT` (1) adds the header of `auth` in `app.json`, with what the owner typed. The host has to be one that `auth` names. If all fields in the header are optional and empty, it is left out. `OS_HTTP_COOKIES` (2) gives the cookies of the answer, only with [`send`](#sending). `OS_HTTP_GZIP` (4) lets the server compress the body, which makes a web page about five times smaller. You get the body as the server sent it, and one that is compressed starts with the bytes `1f 8b`. `limit` counts the bytes that arrive.

The answer needs memory that your app does not use. See [Memory](#memory).

## os_http_read

```c
int os_http_read(void *out, size_t capacity, os_http_meta_t *meta);
```

Asks for the answer. Call it from `draw` until it is no longer `OS_PENDING`.

**Returns** the number of bytes copied, without a zero at the end, or an error. For `os_http` you read one answer. For `os_http_stream` keep reading until zero or an error. If it is longer than `capacity` the result is `OS_TOO_LARGE` and the answer is lost, so use the `limit` of the request.

An answer such as 404 or 500 is a result too: look at `meta->status`. `meta` is filled only when the result is 0 or more, and it may be `NULL`.

```c
if (a->status == OS_PENDING) {
    a->status = os_http_read(a->answer, sizeof a->answer - 1, &a->meta);
    if (a->status == OS_PENDING)
        return now + 100000;
    a->answer[a->status > 0 ? a->status : 0] = 0;
}
```

## os_http_meta_t

```c type
typedef struct {
    uint16_t status;
    char type[64];
} os_http_meta_t;
```

- `status`: the HTTP status, such as 200.
- `type`: the type of the content in lower case and without parameters, such as `application/json`. Empty when the server gives none or one of more than 63 bytes.

## os_account

```c
bool os_account(const char *field, char *out, size_t capacity);
```

Copies a field of the app's account, for example the server the owner typed. A yes or no field is `1` when it is on.

**Returns** `false`, with `""` in `out`, when the field is empty, not declared or a secret, when it does not fit with its zero, and before the owner has agreed. A field marked `*`, and any called `password` or `token`, is a secret.

It reads the card, so call it in `open` or `key` and keep the value.

```c
if (!os_account("server", a->server, sizeof a->server))
    a->server[0] = 0;
```

The owner types the account in a form of the system. The system offers it after `OS_UNCONFIGURED` and after a 401 to a request with the account, and your app can [ask for it](connect.md#the-account).

## Errors

| Value | From `os_http` | From `os_http_read` |
| --- | --- | --- |
| `OS_PENDING` (-1) | It has started | On its way |
| `OS_UNCONFIGURED` (-2) | `OS_HTTP_ACCOUNT` without `auth` in `app.json`, with a required field empty, or with a value that cannot be in a header. The system [offers the form](connect.md#the-account) | |
| `OS_OFFLINE` (-3) | | Wi-Fi is off or did not connect |
| `OS_DENIED` (-4) | The host is not declared, the owner has not agreed, or the URL, the method or a header breaks a rule above | A redirect led where the app may not go |
| `OS_FAILED_REQUEST` (-5) | The system has no room to start it, or cannot read the account | No connection, a certificate that is not valid, 60 s are over, or there is no request to read |
| `OS_TOO_LARGE` (-6) | A size breaks a limit, or it does not fit into the [memory](#memory) that is left | The body is longer than `limit` or `capacity` |
| `OS_IN_USE` (-7) | Another request is running, or its answer has not been read | |

## Redirects

For web access, the system returns status 301, 302, 303, 307 or 308 and the checked absolute HTTPS destination as the entire response body, without a terminator. A missing or forbidden destination gives `OS_DENIED`. Allow at least 512 bytes per piece. Finish or cancel the stream before requesting the destination. Limit the number of hops and resolve links against the final URL.

For a host list, the system follows up to three, only to `https` and to declared hosts. The header of `auth` goes along only while the host and the port stay the same. Once dropped it does not come back, even if a later redirect returns to the first host. After a 303, and after a 301 or 302 to a `POST`, the next request is a `GET` without the body.

## Memory

A request and its answer lie in the 64 KB page of the app, above the memory that the app asks for in `os_app_t`. A request always fits, also while the system uses the network itself, when

```text
memory + URL + headers + body + the larger of limit and 3,200  <=  55,000
```

With 500 bytes of URL, headers and body, the largest `limit` is:

| Memory of the app | Largest `limit` |
| --- | --- |
| up to 34,000 bytes | 20,480 |
| 40,960 bytes | 13,500 |
| 49,152 bytes, the most | 5,300 |

The buffer you read the answer into is part of the app's memory. Music that plays in the same app takes its own part of the page.

## What there is not

No sockets, no server, no UDP, no request in the background after the app has closed, and no second request next to the first. Cookies are not kept. Compressed answers are asked for only with `OS_HTTP_GZIP`. An answer with more than 32,768 bytes of headers gives `OS_FAILED_REQUEST`.

## Sending

`"network": {"web": true, "send": true}` in [`app.json`](app-json.md#network) is web access that may also send what the owner types. It is a permission of its own, with its own line in the question. An app with `web` alone keeps the limits above exactly. With `send` the system also allows:

- `POST`, with the header line `Content-Type: application/x-www-form-urlencoded` and a body of that type. `PUT`, `PATCH`, `DELETE` and other types stay refused.
- The line `Cookie`, with any of these requests.
- The line `Origin` with a `POST`: the scheme and host of the page that has the form. Many servers take no form without it.

Each line can be there once, and no other line can. A value with a control character is refused, so nothing that a page or the owner writes can add a line. The system adds no cookies and remembers none. It hands them over and sends what the app says, so the rules of [RFC 6265](https://www.rfc-editor.org/rfc/rfc6265) are the app's work. [`cookie.h`](../../apps/browser/cookie.h) of Sumi Browser has them.

**Cookies of an answer.** With the flag `OS_HTTP_COOKIES`, `os_http_stream` gives one more piece before the others. It holds the value of every `Set-Cookie` line, each ended by `\n`, and then an empty line. So it is never empty, and an answer without cookies gives just `\n`. Redirects have it too. A value that does not fit whole is left out, never cut: a line of more than 2,048 bytes, or one for which `limit` has no room left. `os_http` refuses the flag. It goes together with `OS_HTTP_GZIP`, which compresses only the body: the piece with the cookies is always plain text.

```c
a->status = os_http_stream(&(os_http_t){
    .method = "POST",
    .url = "https://example.com/login",
    .headers = "Cookie: id=7f3a\r\n"
               "Content-Type: application/x-www-form-urlencoded\r\n"
               "Origin: https://example.com\r\n",
    .body = a->form,
    .length = strlen(a->form),
    .limit = sizeof a->answer,
    .flags = OS_HTTP_COOKIES,
}, 1 << 20);
```

The system follows no redirect of web access, so it never sends a form again by itself. After 301, 302 and 303 go on with `GET`. Ask the owner before you repeat a body after 307 or 308. Wipe a password from your memory as soon as the call returns. The system wipes its copy before it gives you the answer.
