/* Everything an app may use. An app includes this header and the C library, nothing else.
 *
 * Until SumiOS 1.0 any of it can still change. docs/first-app.md puts an app together step by step,
 * and docs/reference has an entry for every function. */
#pragma once

#include "gfx/color.h"
#include "gfx/number.h"
#include "gfx/path.h"
#include "gfx/shape.h"
#include "gfx/text.h"

#include "sumios/app.h"
#include "sumios/chat.h"
#include "sumios/connect.h"
#include "sumios/devices.h"
#include "sumios/files.h"
#include "sumios/flash.h"
#include "sumios/http.h"
#include "sumios/play.h"
#include "sumios/system.h"
#include "sumios/vault.h"
#include "sumios/vpn.h"
#include "sumios/weather.h"
