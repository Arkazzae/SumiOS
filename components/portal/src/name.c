/* Names of sessions from the User-Agent. The header is written by whoever sends the request, so it
 * only chooses among fixed words and none of its own bytes reach the name. */
#include <string.h>

#include "portal/auth.h"

typedef struct {
    const char *mark, *name;
} word_t;

/* The first that matches wins. Edge, Opera and Samsung's browser also say Chrome and Safari, and
 * Chrome says Safari, so they come before. */
static const word_t browsers[] = {
    {"Edg/", "Edge"},
    {"EdgA/", "Edge"},
    {"EdgiOS/", "Edge"},
    {"OPR/", "Opera"},
    {"SamsungBrowser/", "Samsung Internet"},
    {"Firefox/", "Firefox"},
    {"FxiOS/", "Firefox"},
    {"CriOS/", "Chrome"},
    {"Chrome/", "Chrome"},
    {"Safari/", "Safari"},
};

/* iPads and Android also say Mac or Linux, so they come before. */
static const word_t systems[] = {
    {"iPhone", "iPhone"}, {"iPad", "iPad"},       {"Android", "Android"},
    {"CrOS", "ChromeOS"}, {"Windows", "Windows"}, {"Macintosh", "Mac"},
    {"Mac OS X", "Mac"},  {"Linux", "Linux"},
};

static bool contains(const char *text, size_t size, const char *word)
{
    size_t n = strlen(word);
    for (size_t i = 0; i + n <= size; i++)
        if (!memcmp(text + i, word, n))
            return true;
    return false;
}

static const char *first(const word_t *words, size_t count, const char *text, size_t size)
{
    for (size_t i = 0; i < count; i++)
        if (contains(text, size, words[i].mark))
            return words[i].name;
    return NULL;
}

void portal_device_name(const char *agent, size_t size, char out[PORTAL_NAME_MAX + 1])
{
    if (!agent)
        size = 0;
    /* The command line says sumi/<version>. */
    if (size >= 4 && !memcmp(agent, "sumi", 4) &&
        (size == 4 || agent[4] == '/' || agent[4] == ' ')) {
        strcpy(out, "sumi");
        return;
    }
    const char *browser = first(browsers, sizeof browsers / sizeof *browsers, agent, size);
    const char *system = first(systems, sizeof systems / sizeof *systems, agent, size);
    if (!browser)
        browser = "Browser";
    /* The longest is "Samsung Internet on ChromeOS", 28 bytes. */
    strcpy(out, browser);
    if (system) {
        strcat(out, " on ");
        strcat(out, system);
    }
}
