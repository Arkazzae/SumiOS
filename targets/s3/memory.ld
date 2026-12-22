/* The internal RAM of an image, read before what places code in it.
 * resident_code is the window of an image with a RAM plan (sources.sh). */
MEMORY {
    iram (rx) : ORIGIN = 0x40380000, LENGTH = DEFINED(resident_code) ? resident_code : 64K
    dram (rw) : ORIGIN = 0x3fca0000, LENGTH = DEFINED(cold_boot) ? 284K : 160K
}
