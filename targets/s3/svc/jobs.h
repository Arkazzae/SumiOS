/* The open app's one job (jobs.c), for the calls that start one: the
 * direct services in jobs.c and os_http in app_http.c. A job is one lease
 * on the page the app lends, cleared when it goes back. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct job job_t;
/* On the worker's fiber: the bytes of the answer, or an error. Names the
 * kind of a job as well. */
typedef int job_run_t(job_t *);
struct job {
    job_run_t *run;
    uint32_t limit;     /* ms it may take */
    size_t size;        /* of the lease */
    int result;
    const char *answer; /* set by run or before it */
};

/* A job of size bytes, all zero but this head, that runs from the next
 * turn on. 0, OS_IN_USE, OS_TOO_LARGE without that much of the page, or
 * OS_FAILED_REQUEST without a task. */
int svc_job_start(job_run_t *run, size_t size, uint32_t limit, job_t **out);
/* The app reads: copies the answer of a finished job of this kind and
 * returns its size, an error, or OS_PENDING. Unless it is pending or of
 * another kind the caller then ends it with svc_job_finish. */
int svc_job_read(job_run_t *run, void *out, size_t capacity, job_t **job);
/* On the worker, lend one part of the answer until svc_job_read copies it.
 * The caller continues reading until a final zero or error. */
bool svc_job_part(job_t *job, int size);
/* Forget the job and end its worker now, which clears the lease. */
void svc_job_finish(void);
/* On the worker: when the job's time is over, on fiber time. */
uint32_t svc_job_deadline(void);
