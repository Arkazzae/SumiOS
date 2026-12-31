#pragma once

#include <stdint.h>

/* A single use hint, checked against the panel before skipping its reset.
 * The old loader leaves this word alone. */
#ifdef __XTENSA__
#define S3_PANEL_HANDOFF (*(volatile uint32_t *)0x5000002c)
#else
extern volatile uint32_t s3_panel_handoff;
#define S3_PANEL_HANDOFF s3_panel_handoff
#endif
enum { S3_PANEL_LIT = 0x53334c54 };

/* The system continues the same bar while it offers the boot menu. */
enum { S3_BOOT_HEADERS = 4, S3_BOOT_FILE = 42, S3_BOOT_MAPPED = 82, S3_BOOT_READY = 84 };

#ifdef S3_BOOT_SCREEN
/* Only the packaged board loader. Scratch is the unused image staging area. */
void loader_screen_begin(void *scratch);
void loader_screen_set(unsigned percent);
unsigned loader_screen_percent(void);
void loader_screen_finish(void);
#endif
