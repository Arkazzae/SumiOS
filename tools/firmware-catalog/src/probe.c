/* Pass a file to SumiOS's real reader and installer. Only the test array in
 * guest_model.h is writable. No guest code runs, even on a successful probe. */
#include "tests/guest_model.h"
#include <stdio.h>

static int simulate(guest_file_t *f)
{
    guest_install_t in;
    guest_record_t r;
    sumios();
    if (!guest_install_begin(&in, f, &io, "candidate.bin"))
        return 0;
    for (unsigned at = 0; at < size; at += 4096) {
        unsigned n = size - at < 4096 ? size - at : 4096;
        if (!guest_install_feed(&in, file + at, n))
            return 0;
    }
    int more;
    do {
        more = guest_install_erase(&in);
    } while (more > 0);
    if (more || !guest_install_end(&in) || !guest_tidy(&io) || guest_look(&io, &r) != GUEST_HERE)
        return 0;
    CHECK_EQ(r.at, GUEST_AT);
    CHECK_EQ(r.end, guest_end(f));
    CHECK_EQ(r.size, f->image.size);
    CHECK(!memcmp(flash + GUEST_AT, file + f->app, f->image.size));
    for (unsigned i = 0; i < f->parts; i++) {
        const guest_part_t *p = &f->part[i];
        CHECK(!memcmp(flash + p->to, file + p->at, p->held));
    }
    untouched();
    if (!guest_remove(&io) || !guest_tidy(&io) || guest_look(&io, &r) != GUEST_NONE)
        return 0;
    untouched();
    CHECK(!memcmp(flash + GUEST_TABLE, first + GUEST_TABLE, GUEST_TABLE_BYTES));
    return test_failures == 0;
}

int main(void)
{
    /* stdin is the exact byte string whose SHA-256 the caller checked. */
    size = (uint32_t)fread(file, 1, sizeof file, stdin);
    if (ferror(stdin) || fgetc(stdin) != EOF)
        return 2;
    guest_file_t f;
    guest_file_begin(&f, size);
    for (unsigned at = 0; at < size; at += 4096) {
        unsigned n = size - at < 4096 ? size - at : 4096;
        if (!guest_file_feed(&f, file + at, n))
            break;
    }
    guest_error_t e = guest_file_end(&f);
    if (!e) {
        uint32_t end = guest_most(&f);
        e = guest_place(&f, end < GUEST_END ? end : GUEST_END);
    }
    if (e) {
        printf("{\"error\":%d}\n", e);
        return 0;
    }
    if (!simulate(&f)) {
        fprintf(stderr, "Test flash failed.\n");
        return 3;
    }
    const guest_record_t r = {.end = guest_end(&f)};
    printf("{\"error\":0,\"flash_bytes\":%u,\"app_pages\":%u,\"image_offset\":%u,"
           "\"image_bytes\":%u,\"virtual_install_remove\":true}\n",
           r.end - GUEST_AT, guest_pages(&r), f.app, f.image.size);
    return 0;
}
