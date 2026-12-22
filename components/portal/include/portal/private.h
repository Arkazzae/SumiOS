#pragma once

#include <stdbool.h>
#include <string.h>
#include <strings.h>

/* The profile is a root 8.3 file, so its normal short name is the same. Also keep
 * alternate spellings with a generated short name out of the public file calls. */
static inline bool chat_filename(const char *name)
{
    size_t n = strcspn(name, "/");
    while (n && (name[n - 1] == '.' || name[n - 1] == ' '))
        n--;
    if ((n == 8 && !strncasecmp(name, "accounts", n)) ||
        (n == 8 && !strncasecmp(name, "accoun~", 7) && name[7] >= '0' && name[7] <= '9'))
        return true;
    if (name[strcspn(name, "/")] == '/')
        return false;
    if (n == 8 && (!strncasecmp(name, "chat.txt", n) || !strncasecmp(name, "link.txt", n)))
        return true;
    if (n < 10 || n > 12 || (strncasecmp(name, "chat~", 5) && strncasecmp(name, "link~", 5)) ||
        strncasecmp(name + n - 4, ".txt", 4))
        return false;
    return strspn(name + 5, "0123456789") == n - 9;
}

static inline bool chat_path(const char *path)
{
    return path[0] == '/' && chat_filename(path + 1);
}

/* The folder of the password vault, by its long name. The app writes it with
 * the public calls, so a Portal that must not change it has to look itself. */
static inline bool vault_folder(const char *name)
{
    return !strcasecmp(name, "passwords");
}
