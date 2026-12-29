#pragma once
#include "transfer_vectors.h"

static unsigned preview_position;
static unsigned preview_receive(uint8_t *bytes, unsigned room)
{
    unsigned n = sizeof sample - preview_position;
    if (n > room)
        n = room;
    memcpy(bytes, sample + preview_position, n);
    preview_position += n;
    return n;
}

static bool transfer_preview(desktop_t *d, const char *path)
{
    const s3_transfer_link_t link = {.receive = preview_receive};
    if (!dispatch(d, 'U') || s3_transfer()->state != LINK_LISTEN)
        return false;
    uint32_t now = d->now / 1000;
    for (unsigned i = 0; i < 2; ++i)
        s3_transfer_step(now, &link);
    if (s3_transfer()->state != LINK_CONFIRM || dispatch(d, S3_KEY_ENTER) ||
        !dispatch(d, S3_KEY_RIGHT) || !d->row || !dispatch(d, S3_KEY_LEFT) || d->row)
        return false;
    render(d, 0);
    return preview(path, d, NULL) && dispatch(d, S3_KEY_ESC) &&
           s3_transfer()->state == LINK_ERROR && dispatch(d, S3_KEY_ESC) &&
           s3_transfer()->state == LINK_CLOSED;
}
