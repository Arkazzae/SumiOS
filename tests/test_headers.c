/* Every public header has to compile on its own and next to the others. */
#include "audio/mp3.h"
#include "sumios.h"
#include "gfx/assets.h"
#include "gfx/color.h"
#include "gfx/digits.h"
#include "gfx/font.h"
#include "gfx/number.h"
#include "gfx/path.h"
#include "gfx/shape.h"
#include "gfx/sine.h"
#include "gfx/span.h"
#include "gfx/stream.h"
#include "gfx/surface.h"
#include "gfx/text.h"
#include "gfx/types.h"
#include "player/http.h"
#include "player/icy.h"
#include "player/machine.h"
#include "player/mix.h"
#include "player/playlist.h"
#include "player/resample.h"
#include "player/ring.h"
#include "player/tracks.h"
#include "shell/shell.h"
#include "system/awake.h"
#include "system/keymap.h"
#include "test.h"

int main(void)
{
    CHECK_EQ(GFX_STRIDE_WHITE4(GFX_W) * GFX_H, 16200);
    CHECK_EQ(GFX_STRIDE_RGB565(GFX_W) * GFX_ROWS, 65280);
    CHECK_EQ(sizeof(gfx_backdrop_t), 45);
    TEST_END();
}
