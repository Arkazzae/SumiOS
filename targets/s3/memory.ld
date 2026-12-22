/* The internal RAM of an image, read before what places code in it.
 * An image with a RAM plan gets its window of resident code, its room in
 * SRAM0 and the address of its data from the plan (ram_link.opts). Only such
 * an image sets the caches that leave SRAM0 free. One that has the Portal and
 * no plan gives portal_room bytes of the window to its data. */
MEMORY {
    sram0 (rx) : ORIGIN = 0x40374000, LENGTH = DEFINED(resident_sram0) ? resident_sram0 : 0
    iram (rx) : ORIGIN = 0x40380000,
                LENGTH = DEFINED(resident_code) ? resident_code : 64K - (DEFINED(portal_room) ? portal_room : 0)
    dram (rw) : ORIGIN = DEFINED(resident_data) ? resident_data
                    : 0x3fca0000 - (DEFINED(portal_room) ? portal_room : 0),
                LENGTH = DEFINED(cold_boot)
                    ? 0x3fce7000 - (DEFINED(resident_data) ? resident_data
                                    : 0x3fca0000 - (DEFINED(portal_room) ? portal_room : 0)) : 160K
}
