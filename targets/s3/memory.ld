/* The internal RAM of an image, read before what places code in it. */
MEMORY {
    iram (rx) : ORIGIN = 0x40380000, LENGTH = 64K
    dram (rw) : ORIGIN = 0x3fca0000, LENGTH = DEFINED(cold_boot) ? 284K : 160K
}
