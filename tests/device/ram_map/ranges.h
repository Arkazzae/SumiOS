/* The ranges under test, end exclusive. layout.py and results.py read the
 * RM_SPAN lines, so keep one span per line. The ROM stack range leaves out
 * the four ABI words at 0x3fce9700: they are never read or written. */
#pragma once

enum { RM_SRAM0, RM_LOW, RM_ROM_STACK, RM_HIGH, RM_RANGES };

#define RM_SPANS(RM_SPAN) \
    RM_SPAN(RM_SRAM0, 0x40374000, 0x40378000) \
    RM_SPAN(RM_LOW, 0x3fc88000, 0x3fc90000) \
    RM_SPAN(RM_ROM_STACK, 0x3fce7000, 0x3fce9700) \
    RM_SPAN(RM_ROM_STACK, 0x3fce9710, 0x3fceee34) \
    RM_SPAN(RM_HIGH, 0x3fcf0000, 0x3fcf8000)

/* The instruction bus view of the low range, which is the same memory. */
#define RM_LOW_IBUS 0x40378000
