# Get something from the internet

An app can ask a web service over HTTPS. You write down which hosts it asks, the owner may refuse them, and the system makes the request.

> The device turns [Wi-Fi](../owner/wifi.md) on for a request, and off about half a minute after the last one, so the first request takes a few seconds longer. Without a network it ends as offline. An official app that names only fixed hosts connects without a question. Any other app, such as one with an `account`, waits for the owner's consent: the device asks when it is opened for the first time, and again after an update that changes `network`. The owner can take the permission back from every app, and then a device answers every request with `OS_DENIED`. [HTTPS requests](../reference/http.md) has the details.

<!-- frame
typedef struct { int status; char answer[2048]; os_http_meta_t meta; char server[64]; } state_t;
-->

## Say where the app goes

Add `network` to `app.json`. This app shows how many złoty a euro costs, from a public service that needs no account:

```json app.json
{
  "id": "euro",
  "name": "Euro",
  "version": "1.0.0",
  "network": {"hosts": ["api.frankfurter.dev"]}
}
```

Write each host in full. There is no `*`, and an address like `192.168.1.5` is refused.

## Ask and wait

`os_http` starts a request and returns at once. `draw` then asks for the answer with `os_http_read` until it is there. Never wait in a loop: nothing else runs while `draw` does, and a request can take 60 s.

```c
#include <stdio.h>
#include <string.h>

#include "sumios.h"

typedef struct {
    int status; /* OS_PENDING, an error or the length of the answer. */
    os_http_meta_t meta;
    char answer[513];
} euro_t;

static void ask(euro_t *e)
{
    e->status = os_http(&(os_http_t){
        .method = "GET",
        .url = "https://api.frankfurter.dev/v1/latest?base=EUR&symbols=PLN",
        .limit = sizeof e->answer - 1,
    });
}

static void open(void *app, int64_t now)
{
    (void)now;
    ask(app);
}

static void close(void *app)
{
    (void)app;
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    euro_t *e = app;
    (void)now;
    if (key->code != OS_KEY_ENTER)
        return false;
    if (key->kind == OS_PRESS && e->status != OS_PENDING)
        ask(e);
    return true;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    euro_t *e = app;
    if (e->status == OS_PENDING) {
        e->status = os_http_read(e->answer, sizeof e->answer - 1, &e->meta);
        if (e->status >= 0)
            e->answer[e->status] = 0;
    }

    char text[32] = "No answer";
    const char *rate = e->status > 0 ? strstr(e->answer, "\"PLN\":") : NULL;
    if (e->status == OS_PENDING)
        strcpy(text, "Asking");
    else if (e->status == OS_OFFLINE)
        strcpy(text, "No Wi-Fi");
    else if (e->status == OS_DENIED)
        strcpy(text, "Not allowed");
    else if (e->status >= 0 && e->meta.status != 200)
        snprintf(text, sizeof text, "Error %d", e->meta.status);
    else if (rate)
        snprintf(text, sizeof text, "%.*s PLN", (int)strspn(rate + 6, "0123456789."), rate + 6);

    gfx_clear(s, gfx_rgb(10, 40, 90));
    gfx_style_t style = {os_font(OS_FONT_19_BOLD), GFX_CENTER, 0, {0xFFFF, 255}};
    gfx_text(s, 120, 74, text, strlen(text), &style);
    return e->status == OS_PENDING ? now + 100000 : OS_NEVER;
}

const os_app_t app_euro = {SUMIOS_API, sizeof(euro_t), open, close, key, draw};
```

An answer such as 404 is not an error of `os_http_read`, so the app looks at `meta.status`. The other errors have [one table](../reference/http.md#errors).

Ask only for what you show. `limit` is the longest answer you take, at most 20,480 bytes, and an app that uses much memory itself [has less](../reference/http.md#memory). Many services can send fewer fields or fewer rows when the URL says so.

## Use an account

Say what the owner has to type, and where it goes:

```json
{
  "network": {
    "hosts": ["{server}"],
    "account": "server token*",
    "auth": {"header": "Authorization", "value": "Bearer {token}"}
  }
}
```

`{server}` is a host the owner chooses, `token*` a secret. [`network`](../reference/app-json.md#network) describes the rest. The app gets the server's name, but never the token:

```c
char url[128];
if (!os_account("server", a->server, sizeof a->server)) {
    a->status = OS_UNCONFIGURED;
} else {
    snprintf(url, sizeof url, "https://%s/api/items", a->server);
    a->status = os_http(&(os_http_t){
        .method = "GET",
        .url = url,
        .limit = sizeof a->answer - 1,
        .flags = OS_HTTP_ACCOUNT,
    });
}
```

`OS_HTTP_ACCOUNT` adds the header. Ask for it only where the service needs it.

The owner opens your app once, so that it is in flash. The device asks about the hosts, and then for the account. Later the owner changes it under **App accounts** in Settings, with `Fn` + `A` in your app, or in the [USB Portal](../../targets/s3/net/README.md). Each form shows a field for each word of `account`. The words `server`, `host`, `user`, `password`, `token`, `key`, `url` and `port` get a name in the owner's language. Any other field shows as you wrote it.

Your app needs no screen for this. When a request ends as `OS_UNCONFIGURED`, or the server answers 401 to one with the account, the system says so over your app and offers the form.

## Try it in the simulator

`node tools/sim/sim.mjs ../euro` checks each request as a device does: an undeclared host or a wrong header gives the same error. It sends nothing, so a request that passes ends as `OS_OFFLINE`. The owner has always agreed there.

For an account, write the values into `build/sim/<id>/account`, a line each such as `token=secret`, and open the app again. Do not put a real password there: the file is plain text.

## Test it

A [test](test-an-app.md#write-a-test) queues an answer before the app asks. The stage needs to know what `app.json` declares:

```sh
python3 tools/apps/network.py apps/euro > apps/euro/network.h
```

```text
#include "network.h"

stage_declares(app_network, sizeof app_network);
stage_http_text(200, "application/json", "{\"rates\":{\"PLN\":4.2512}}");
stage_open(&app_euro);
stage_wait(200);
CHECK(stage_picture("rate"));
```

| To play | Call |
| --- | --- |
| No connection | `stage_http(0, NULL, NULL, OS_FAILED_REQUEST)` |
| A slow answer | `stage_services(true)`, and `stage_http_text` later |
| The account | `stage_account("server=nas.example.org\ntoken=secret\n")` |
| An owner who does not agree | `stage_agrees(false)` |

`stage_http_sent(&auth)` gives back the last request, and in `auth` the header the system added.
