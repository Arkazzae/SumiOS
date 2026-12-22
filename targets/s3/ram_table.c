/* The buffers that tools/ram/plan.py placed, to clear at the start. Not
 * const: constants of a mapped image lie in flash, and this is read while the
 * caches have just been off. */
#include "ram_plan.h"
#include "ram_start.h"

#define ROW(at, bytes) {at, bytes},
s3_ram_buffer_t s3_ram_buffers[] = {RAM_PLAN_BUFFERS(ROW){0, 0}};
