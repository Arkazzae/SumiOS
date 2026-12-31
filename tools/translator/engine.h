#pragma once

#include "sumios.h"

enum { MT_INPUT = 96, MT_OUTPUT = 768, MT_BLOCK = 186 * 1024 };

typedef enum {
    MT_IDLE,
    MT_SPLITTING,
    MT_ENCODING,
    MT_DECODING,
    MT_DONE,
    MT_NO_MODEL,
    MT_READ_ERROR,
    MT_TOO_LONG,
    MT_UNKNOWN,
    MT_LIMIT,
    MT_NO_RESULT
} mt_status_t;

typedef struct {
    mt_status_t status;
    unsigned generated, source;
    uint32_t bytes;
    char result[MT_OUTPUT];
    os_file_t *net, *lex, *vocab;
} mt_job_t;

/* One job owns the large block. Zero-initialize before the first call. */
void mt_begin(mt_job_t *job, const char *input, bool from_english);
void mt_step(mt_job_t *job);
void mt_cancel(mt_job_t *job);

static inline bool mt_running(const mt_job_t *job)
{
    return job->status >= MT_SPLITTING && job->status <= MT_DECODING;
}
