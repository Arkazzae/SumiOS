/* Compile the two portable paths under private names with the same target flags. */
#define SUMI_PORTABLE_REFERENCE 1
#define gfx_clear               original_clear
#define gfx_surface_init        original_init
#define gfx_surface_clip        original_clip
#define gfx_surface_dirty       original_dirty
#define gfx_surface_clean       original_clean
#define gfx_blend_row           original_row
#define gfx_blend_rows          original_rows
#define player_rate_start       original_start
#define player_resample         original_resample
#define player_taps             original_taps
#include "resample.c"
#include "surface.c"
