/* A screen as the panel gets it, through gfx_stream, against its approved picture. */
#pragma once

#include "common/picture.h"
#include "gfx/stream.h"
#include "test.h"

static void approve(const char *name, const gfx_scene_t *scene)
{
    static _Alignas(16) uint16_t columns[GFX_W * GFX_ROWS];
    static uint16_t rows[GFX_W * GFX_H];
    char path[64];
    for (int x = 0; x < GFX_W; x += GFX_STREAM_COLUMNS)
        gfx_stream(scene, x, GFX_STREAM_COLUMNS, columns + x * GFX_ROWS);
    for (int i = 0; i < GFX_W * GFX_H; i++)
        rows[i] = columns[i % GFX_W * GFX_ROWS + i / GFX_W];
    snprintf(path, sizeof path, "tests/screens/%s.png", name);
    test_failures += !picture_same(path, rows, GFX_W, GFX_H);
}
