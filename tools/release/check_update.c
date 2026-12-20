/* Read-only check of the signed bytes with the same code as the S3 port. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "update/verify.h"

#ifdef SUMIOS_TEST_KEY
#error "The release checker only accepts the device's public release keys"
#endif

static size_t read_one(const char *path, uint8_t *bytes, size_t limit)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    size_t n = fread(bytes, 1, limit, f);
    int end = fgetc(f);
    bool ok = end == EOF && !ferror(f);
    return fclose(f) == 0 && ok ? n : 0;
}

static update_error_t manifest(s3_update_t *s, const char *path, const char *signature)
{
    uint8_t text[UPDATE_TEXT_MAX], sig[UPDATE_SIGNATURE];
    size_t n = read_one(path, text, sizeof text);
    if (!n || read_one(signature, sig, sizeof sig) != sizeof sig)
        return UPDATE_CUT;
    return update_trust(&s->io, S3_RELEASE_BOARD, text, n, sig, sizeof sig, &s->file.d);
}

static update_error_t file(s3_update_t *s, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return UPDATE_CUT;
    uint8_t block[4096];
    size_t n;
    update_error_t error = UPDATE_OK;
    while (!error && (n = fread(block, 1, sizeof block, f)))
        error = s3_update_feed(s, block, n);
    bool ok = !ferror(f);
    if (fclose(f) || !ok)
        return UPDATE_CUT;
    return error ? error : s3_update_end(s);
}

int main(int argc, char **argv)
{
    s3_update_t s;
    s3_update_begin(&s);
    update_error_t error;
    if (argc == 2)
        error = file(&s, argv[1]);
    else if (argc == 3)
        error = manifest(&s, argv[1], argv[2]);
    else {
        fprintf(stderr, "Usage: check_update FILE.update | LIST.json LIST.json.sig\n");
        return EXIT_FAILURE;
    }
    if (error) {
        fprintf(stderr, "%s rejected (update_error_t %d)\n", argv[1], error);
        return EXIT_FAILURE;
    }
    printf("Verified %s for %s %s\n", argv[1], s.file.d.board, s.file.d.version);
    return EXIT_SUCCESS;
}
