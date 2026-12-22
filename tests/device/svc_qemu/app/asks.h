/* What the test app asks through os_http. probe.c makes the same requests
 * under the app's name with the hosts and the account of its package, and
 * run.py answers them. The names lead only to the runner. */
#pragma once
#include "sumios/http.h"

enum { ASK_ME, ASK_ADD, ASK_MOVE, ASK_MISSING, ASK_SLOW, ASK_OTHER, ASKS };

#define SERVER "https://app.example.test:8443"
static const os_http_t asks[ASKS] = {
    [ASK_ME] = {.method = "GET", .url = SERVER "/me", .headers = "Accept: application/json\r\n",
                .limit = 512, .flags = OS_HTTP_ACCOUNT},
    [ASK_ADD] = {.method = "PUT", .url = SERVER "/items/1", .headers = "Content-Type: text/plain\r\n",
                 .body = "two\nlines", .length = 9, .limit = 512, .flags = OS_HTTP_ACCOUNT},
    /* To the other declared host, which must not get the header. */
    [ASK_MOVE] = {.method = "GET", .url = SERVER "/move", .limit = 512, .flags = OS_HTTP_ACCOUNT},
    [ASK_MISSING] = {.method = "GET", .url = SERVER "/missing", .limit = 512},
    /* The answer stops half way, for os_cancel. */
    [ASK_SLOW] = {.method = "GET", .url = SERVER "/slow", .limit = 512, .flags = OS_HTTP_ACCOUNT},
    /* A real server of the runner, but not in app.json. */
    [ASK_OTHER] = {.method = "GET", .url = "https://news.example.test/rss", .limit = 512},
};
#undef SERVER
