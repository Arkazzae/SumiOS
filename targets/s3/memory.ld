/* The internal RAM of an image, read before what places code in it.
 * An image with a RAM plan gets its window of resident code and the address
 * of its data from the plan (ram_link.opts). */
MEMORY {
    iram (rx) : ORIGIN = 0x40380000, LENGTH = DEFINED(resident_code) ? resident_code : 64K
    dram (rw) : ORIGIN = DEFINED(resident_data) ? resident_data : 0x3fca0000,
                LENGTH = DEFINED(cold_boot)
                    ? 0x3fce7000 - (DEFINED(resident_data) ? resident_data : 0x3fca0000) : 160K
}
