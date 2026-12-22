/* The preview's pictures through show.c, display.c and panel.c to the model
 * board's panel. build.sh links this into both previews. */
#include "../display.h"
#include "../panel.h"
#include "../show.h"

#define DISPLAY_MODEL
#include "display_model.h"

unsigned s3_ticks_us = 40;
void s3_display_reboot(void); /* display.c's, as if the system had started again */
extern unsigned s3_renders;   /* desktop.c */

enum fault { NONE, FIRST_STRIP, MIDDLE_STRIP, LAST_STRIP, DMA_DEAD, ALL_DEAD, FAULTS };

/* The strips of one picture are DMA transfers 1 to 15. */
static const char *shown(const desktop_t *d, const uint16_t *want, enum fault fault)
{
    model_reset();
    model.budget = 40000000ull * s3_ticks_us;
    s3_display_reboot();
    if (!s3_panel_init() || !s3_show_start())
        return "the display did not start";
    model.dscr_error = fault == FIRST_STRIP ? 1 : fault == MIDDLE_STRIP ? 8 : fault == LAST_STRIP ? 15 : 0;
    model.stall = fault == DMA_DEAD || fault == ALL_DEAD;
    model.cpu_stall = fault == ALL_DEAD;
    unsigned renders = s3_renders;
    bool ok = s3_show(d);
    model_commit();
    if (s3_renders != renders)
        return "the picture was rendered again";
    if (model.errors)
        return model.why;
    if (fault == ALL_DEAD)
        return ok ? "a failure of the CPU's way was not reported" : NULL;
    if (!ok)
        return "not shown";
    if (s3_display_by_cpu() != (fault == DMA_DEAD))
        return "the wrong way to the panel";
    for (unsigned y = 0; y < GFX_H; ++y)
        for (unsigned x = 0; x < GFX_W; ++x)
            if (model_visible(x, y) != want[y * GFX_W + x])
                return "the panel shows something else";
    return NULL;
}

const char *s3_panel_check(const desktop_t *d, const uint16_t *want, bool failures);
const char *s3_panel_check(const desktop_t *d, const uint16_t *want, bool failures)
{
    (void)model_run;
    (void)model_tears;
    static const char *const names[] = {
        "", "after a failed first strip", "after a failed middle strip",
        "after a failed last strip", "with a dead DMA", "with nothing that sends",
    };
    for (unsigned fault = NONE; fault < (failures ? FAULTS : 1); ++fault) {
        const char *why = shown(d, want, (enum fault)fault);
        if (why) {
            static char text[200];
            snprintf(text, sizeof text, "%s %s", why, names[fault]);
            return text;
        }
    }
    return NULL;
}
