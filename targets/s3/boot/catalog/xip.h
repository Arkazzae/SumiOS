#pragma once

/* Maps the apps partition for reading and finds the apps in it and on the
 * shelf, after the store has started. Tells how many there are. */
void s3_library_start(void (*send)(const char *));

#if S3_VENDOR_BLE
/* Called before every sector of the partition that is erased, for a radio which
 * needs time between two (vendor/ble_radio.h). NULL for none. */
extern void (*s3_library_rest)(void);
#endif
