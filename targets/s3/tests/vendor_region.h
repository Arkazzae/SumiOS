/* Included before every file whose static data vd_load() renews on the chip:
 * the library's, the supplicant's and ours that serve them (vendor/alone.ld).
 * Here a section of their own takes the linker script's place. GCC has no such
 * pragma. There the data stay, and vendor_path.c says so. */
#ifdef __clang__
#ifdef __APPLE__
#pragma clang section bss = "__VENDOR,__bss" data = "__VENDOR,__data"
#else
#pragma clang section bss = "vendor_bss" data = "vendor_data"
#endif
#endif
