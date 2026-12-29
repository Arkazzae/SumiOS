#pragma once
/* The guest as the running system sees it. install.h writes it and move.h
 * makes room for it, both through these functions of flash.c. */
#include "install.h"

/* The flash for install.h. Writes only while the system runs from A and is
 * confirmed there. */
extern const ota_io_t s3_guest_io;

/* Before the library starts: ends what a power cut left, and keeps the
 * library off the guest's pages. Again after an install or a removal: the
 * list of apps is made anew (s3_apps_generation). */
void s3_guest_start(void);

/* A guest is in flash, whole or on its way out: no system updates. flash.c
 * has it, since its resident part asks. */
extern bool s3_guest_there;
static inline bool s3_guest_here(void)
{
    return s3_guest_there;
}

/* The place for a lock of the device: while it holds, the choice of system
 * does not open and no guest is copied, removed or started. */
#ifdef __XTENSA__
static inline bool s3_guest_locked(void)
{
    return false;
}
#else
bool s3_guest_locked(void); /* A test's own. */
#endif

/* Restarts into the guest. False when there is none, when the device is
 * locked, or when the system does not run from A or is on trial. Nothing may be open: files, the settings
 * that wait for their write (s3_store_flush), sound. */
bool s3_guest_open(void);
