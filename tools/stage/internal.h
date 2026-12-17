#pragma once

#include <stdbool.h>

/* Ends the test with a message when an app breaks a rule of cardos.h. */
void stage_require(bool ok, const char *why);
