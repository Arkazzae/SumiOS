#pragma once

/* Read-only inventory of the simulated apps partition. Borrow the first
 * 4096 bytes of an aligned framebuffer before drawing the first frame. */
void s3_scan(void *scratch, void (*send)(const char *));
