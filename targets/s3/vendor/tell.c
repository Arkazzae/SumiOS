#include "tell.h"
#include "across.h"
#include "log.h"
#include "port_s3.h"

/* An address, if it is one. A damaged one may be four letters of anything. */
static int32_t place(uint32_t at)
{
    static const struct {
        uint32_t from, size;
    } known[] = {{0, 0x1000}, {0x3c000000, 0x2000000}, {0x3fc88000, 0x78000}, {0x40000000, 0x60000},
                 {0x40370000, 0x70000}, {0x42000000, 0x2000000}, {0x60000000, 0x110000}};
    for (unsigned i = 0; i < sizeof known / sizeof *known; ++i)
        if (at - known[i].from < known[i].size)
            return (int32_t)at;
    return 0;
}

void vt_fault(uint32_t now, unsigned who)
{
    if (!vp_fault.kind)
        return;
    vl_add(now, who | VL_FAULT, (int32_t)vp_fault.kind, (int32_t)vp_fault.cause, place(vp_fault.pc));
    vl_add(now, who | VL_PLACE, place(vp_fault.address),
           place(vp_fault.double_pc ? vp_fault.double_pc : vp_fault.break_pc), 0);
}

void vt_across(uint32_t now, unsigned who)
{
    vl_add(now, who | VL_FLASH, (int32_t)vx_facts.holds, (int32_t)vx_facts.answer, (int32_t)vx_facts.still);
    vl_add(now, who | VL_BUS, (int32_t)vx_facts.bus, (int32_t)vx_facts.held, (int32_t)vx_facts.missed);
}
