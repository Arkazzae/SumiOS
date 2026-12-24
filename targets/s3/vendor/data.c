#include "data.h"
#include <stdint.h>
#include <string.h>

extern uint8_t vendor_data[], vendor_data_end[], vendor_bss[], vendor_bss_end[];
extern const uint8_t vendor_data_load[];

void vd_load(void)
{
    memcpy(vendor_data, vendor_data_load, (size_t)(vendor_data_end - vendor_data));
    memset(vendor_bss, 0, (size_t)(vendor_bss_end - vendor_bss));
}
