#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "../../../components/board/src/bmi270.h"

/* The close handshake can outlive the package. Wait for the serial
 * controller to own the pins again before attempting USB file I/O. */
bool s3_hid_pending(void);
bool s3_hid_draining(void);
void s3_hid_step(uint32_t now);
/* All keys go up and what waits is dropped. The app sees `failed` and has to ask
 * again. Nothing happens to a port that is somebody else's, also on every turn. */
void s3_hid_close(void);
void s3_hid_motion(uint32_t now, const bmi270_bus_t *bus);
bool s3_turn_fast(void);
void s3_turn_reset(void);
