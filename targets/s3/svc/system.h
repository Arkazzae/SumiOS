/* What the native runtime and its tests read back from svc/system.c. */
#pragma once
#include <stdbool.h>
#include <stddef.h>

enum { SVC_HEAP_BLOCKS = 2 };

/* Blocks in use, and malloc calls that found no block. */
unsigned svc_heap_used(void);
unsigned svc_heap_failures(void);
/* True once after keyboard_wake: a service has news for the screen. */
bool svc_woken(void);
/* wifi_hold calls not yet released. */
unsigned svc_wifi_holds(void);
