/* Host runner for the model files on a simulated card. */
#include "engine.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static _Alignas(16) uint8_t block[MT_BLOCK];
static int handles;
static bool removed, corrupt;
static os_file_t *fail_seek;
static bool indexed_vocab;

void *os_memory(size_t *size)
{
    if (size)
        *size = sizeof block;
    return block;
}

os_file_t *os_open(const char *path, os_mode_t mode)
{
    assert(mode == OS_READ && path[0] == '/' && handles < 4);
    FILE *f = removed ? NULL : fopen(path + 1, "rb");
    handles += f != NULL;
    return (os_file_t *)f;
}

bool os_close(os_file_t *file)
{
    assert(file && handles > 0);
    handles--;
    return fclose((FILE *)file) == 0;
}

bool os_seek(os_file_t *file, uint32_t pos)
{
    return file != fail_seek && !removed && fseek((FILE *)file, pos, SEEK_SET) == 0;
}

size_t os_read(os_file_t *file, void *data, size_t n)
{
    assert(n <= 12 * 1024);
    size_t read = removed ? 0 : fread(data, 1, n, (FILE *)file);
    if (corrupt && read == 512)
        ((uint8_t *)data)[0] ^= 1;
    if (read == 512 && !memcmp(data, "SPM", 3))
        indexed_vocab = ((uint8_t *)data)[3] == '2';
    return read;
}

static mt_status_t translate(const char *input, bool english, const char *expected)
{
    mt_job_t job = {0};
    mt_begin(&job, input, english);
    unsigned calls = 0;
    while (mt_running(&job)) {
        mt_step(&job);
        calls++;
        assert(calls < 40000);
    }
    assert(handles == 0);
    printf("%s -> %s (%u source, %u generated, %u bytes, status %d)\n", input, job.result,
           job.source, job.generated, job.bytes, job.status);
    if (expected)
        assert(job.status == MT_DONE && !strcmp(job.result, expected));
    return job.status;
}

int main(int argc, char **argv)
{
    if (argc > 1) {
        if (argc < 3 || (strcmp(argv[1], "pl-en") && strcmp(argv[1], "en-pl"))) {
            fprintf(stderr, "Usage: %s [pl-en|en-pl TEXT...]\n", argv[0]);
            return 2;
        }
        for (int i = 2; i < argc; i++)
            if (translate(argv[i], !strcmp(argv[1], "en-pl"), NULL) != MT_DONE)
                return 1;
        return 0;
    }
    translate("Czy mogę zapłacić kartą?", false, "Can I pay by card?");
    translate("Gdzie jest najbliższy dworzec?", false, "Where is the nearest station?");
    translate("How are you?", true, "Jak się masz?");
    translate("  I like   black coffee. ", true, "Lubię czarną kawę.");
    assert(translate("  ", false, NULL) == MT_IDLE);
    assert(translate("😀", true, NULL) == MT_UNKNOWN);
    assert(translate("a a a a a a a a a a a a a a a a a a a a", true, NULL) == MT_TOO_LONG);
    mt_job_t job = {0};
    char full[MT_INPUT + 2];
    memset(full, 'x', sizeof full);
    full[MT_INPUT + 1] = 0;
    mt_begin(&job, full, false);
    assert(job.status == MT_TOO_LONG && !handles);
    full[MT_INPUT] = 0;
    mt_begin(&job, full, false);
    assert(job.status == MT_SPLITTING);
    mt_cancel(&job);
    corrupt = true;
    mt_begin(&job, "Test", true);
    assert(job.status == MT_READ_ERROR && !handles);
    corrupt = false;
    mt_begin(&job, "a a a a a a a a a a a a a a a a a a a", true);
    /* With all context rows occupied, the second step can only cache in x. */
    while (mt_running(&job) && job.generated < 2)
        mt_step(&job);
    assert(job.status == MT_DECODING && job.source == 20 && job.generated == 2);
    mt_cancel(&job);
    assert(!handles && !job.result[0]);
    mt_begin(&job, "Test", true);
    assert(mt_running(&job));
    mt_step(&job);
    mt_cancel(&job);
    assert(!handles && job.status == MT_IDLE);
    mt_begin(&job, "How are you?", true);
    fail_seek = job.net;
    while (mt_running(&job))
        mt_step(&job);
    assert(job.status == MT_READ_ERROR && !handles);
    fail_seek = NULL;
    mt_begin(&job, "Test", true);
    removed = true;
    mt_step(&job);
    assert(job.status == MT_READ_ERROR && !handles);
    removed = false;
    mt_begin(&job, "Test", true);
    while (job.status == MT_SPLITTING)
        mt_step(&job);
    assert(job.status == MT_ENCODING);
    if (indexed_vocab)
        assert(job.bytes < 100 * 1024);
    removed = true;
    mt_step(&job);
    assert(job.status == MT_READ_ERROR && !handles);
    mt_begin(&job, "Test", true);
    assert(job.status == MT_NO_MODEL && !handles);
    return 0;
}
