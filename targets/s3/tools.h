#pragma once

#include "gfx/surface.h"

void s3_tools_restore(void);
/* Call tick even on the launcher. True from key or tick requests a redraw. */
bool s3_tool_key(unsigned view, int key);
bool s3_tool_tick(unsigned view, unsigned ms);
void s3_tool_draw(gfx_surface_t *surface, unsigned view);
bool s3_tool_typing(unsigned view);

#ifdef HOST
void s3_tools_test(void);
#endif
