/* The service behind os_request for the official app Toolkit: Wi-Fi status,
 * channel measurements, DNS, one echo, one port, one magic packet.
 * README.md, "Toolkit", has the rules it keeps whatever the app asks. */
#pragma once
#include <stddef.h>
#include "jobs.h"

#define SVC_TOOLKIT "toolkit" /* The id. It opens nothing without the gate's verdict. */

/* For the scheduler's stack, with an action and a length that os_request
 * has checked. Starts the job, or an error of os_request. */
int svc_toolkit_start(const char *action, const char *input, size_t length, size_t limit);
/* The job, on its fiber. Also names it to svc_job_read. */
int svc_toolkit_run(job_t *job);
