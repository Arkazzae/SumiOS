/* Included after the generated tables in app_bind.h. Every offer names a
 * package this firmware already recognizes, even on a freshly erased device. */
#pragma once

static bool dev_offers(void (*entry)(void *, const official_entry_t *), void *context)
{
    for (unsigned i = 0; i < sizeof dev_versions / sizeof *dev_versions; ++i) {
        const s3_known_t *row = &known_apps[dev_versions[i].at];
        official_entry_t e = {.kind = OFFICIAL_APP, .size = row->pin.size};
        memcpy(e.id, row->id, sizeof e.id);
        memcpy(e.version, dev_versions[i].version, sizeof e.version);
        for (unsigned j = 0; j < sizeof e.sha256; ++j)
            e.sha256[j] = row->pin.digest[j / 4] >> (24 - 8 * (j % 4));
        entry(context, &e);
    }
    return true;
}
