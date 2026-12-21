#include "played.h"
#include "store.h"
#include <string.h>

uint32_t s3_played_seconds(const char *game)
{
    uint32_t seconds;
    return s3_app_load(S3_PLAYED_ID, game, &seconds, sizeof seconds) == sizeof seconds ? seconds : 0;
}

void s3_played_step(s3_played_t *p, const char *game, int64_t now, int64_t dark)
{
    if (!strncmp(game, p->game, sizeof p->game))
        return;
    int64_t us = now - p->opened - (dark - p->dark);
    uint32_t seconds = us > 0 ? (uint32_t)((us + 500000) / 1000000) : 0;
    if (p->game[0] && seconds) {
        uint32_t total = s3_played_seconds(p->game) + seconds;
        if (total < seconds)
            total = UINT32_MAX;
        s3_app_save(S3_PLAYED_ID, p->game, &total, sizeof total);
    }
    memset(p->game, 0, sizeof p->game);
    memcpy(p->game, game, strnlen(game, sizeof p->game - 1));
    p->opened = now;
    p->dark = dark;
}
