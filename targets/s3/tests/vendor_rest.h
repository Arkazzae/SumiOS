/* Included before vendor/network.c, whose static data outlive the driver. In a
 * section of their own path_holds() can look for passwords in them. */
#ifdef __clang__
#ifdef __APPLE__
#pragma clang section bss = "__VENDOR_REST,__bss"
#else
#pragma clang section bss = "vendor_rest"
#endif
#endif
