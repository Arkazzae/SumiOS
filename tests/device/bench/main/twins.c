/* The C versions of what is written in assembly for the device, so that main.c can compare them. */
#undef __XTENSA__
#define gfx_dim gfx_dim_c
#include "dim.c"
#define gfx_transpose gfx_transpose_c
#include "transpose.c"
#define gfx_white gfx_white_c
#include "white.c"
